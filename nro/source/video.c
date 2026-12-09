/* Climax .ogv playback for the ending phase.
 *
 * Uses FFmpeg (libavformat + libavcodec + libswscale), already present in
 * devkitPro's portlibs, to demux Ogg and decode Theora video frames and
 * Vorbis audio frames. Each decoded video frame is converted YUV420P -> RGBA
 * and uploaded to an SDL streaming texture for full-screen display. Audio is
 * decoded and queued to an SDL audio device for playback synced to video.
 *
 * Playback is sequential: frames are decoded in order as video_set_time
 * advances, so no seeking is needed while the clip plays forward.
 *
 * Some Theora frames may carry AV_NOPTS_VALUE for their presentation
 * timestamp. When that happens we fall back to a frame counter multiplied
 * by the stream frame rate, so playback still advances at the right speed.
 */
#include "video.h"

#include "audio.h"

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/frame.h>
#include <libavutil/imgutils.h>
#include <libavutil/mathematics.h>
#include <libswscale/swscale.h>

#include <SDL2/SDL.h>

#include <stdio.h>
#include <string.h>

void bb_log(const char *fmt, ...);

/* stdio-backed memory buffer fed to FFmpeg's AVIO layer, because avformat
 * open_input cannot resolve sdmc: paths on the Switch. */
typedef struct {
    const uint8_t *data;
    size_t size;
    size_t pos;
} video_mem_file;

static int video_mem_read(void *opaque, uint8_t *buf, int buf_size)
{
    video_mem_file *mf = (video_mem_file *)opaque;
    if (mf->pos >= mf->size) {
        return AVERROR_EOF;
    }
    int to_read = buf_size;
    if ((size_t)to_read > mf->size - mf->pos) {
        to_read = (int)(mf->size - mf->pos);
    }
    memcpy(buf, mf->data + mf->pos, (size_t)to_read);
    mf->pos += (size_t)to_read;
    return to_read;
}

static int64_t video_mem_seek(void *opaque, int64_t offset, int whence)
{
    video_mem_file *mf = (video_mem_file *)opaque;
    size_t new_pos;
    switch (whence) {
    case SEEK_SET:
        new_pos = (size_t)offset;
        break;
    case SEEK_CUR:
        new_pos = mf->pos + (size_t)offset;
        break;
    case SEEK_END:
        new_pos = mf->size + (size_t)offset;
        break;
    default:
        return AVERROR(EINVAL);
    }
    if (new_pos > mf->size) {
        new_pos = mf->size;
    }
    mf->pos = new_pos;
    return (int64_t)mf->pos;
}

/* ------------------------------------------------------------------ video */

static AVFormatContext *g_fmt_ctx = NULL;
static AVCodecContext *g_codec_ctx = NULL;
static int g_video_stream = -1;
static int g_audio_stream = -1;
static struct SwsContext *g_sws_ctx = NULL;
/* Decode runs on its own worker. The worker converts YUV to RGBA at the
 * screen size and fills a small ring; the main thread only uploads. */
#define VIDEO_QUEUE 4
#define VIDEO_OUT_W 1280
#define VIDEO_OUT_H 720

typedef struct {
    uint8_t *pixels;
    double pts;
} video_slot;

static video_slot g_queue[VIDEO_QUEUE];
static int g_queue_count = 0;
static int g_queue_head = 0;
static SDL_mutex *g_frame_lock = NULL;
static SDL_cond *g_frame_cond = NULL;
static SDL_Thread *g_frame_thread = NULL;
static int g_frame_quit = 0;
static int g_frame_eos = 0;
static int g_shown_valid = 0;
static AVFrame *g_decode_frame = NULL;
static int g_out_w = 0;
static int g_out_h = 0;
static SDL_Texture *g_texture = NULL;
static SDL_Renderer *g_renderer = NULL;
static int g_texture_w = 0;
static int g_texture_h = 0;
static double g_duration = 0.0;
static int g_open = 0;
static int g_have_frame = 0;
static double g_frame_pts = 0.0;
static double g_stream_tb = 0.0;
static int g_frame_index = 0;   /* frames decoded so far */
static double g_frame_rate = 0.0; /* frames per second, fallback timing */
static char g_last_error[256];   /* reason for the last failed video_open */

/* Background open: the file read, demuxer and first frame decode run on a
 * worker while the chart plays, so the ending handover costs nothing. */
static SDL_Thread *g_open_thread;
static SDL_mutex *g_open_lock;
static int g_open_busy;
static char g_open_path[512];
static SDL_Renderer *g_open_renderer;

/* File data kept alive for the whole video session: FFmpeg's AVIOContext
 * reads through the stdio-loaded memory buffer because sdmc: paths are not
 * resolved by FFmpeg's own IO layer on the Switch. */
static uint8_t *g_file_data = NULL;
static size_t g_file_size = 0;
static video_mem_file g_mem_file;
static AVIOContext *g_avio_ctx = NULL;

/* Audio demuxing has its own AVFormatContext over the same memory buffer.
 * Sharing the video context meant each decoder's av_read_frame could consume
 * packets belonging to the other stream, which dropped video frames. */

/* Decode the next video frame from the demuxer into g_frame. Returns 1 when
 * a frame is available, 0 at end of stream. Sets g_frame_pts to the frame's
 * presentation time in seconds. Audio packets encountered along the way are
 * queued for the audio decoder instead of being discarded. */
static int frame_pts(AVFrame *frame, double *out)
{
    if (frame->pts == AV_NOPTS_VALUE) {
        if (g_frame_rate <= 0.0) {
            return 0;
        }
        *out = (double)g_frame_index / g_frame_rate;
    } else {
        *out = (double)frame->pts * g_stream_tb;
    }
    return 1;
}

/* Decode one frame into `frame`. The caller owns the frame buffer and must
 * unref it before reuse. Returns 1 when a frame was produced. */
static int decode_next_into(AVFrame *frame, double *out_pts)
{
    AVPacket *pkt = av_packet_alloc();
    if (!pkt) {
        return 0;
    }

    while (1) {
        /* Try draining any buffered frame from the decoder first. */
        int ret = avcodec_receive_frame(g_codec_ctx, frame);
        if (ret == 0) {
            frame_pts(frame, out_pts);
            g_frame_index++;
            av_packet_free(&pkt);
            return 1;
        }
        if (ret != AVERROR(EAGAIN) && ret != AVERROR_EOF) {
            break; /* real error, stop */
        }

        /* Read more packets from the container. */
        while (av_read_frame(g_fmt_ctx, pkt) >= 0) {
            if (pkt->stream_index == g_video_stream) {
                if (avcodec_send_packet(g_codec_ctx, pkt) == 0) {
                    ret = avcodec_receive_frame(g_codec_ctx, frame);
                    if (ret == 0) {
                        frame_pts(frame, out_pts);
                        g_frame_index++;
                        av_packet_free(&pkt);
                        return 1;
                    }
                }
            }
            av_packet_unref(pkt);
        }

        /* No more packets: flush the decoder. */
        avcodec_send_packet(g_codec_ctx, NULL);
        ret = avcodec_receive_frame(g_codec_ctx, frame);
        if (ret == 0) {
            frame_pts(frame, out_pts);
            g_frame_index++;
            av_packet_free(&pkt);
            return 1;
        }
        break;
    }

    av_packet_free(&pkt);
    return 0;
}

static void convert_into(AVFrame *src, uint8_t *pixels)
{
    uint8_t *dst_data[4] = { pixels, NULL, NULL, NULL };
    int dst_linesize[4] = { g_out_w * 4, 0, 0, 0 };
    sws_scale(g_sws_ctx, (const uint8_t * const *)src->data, src->linesize, 0,
              g_codec_ctx->height, dst_data, dst_linesize);
}

static int video_frame_worker(void *data)
{
    (void)data;
    AVFrame *frame = av_frame_alloc();
    if (!frame) {
        return 0;
    }
    while (1) {
        SDL_LockMutex(g_frame_lock);
        while (g_queue_count >= VIDEO_QUEUE && !g_frame_quit) {
            SDL_CondWait(g_frame_cond, g_frame_lock);
        }
        if (g_frame_quit) {
            SDL_UnlockMutex(g_frame_lock);
            break;
        }
        int slot = (g_queue_head + g_queue_count) % VIDEO_QUEUE;
        SDL_UnlockMutex(g_frame_lock);

        av_frame_unref(frame);
        double pts = 0.0;
        if (!decode_next_into(frame, &pts)) {
            SDL_LockMutex(g_frame_lock);
            g_frame_eos = 1;
            SDL_CondSignal(g_frame_cond);
            SDL_UnlockMutex(g_frame_lock);
            break;
        }
        convert_into(frame, g_queue[slot].pixels);

        SDL_LockMutex(g_frame_lock);
        g_queue[slot].pts = pts;
        g_queue_count++;
        SDL_UnlockMutex(g_frame_lock);
    }
    av_frame_free(&frame);
    return 0;
}

static int video_open_internal(const char *path, SDL_Renderer *renderer, int close_first)
{
    if (close_first) {
        video_close();
    }

    g_renderer = renderer;

    /* Read the whole file into memory with stdio (sdmc: paths work there),
     * then feed FFmpeg through a memory AVIOContext so avformat_open_input
     * does not need to resolve sdmc: itself. */
    FILE *file = fopen(path, "rb");
    if (!file) {
        snprintf(g_last_error, sizeof(g_last_error), "fopen failed");
        return -1;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        snprintf(g_last_error, sizeof(g_last_error), "fseek failed");
        return -1;
    }
    long file_size = ftell(file);
    if (file_size <= 0) {
        fclose(file);
        snprintf(g_last_error, sizeof(g_last_error), "empty file");
        return -1;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        snprintf(g_last_error, sizeof(g_last_error), "fseek reset failed");
        return -1;
    }

    g_file_data = (uint8_t *)malloc((size_t)file_size);
    if (!g_file_data) {
        fclose(file);
        snprintf(g_last_error, sizeof(g_last_error), "out of memory for %ld bytes", file_size);
        return -1;
    }
    size_t got = fread(g_file_data, 1, (size_t)file_size, file);
    fclose(file);
    if (got < (size_t)file_size) {
        free(g_file_data);
        g_file_data = NULL;
        snprintf(g_last_error, sizeof(g_last_error), "short read %zu of %ld", got, file_size);
        return -1;
    }
    g_file_size = (size_t)file_size;

    g_mem_file.data = g_file_data;
    g_mem_file.size = g_file_size;
    g_mem_file.pos = 0;

    unsigned char *avio_buffer = (unsigned char *)av_malloc(4096);
    if (!avio_buffer) {
        free(g_file_data);
        g_file_data = NULL;
        snprintf(g_last_error, sizeof(g_last_error), "avio buffer alloc failed");
        return -1;
    }

    g_avio_ctx = avio_alloc_context(avio_buffer, 4096, 0, &g_mem_file,
                                    video_mem_read, NULL, video_mem_seek);
    if (!g_avio_ctx) {
        av_free(avio_buffer);
        free(g_file_data);
        g_file_data = NULL;
        snprintf(g_last_error, sizeof(g_last_error), "avio_alloc_context failed");
        return -1;
    }

    g_fmt_ctx = avformat_alloc_context();
    if (!g_fmt_ctx) {
        avio_context_free(&g_avio_ctx);
        g_avio_ctx = NULL;
        free(g_file_data);
        g_file_data = NULL;
        snprintf(g_last_error, sizeof(g_last_error), "avformat_alloc_context failed");
        return -1;
    }
    g_fmt_ctx->pb = g_avio_ctx;

    if (avformat_open_input(&g_fmt_ctx, NULL, NULL, NULL) != 0) {
        /* avformat_open_input takes ownership of avio on success only; on
         * failure we free it ourselves. */
        avformat_free_context(g_fmt_ctx);
        g_fmt_ctx = NULL;
        avio_context_free(&g_avio_ctx);
        g_avio_ctx = NULL;
        free(g_file_data);
        g_file_data = NULL;
        snprintf(g_last_error, sizeof(g_last_error), "avformat_open_input failed");
        return -1;
    }

    if (avformat_find_stream_info(g_fmt_ctx, NULL) < 0) {
        snprintf(g_last_error, sizeof(g_last_error), "avformat_find_stream_info failed");
        video_close();
        return -1;
    }

    /* Locate the video stream. */
    g_video_stream = -1;
    g_audio_stream = -1;
    for (unsigned i = 0; i < g_fmt_ctx->nb_streams; i++) {
        enum AVMediaType type = g_fmt_ctx->streams[i]->codecpar->codec_type;
        if (type == AVMEDIA_TYPE_VIDEO && g_video_stream < 0) {
            g_video_stream = (int)i;
        } else if (type == AVMEDIA_TYPE_AUDIO && g_audio_stream < 0) {
            g_audio_stream = (int)i;
        }
    }
    if (g_video_stream < 0) {
        snprintf(g_last_error, sizeof(g_last_error), "no video stream");
        video_close();
        return -1;
    }

    /* Open the Theora decoder. */
    const AVCodec *codec = avcodec_find_decoder(g_fmt_ctx->streams[g_video_stream]->codecpar->codec_id);
    if (!codec) {
        snprintf(g_last_error, sizeof(g_last_error), "no decoder for codec id %d",
                 g_fmt_ctx->streams[g_video_stream]->codecpar->codec_id);
        video_close();
        return -1;
    }

    g_codec_ctx = avcodec_alloc_context3(codec);
    if (!g_codec_ctx) {
        snprintf(g_last_error, sizeof(g_last_error), "avcodec_alloc_context3 failed");
        video_close();
        return -1;
    }
    if (avcodec_parameters_to_context(g_codec_ctx,
                                      g_fmt_ctx->streams[g_video_stream]->codecpar) < 0) {
        snprintf(g_last_error, sizeof(g_last_error), "avcodec_parameters_to_context failed");
        video_close();
        return -1;
    }
    if (avcodec_open2(g_codec_ctx, codec, NULL) < 0) {
        snprintf(g_last_error, sizeof(g_last_error), "avcodec_open2 failed");
        video_close();
        return -1;
    }

    g_stream_tb = av_q2d(g_fmt_ctx->streams[g_video_stream]->time_base);

    if (g_codec_ctx->framerate.num > 0 && g_codec_ctx->framerate.den > 0) {
        g_frame_rate = av_q2d(g_codec_ctx->framerate);
    } else {
        g_frame_rate = 30.0;
    }

    if (g_fmt_ctx->duration > 0) {
        g_duration = (double)g_fmt_ctx->duration / (double)AV_TIME_BASE;
    }

    g_decode_frame = av_frame_alloc();
    if (!g_decode_frame) {
        snprintf(g_last_error, sizeof(g_last_error), "av_frame_alloc failed");
        video_close();
        return -1;
    }

    /* Convert at screen size, not at the clip size: the TV cannot show more
     * than 1280x720, and a smaller frame uploads and scales faster. */
    g_out_w = g_codec_ctx->width > VIDEO_OUT_W ? VIDEO_OUT_W : g_codec_ctx->width;
    g_out_h = g_codec_ctx->height * g_out_w / g_codec_ctx->width;
    if (g_out_h > VIDEO_OUT_H) {
        g_out_h = VIDEO_OUT_H;
        g_out_w = g_codec_ctx->width * g_out_h / g_codec_ctx->height;
    }
    if (g_out_w & 1) {
        g_out_w--;
    }
    if (g_out_h & 1) {
        g_out_h--;
    }

    g_sws_ctx = sws_getContext(g_codec_ctx->width, g_codec_ctx->height, g_codec_ctx->pix_fmt,
                               g_out_w, g_out_h, AV_PIX_FMT_RGBA,
                               SWS_BILINEAR, NULL, NULL, NULL);
    if (!g_sws_ctx) {
        snprintf(g_last_error, sizeof(g_last_error), "sws_getContext failed");
        video_close();
        return -1;
    }

    g_texture_w = g_out_w;
    g_texture_h = g_out_h;
    g_frame_index = 0;
    g_frame_eos = 0;
    g_queue_count = 0;
    g_queue_head = 0;
    g_shown_valid = 0;
    g_frame_quit = 0;
    g_frame_lock = SDL_CreateMutex();
    g_frame_cond = SDL_CreateCond();
    if (!g_frame_lock || !g_frame_cond) {
        snprintf(g_last_error, sizeof(g_last_error), "video queue init failed");
        video_close();
        return -1;
    }
    for (int i = 0; i < VIDEO_QUEUE; i++) {
        g_queue[i].pixels = (uint8_t *)malloc((size_t)g_out_w * (size_t)g_out_h * 4);
        if (!g_queue[i].pixels) {
            snprintf(g_last_error, sizeof(g_last_error), "out of memory for video frames");
            video_close();
            return -1;
        }
        g_queue[i].pts = 0.0;
    }

    g_open = 1;
    g_frame_thread = SDL_CreateThreadWithStackSize(video_frame_worker, "bb-video-frame", 1024 * 1024, NULL);
    if (!g_frame_thread) {
        snprintf(g_last_error, sizeof(g_last_error), "video worker failed");
        video_close();
        return -1;
    }
    g_last_error[0] = '\0';
    return 0;
}

int video_open(const char *path, SDL_Renderer *renderer)
{
    return video_open_internal(path, renderer, 1);
}

static int video_open_worker(void *data)
{
    (void)data;
    if (video_open_internal(g_open_path, g_open_renderer, 0) == 0) {
        video_audio_open();
    }
    if (g_open_lock) {
        SDL_LockMutex(g_open_lock);
        g_open_busy = 0;
        SDL_UnlockMutex(g_open_lock);
    }
    return 0;
}

int video_open_async(const char *path, SDL_Renderer *renderer)
{
    video_close();
    if (!g_open_lock) {
        g_open_lock = SDL_CreateMutex();
    }
    if (!g_open_lock) {
        return -1;
    }
    if (g_open_thread) {
        SDL_WaitThread(g_open_thread, NULL);
        g_open_thread = NULL;
    }
    snprintf(g_open_path, sizeof(g_open_path), "%s", path);
    g_open_renderer = renderer;
    SDL_LockMutex(g_open_lock);
    g_open_busy = 1;
    SDL_UnlockMutex(g_open_lock);
    g_open_thread = SDL_CreateThreadWithStackSize(video_open_worker, "bb-video", 1024 * 1024, NULL);
    if (!g_open_thread) {
        g_open_busy = 0;
        return -1;
    }
    return 0;
}

/* Joins the background open and reports whether the clip is ready. */
int video_open_wait(void)
{
    if (g_open_thread) {
        SDL_WaitThread(g_open_thread, NULL);
        g_open_thread = NULL;
    }
    return video_is_open() ? 0 : -1;
}

/* Kept for the caller: the worker already decodes ahead. */
void video_prefetch(void)
{
}

int video_set_time(double t)
{
    if (!g_open || !g_frame_lock) {
        return -1;
    }
    if (g_duration > 0.0 && t >= g_duration) {
        return -1;
    }

    int drop = 0;
    SDL_LockMutex(g_frame_lock);
    int chosen = -1;
    for (int n = 0; n < g_queue_count; n++) {
        int i = (g_queue_head + n) % VIDEO_QUEUE;
        if (g_queue[i].pts <= t + 0.0005) {
            chosen = i;
            drop = n + 1;
        } else {
            break;
        }
    }
    if (chosen >= 0) {
        /* NOTE: SDL_PIXELFORMAT_ABGR8888 on little-endian (Switch ARM) expects
         * pixels in memory as [R, G, B, A], which matches FFmpeg's
         * AV_PIX_FMT_RGBA output byte-for-byte. */
        if (!g_texture) {
            g_texture = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ABGR8888,
                                          SDL_TEXTUREACCESS_STREAMING,
                                          g_texture_w, g_texture_h);
        }
        if (g_texture) {
            SDL_UpdateTexture(g_texture, NULL, g_queue[chosen].pixels, g_texture_w * 4);
        }
        g_shown_valid = 1;
        for (int n = 0; n < drop; n++) {
            g_queue_head = (g_queue_head + 1) % VIDEO_QUEUE;
            g_queue_count--;
        }
        SDL_CondSignal(g_frame_cond);
    }
    int ended = g_frame_eos && g_queue_count == 0;
    SDL_UnlockMutex(g_frame_lock);

    /* Keep the last frame on screen until the clip really ends. */
    return ended ? -1 : 0;
}

void video_draw(SDL_Renderer *renderer, int width, int height)
{
    if (!g_open || !g_texture) {
        return;
    }

    /* Scale to cover the screen while keeping the aspect ratio. */
    float scale = (float)width / (float)g_texture_w;
    float scale_h = (float)height / (float)g_texture_h;
    if (scale_h > scale) {
        scale = scale_h;
    }
    int dw = (int)(g_texture_w * scale);
    int dh = (int)(g_texture_h * scale);
    SDL_Rect dst;
    dst.x = (width - dw) / 2;
    dst.y = (height - dh) / 2;
    dst.w = dw;
    dst.h = dh;

    SDL_RenderCopy(renderer, g_texture, NULL, &dst);
}

double video_duration(void)
{
    return g_duration;
}

int video_is_open(void)
{
    return g_open;
}

const char *video_last_error(void)
{
    return g_last_error;
}

/* ------------------------------------------------------------------ audio */

static AVCodecContext *g_audio_codec_ctx = NULL;
static AVFrame *g_audio_frame = NULL;
static AVFrame *g_audio_hold_frame = NULL; /* decoded frame with PTS > t, held for next call */
static SDL_AudioStream *g_audio_resampler = NULL;
static int g_audio_started = 0;

/* Second demuxer over the same in-memory file, opened only for audio. */
static AVFormatContext *g_audio_fmt = NULL;
static AVIOContext *g_audio_avio = NULL;
static video_mem_file g_audio_mem_file;
static double g_audio_tb = 0.0;

static void video_audio_queue_frame(void)
{
    if (!g_audio_frame || g_audio_frame->nb_samples <= 0) {
        return;
    }

    int planar_channels = g_audio_codec_ctx->ch_layout.nb_channels;
    int planar_rate = g_audio_codec_ctx->sample_rate;

    /* Build a resampler matched to the decoder output on first frame. */
    if (!g_audio_resampler) {
        int out_rate = audio_rate() > 0 ? audio_rate() : 48000;
        int out_channels = audio_channels() > 0 ? audio_channels() : 2;
        g_audio_resampler = SDL_NewAudioStream(
            AUDIO_F32SYS, (Uint8)planar_channels, planar_rate,
            AUDIO_S16SYS, (Uint8)out_channels, out_rate);
        if (!g_audio_resampler) {
            return;
        }
    }

    /* The Vorbis decoder outputs planar FLTP: data[0] = channel 0, etc.
     * Interleave into a float buffer, then push through the resampler. */
    int samples = g_audio_frame->nb_samples;
    int frame_bytes = samples * planar_channels * (int)sizeof(float);
    float *interleaved = (float *)alloca(frame_bytes);
    if (!interleaved) {
        return;
    }

    for (int s = 0; s < samples; s++) {
        for (int c = 0; c < planar_channels; c++) {
            const float *chan = (const float *)g_audio_frame->data[c];
            interleaved[s * planar_channels + c] = chan[s];
        }
    }

    if (SDL_AudioStreamPut(g_audio_resampler, interleaved, frame_bytes) < 0) {
        return;
    }
    /* Drain everything the resampler produced. A single flush/get returned
     * only the first small chunk (69 frames out of ~627), which left the
     * climax cutscene effectively silent. */
    int total = 0;
    int available;
    while ((available = SDL_AudioStreamAvailable(g_audio_resampler)) > 0) {
        Uint8 *converted = (Uint8 *)alloca((size_t)available);
        if (!converted) {
            break;
        }
        int got = SDL_AudioStreamGet(g_audio_resampler, converted, (size_t)available);
        if (got <= 0) {
            break;
        }
        total += got;
        audio_extra_append(converted, got);
    }
    static int logged = 0;
    if (!logged) {
        logged = 1;
        bb_log("video audio: resampler %d samples -> %d bytes", samples, total);
    }
}

int video_audio_open(void)
{
    if (g_audio_codec_ctx) {
        return 0;
    }
    if (!g_file_data || g_file_size == 0) {
        return -1;
    }

    /* Independent demuxer over the same bytes, so audio reads never take a
     * video packet away from the video decoder. */
    g_audio_mem_file.data = g_file_data;
    g_audio_mem_file.size = g_file_size;
    g_audio_mem_file.pos = 0;

    unsigned char *avio_buffer = (unsigned char *)av_malloc(4096);
    if (!avio_buffer) {
        return -1;
    }
    g_audio_avio = avio_alloc_context(avio_buffer, 4096, 0, &g_audio_mem_file,
                                      video_mem_read, NULL, video_mem_seek);
    if (!g_audio_avio) {
        av_free(avio_buffer);
        return -1;
    }
    g_audio_fmt = avformat_alloc_context();
    if (!g_audio_fmt) {
        avio_context_free(&g_audio_avio);
        return -1;
    }
    g_audio_fmt->pb = g_audio_avio;

    if (avformat_open_input(&g_audio_fmt, NULL, NULL, NULL) != 0) {
        /* On failure the context is freed and the pointer nulled; the AVIO
         * context goes with it, so neither is freed again here. */
        g_audio_fmt = NULL;
        g_audio_avio = NULL;
        return -1;
    }
    if (avformat_find_stream_info(g_audio_fmt, NULL) < 0) {
        avformat_close_input(&g_audio_fmt);
        g_audio_avio = NULL;
        return -1;
    }

    /* Locate the audio stream. */
    g_audio_stream = -1;
    for (unsigned i = 0; i < g_audio_fmt->nb_streams; i++) {
        if (g_audio_fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            g_audio_stream = (int)i;
            break;
        }
    }
    if (g_audio_stream < 0) {
        avformat_close_input(&g_audio_fmt);
        g_audio_avio = NULL;
        return -1;
    }

    /* Open the Vorbis decoder. */
    const AVCodec *codec = avcodec_find_decoder(g_audio_fmt->streams[g_audio_stream]->codecpar->codec_id);
    if (!codec) {
        avformat_close_input(&g_audio_fmt);
        g_audio_avio = NULL;
        return -1;
    }

    g_audio_codec_ctx = avcodec_alloc_context3(codec);
    if (!g_audio_codec_ctx) {
        avformat_close_input(&g_audio_fmt);
        g_audio_avio = NULL;
        return -1;
    }
    if (avcodec_parameters_to_context(g_audio_codec_ctx,
                                      g_audio_fmt->streams[g_audio_stream]->codecpar) < 0) {
        avcodec_free_context(&g_audio_codec_ctx);
        g_audio_codec_ctx = NULL;
        avformat_close_input(&g_audio_fmt);
        g_audio_avio = NULL;
        return -1;
    }
    if (avcodec_open2(g_audio_codec_ctx, codec, NULL) < 0) {
        avcodec_free_context(&g_audio_codec_ctx);
        g_audio_codec_ctx = NULL;
        avformat_close_input(&g_audio_fmt);
        g_audio_avio = NULL;
        return -1;
    }

    g_audio_tb = av_q2d(g_audio_fmt->streams[g_audio_stream]->time_base);
    bb_log("video audio: stream %d, %d Hz, %d ch, tb %.5f", g_audio_stream,
           g_audio_codec_ctx->sample_rate, g_audio_codec_ctx->ch_layout.nb_channels, g_audio_tb);

    g_audio_frame = av_frame_alloc();
    if (!g_audio_frame) {
        avcodec_free_context(&g_audio_codec_ctx);
        g_audio_codec_ctx = NULL;
        avformat_close_input(&g_audio_fmt);
        g_audio_avio = NULL;
        return -1;
    }

    /* The resampler has to exist before the first decoded frame is queued;
     * creating it lazily inside the queue path never ran because the queue
     * path bailed out on a NULL resampler, which left every climax clip
     * silent. */
    if (!g_audio_resampler) {
        int out_rate = audio_rate() > 0 ? audio_rate() : 48000;
        int out_channels = audio_channels() > 0 ? audio_channels() : 2;
        g_audio_resampler = SDL_NewAudioStream(
            AUDIO_F32SYS, (Uint8)g_audio_codec_ctx->ch_layout.nb_channels,
            g_audio_codec_ctx->sample_rate, AUDIO_S16SYS, (Uint8)out_channels, out_rate);
        if (!g_audio_resampler) {
            SDL_Log("video audio: resampler failed: %s", SDL_GetError());
            av_frame_free(&g_audio_frame);
            g_audio_frame = NULL;
            avcodec_free_context(&g_audio_codec_ctx);
            g_audio_codec_ctx = NULL;
            return -1;
        }
    }

    SDL_Log("video audio: ready, stream=%d, rate=%d ch=%d -> %d Hz %d ch",
         g_audio_stream, g_audio_codec_ctx->sample_rate,
         g_audio_codec_ctx->ch_layout.nb_channels, audio_rate(), audio_channels());
    return 0;
}

/* Decode audio packets and queue PCM up to time `t` (seconds from clip
 * start). Frames whose PTS exceeds `t` are held (not discarded) so they can
 * be queued on the next call when `t` has advanced. This prevents audio
 * packets from being lost when the video decode loop reads ahead of the
 * current audio time. */
static void video_audio_queue_or_hold(double audio_tb, double t)
{
    double frame_pts = (g_audio_frame->pts == AV_NOPTS_VALUE)
        ? -1.0
        : (double)g_audio_frame->pts * audio_tb;
    if (frame_pts < 0.0 || frame_pts <= t) {
        video_audio_queue_frame();
        return; /* queued */
    }
    /* Hold this frame for the next call. */
    if (!g_audio_hold_frame) {
        g_audio_hold_frame = av_frame_alloc();
        if (!g_audio_hold_frame) {
            return;
        }
    }
    av_frame_unref(g_audio_hold_frame);
    av_frame_ref(g_audio_hold_frame, g_audio_frame);
}

void video_audio_decode_to(double t)
{
    if (!g_open || g_audio_stream < 0 || !g_audio_codec_ctx || !g_audio_fmt) {
        SDL_Log("video audio: decode_to skipped (open=%d stream=%d codec=%d)",
             g_open, g_audio_stream, g_audio_codec_ctx != NULL);
        return;
    }

    double audio_tb = g_audio_tb;

    /* First: process any held frame from the previous call. */
    if (g_audio_hold_frame) {
        av_frame_unref(g_audio_frame);
        av_frame_ref(g_audio_frame, g_audio_hold_frame);
        av_frame_unref(g_audio_hold_frame);
        video_audio_queue_or_hold(audio_tb, t);
        if (g_audio_hold_frame) {
            /* Still too early, keep holding. */
            av_frame_unref(g_audio_frame);
            return;
        }
    }

    /* Read this clip's own demuxer, decoding audio until the next frame is
     * past t (that one is held for the next call). */
    AVPacket *pkt = av_packet_alloc();
    if (!pkt) {
        return;
    }
    while (!g_audio_hold_frame && av_read_frame(g_audio_fmt, pkt) >= 0) {
        if (pkt->stream_index == g_audio_stream) {
            if (avcodec_send_packet(g_audio_codec_ctx, pkt) == 0) {
                while (1) {
                    int ret = avcodec_receive_frame(g_audio_codec_ctx, g_audio_frame);
                    if (ret < 0) {
                        break;
                    }
                    static int logged = 0;
                    if (!logged) {
                        logged = 1;
                        bb_log("video audio: first frame %d samples fmt %d pts %lld",
                               g_audio_frame->nb_samples, g_audio_frame->format,
                               (long long)g_audio_frame->pts);
                    }
                    video_audio_queue_or_hold(audio_tb, t);
                    if (g_audio_hold_frame) {
                        break;
                    }
                }
            }
        }
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
}

void video_audio_start(void)
{
    if (g_audio_started) {
        return;
    }
    if (audio_extra_begin() == 0) {
        /* Queue a head start only. The front end tops the queue up every
         * frame, so decoding the whole clip here would just stall the
         * handover. */
        video_audio_decode_to(0.5);
        g_audio_started = 1;
    }
}

void video_audio_stop(void)
{
    audio_extra_end();
    g_audio_started = 0;
}

void video_close(void)
{
    /* The open worker itself calls this on a failed open; do not self-join. */
    if (g_open_thread && SDL_GetThreadID(g_open_thread) != SDL_ThreadID()) {
        SDL_WaitThread(g_open_thread, NULL);
        g_open_thread = NULL;
    }
    if (g_open_lock) {
        SDL_DestroyMutex(g_open_lock);
        g_open_lock = NULL;
    }
    if (g_frame_thread) {
        if (g_frame_lock) {
            SDL_LockMutex(g_frame_lock);
            g_frame_quit = 1;
            SDL_CondSignal(g_frame_cond);
            SDL_UnlockMutex(g_frame_lock);
        }
        SDL_WaitThread(g_frame_thread, NULL);
        g_frame_thread = NULL;
    }
    if (g_frame_cond) {
        SDL_DestroyCond(g_frame_cond);
        g_frame_cond = NULL;
    }
    if (g_frame_lock) {
        SDL_DestroyMutex(g_frame_lock);
        g_frame_lock = NULL;
    }
    for (int i = 0; i < VIDEO_QUEUE; i++) {
        free(g_queue[i].pixels);
        g_queue[i].pixels = NULL;
    }
    g_queue_count = 0;
    g_queue_head = 0;
    g_frame_eos = 0;
    g_shown_valid = 0;
    if (g_decode_frame) {
        av_frame_free(&g_decode_frame);
        g_decode_frame = NULL;
    }
    video_audio_stop();

    if (g_texture) {
        SDL_DestroyTexture(g_texture);
        g_texture = NULL;
    }
    if (g_sws_ctx) {
        sws_freeContext(g_sws_ctx);
        g_sws_ctx = NULL;
    }
    if (g_codec_ctx) {
        avcodec_free_context(&g_codec_ctx);
        g_codec_ctx = NULL;
    }
    if (g_audio_frame) {
        av_frame_free(&g_audio_frame);
        g_audio_frame = NULL;
    }
    if (g_audio_codec_ctx) {
        avcodec_free_context(&g_audio_codec_ctx);
        g_audio_codec_ctx = NULL;
    }
    if (g_audio_hold_frame) {
        av_frame_free(&g_audio_hold_frame);
        g_audio_hold_frame = NULL;
    }
    if (g_audio_resampler) {
        SDL_FreeAudioStream(g_audio_resampler);
        g_audio_resampler = NULL;
    }
    if (g_audio_fmt) {
        avformat_close_input(&g_audio_fmt);
        g_audio_fmt = NULL;
    }
    g_audio_avio = NULL; /* owned by g_audio_fmt */
    memset(&g_audio_mem_file, 0, sizeof(g_audio_mem_file));
    g_audio_tb = 0.0;
    if (g_fmt_ctx) {
        avformat_close_input(&g_fmt_ctx);
        g_fmt_ctx = NULL;
    }

    g_video_stream = -1;
    g_audio_stream = -1;
    g_duration = 0.0;
    g_open = 0;
    g_stream_tb = 0.0;
    g_frame_index = 0;
    g_frame_rate = 0.0;
    g_texture_w = 0;
    g_texture_h = 0;
    g_renderer = NULL;
    g_last_error[0] = '\0';
    if (g_file_data) {
        free(g_file_data);
        g_file_data = NULL;
    }
    g_file_size = 0;
    memset(&g_mem_file, 0, sizeof(g_mem_file));
    g_avio_ctx = NULL; /* freed by avformat_close_input via g_fmt_ctx->pb */
    g_audio_started = 0;
}
