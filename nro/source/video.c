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

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/frame.h>
#include <libavutil/imgutils.h>
#include <libavutil/mathematics.h>
#include <libswscale/swscale.h>

#include <SDL2/SDL.h>

#include <stdio.h>
#include <string.h>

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
static AVFrame *g_frame = NULL;      /* decoded YUV frame */
static AVFrame *g_rgb_frame = NULL;  /* converted RGBA frame */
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

/* File data kept alive for the whole video session: FFmpeg's AVIOContext
 * reads through the stdio-loaded memory buffer because sdmc: paths are not
 * resolved by FFmpeg's own IO layer on the Switch. */
static uint8_t *g_file_data = NULL;
static size_t g_file_size = 0;
static video_mem_file g_mem_file;
static AVIOContext *g_avio_ctx = NULL;

/* Audio packet queue: packets read by the video decode loop that belong to
 * the audio stream are queued here instead of being discarded, so the audio
 * decoder can consume them later. */
typedef struct AudioPktNode {
    AVPacket *pkt;
    struct AudioPktNode *next;
} AudioPktNode;

static AudioPktNode *g_audio_pkt_head = NULL;
static AudioPktNode *g_audio_pkt_tail = NULL;

static void audio_pkt_enqueue(AVPacket *pkt)
{
    AudioPktNode *node = (AudioPktNode *)malloc(sizeof(AudioPktNode));
    if (!node) {
        return;
    }
    node->pkt = av_packet_alloc();
    if (!node->pkt) {
        free(node);
        return;
    }
    if (av_packet_ref(node->pkt, pkt) < 0) {
        av_packet_free(&node->pkt);
        free(node);
        return;
    }
    node->next = NULL;
    if (!g_audio_pkt_head) {
        g_audio_pkt_head = node;
    } else {
        g_audio_pkt_tail->next = node;
    }
    g_audio_pkt_tail = node;
}

static AVPacket *audio_pkt_dequeue(void)
{
    if (!g_audio_pkt_head) {
        return NULL;
    }
    AudioPktNode *node = g_audio_pkt_head;
    AVPacket *pkt = node->pkt;
    g_audio_pkt_head = node->next;
    if (!g_audio_pkt_head) {
        g_audio_pkt_tail = NULL;
    }
    free(node);
    return pkt;
}

/* Decode the next video frame from the demuxer into g_frame. Returns 1 when
 * a frame is available, 0 at end of stream. Sets g_frame_pts to the frame's
 * presentation time in seconds. Audio packets encountered along the way are
 * queued for the audio decoder instead of being discarded. */
static int decode_next_frame(void)
{
    AVPacket *pkt = av_packet_alloc();
    if (!pkt) {
        return 0;
    }

    while (1) {
        /* Try draining any buffered frame from the decoder first. */
        int ret = avcodec_receive_frame(g_codec_ctx, g_frame);
        if (ret == 0) {
            g_have_frame = 1;
            if (g_frame->pts == AV_NOPTS_VALUE) {
                g_frame_pts = (double)g_frame_index / g_frame_rate;
            } else {
                g_frame_pts = (double)g_frame->pts * g_stream_tb;
            }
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
                    ret = avcodec_receive_frame(g_codec_ctx, g_frame);
                    if (ret == 0) {
                        g_have_frame = 1;
                        g_frame_index++;
                        if (g_frame->pts == AV_NOPTS_VALUE) {
                            g_frame_pts = (double)g_frame_index / g_frame_rate;
                        } else {
                            g_frame_pts = (double)g_frame->pts * g_stream_tb;
                        }
                        av_packet_free(&pkt);
                        return 1;
                    }
                }
            } else if (g_audio_stream >= 0 && pkt->stream_index == g_audio_stream) {
                /* Queue audio packets for the audio decoder instead of
                 * discarding them. */
                audio_pkt_enqueue(pkt);
            }
            av_packet_unref(pkt);
        }

        /* No more packets: flush the decoder. */
        avcodec_send_packet(g_codec_ctx, NULL);
        ret = avcodec_receive_frame(g_codec_ctx, g_frame);
        if (ret == 0) {
            g_have_frame = 1;
            if (g_frame->pts == AV_NOPTS_VALUE) {
                g_frame_pts = (double)g_frame_index / g_frame_rate;
            } else {
                g_frame_pts = (double)g_frame->pts * g_stream_tb;
            }
            g_frame_index++;
            av_packet_free(&pkt);
            return 1;
        }
        break;
    }

    av_packet_free(&pkt);
    g_have_frame = 0;
    return 0;
}

int video_open(const char *path, SDL_Renderer *renderer)
{
    video_close();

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

    g_frame = av_frame_alloc();
    g_rgb_frame = av_frame_alloc();
    if (!g_frame || !g_rgb_frame) {
        snprintf(g_last_error, sizeof(g_last_error), "av_frame_alloc failed");
        video_close();
        return -1;
    }

    if (av_image_alloc(g_rgb_frame->data, g_rgb_frame->linesize,
                       g_codec_ctx->width, g_codec_ctx->height, AV_PIX_FMT_RGBA, 1) < 0) {
        snprintf(g_last_error, sizeof(g_last_error), "av_image_alloc failed");
        video_close();
        return -1;
    }

    g_sws_ctx = sws_getContext(g_codec_ctx->width, g_codec_ctx->height, g_codec_ctx->pix_fmt,
                               g_codec_ctx->width, g_codec_ctx->height, AV_PIX_FMT_RGBA,
                               SWS_BILINEAR, NULL, NULL, NULL);
    if (!g_sws_ctx) {
        snprintf(g_last_error, sizeof(g_last_error), "sws_getContext failed");
        video_close();
        return -1;
    }

    g_texture_w = g_codec_ctx->width;
    g_texture_h = g_codec_ctx->height;

    /* Decode the first frame so the texture can be created immediately. */
    g_frame_index = 0;
    g_have_frame = decode_next_frame();

    g_open = 1;
    g_last_error[0] = '\0';
    return 0;
}

int video_set_time(double t)
{
    if (!g_open) {
        return -1;
    }
    if (g_duration > 0.0 && t >= g_duration) {
        return -1;
    }

    /* Advance the decode pointer until the current frame's pts reaches t.
     * Since song_time advances monotonically during the ending, each frame
     * is decoded exactly once. Audio packets encountered are queued. */
    while (g_have_frame && g_frame_pts < t) {
        av_frame_unref(g_frame);
        if (!decode_next_frame()) {
            break;
        }
    }

    if (!g_have_frame) {
        return -1;
    }

    /* YUV420P -> RGBA. */
    sws_scale(g_sws_ctx, (const uint8_t * const *)g_frame->data, g_frame->linesize, 0,
              g_codec_ctx->height, g_rgb_frame->data, g_rgb_frame->linesize);

    /* Create the streaming texture on first use, then refresh it.
     * NOTE: SDL_PIXELFORMAT_ABGR8888 on little-endian (Switch ARM) expects
     * pixels in memory as [R, G, B, A], which matches FFmpeg's AV_PIX_FMT_RGBA
     * output byte-for-byte. Using SDL_PIXELFORMAT_RGBA8888 instead would
     * byte-swap channels and give the picture a red hue. */
    if (!g_texture) {
        g_texture = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ABGR8888,
                                      SDL_TEXTUREACCESS_STREAMING,
                                      g_texture_w, g_texture_h);
    }
    if (g_texture) {
        SDL_UpdateTexture(g_texture, NULL, g_rgb_frame->data[0], g_rgb_frame->linesize[0]);
    }

    return 0;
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
static SDL_AudioDeviceID g_audio_device = 0;
static SDL_AudioStream *g_audio_resampler = NULL;
static int g_audio_started = 0;

static void video_audio_queue_frame(void)
{
    if (!g_audio_frame || g_audio_frame->nb_samples <= 0) {
        return;
    }

    int planar_channels = g_audio_codec_ctx->ch_layout.nb_channels;
    int planar_rate = g_audio_codec_ctx->sample_rate;

    /* Build a resampler matched to the decoder output on first frame. */
    if (!g_audio_resampler) {
        SDL_AudioFormat fmt = AUDIO_S16SYS;
        Uint8 out_channels = 2;
        int out_rate = 48000;
        g_audio_resampler = SDL_NewAudioStream(
            AUDIO_F32SYS, (Uint8)planar_channels, planar_rate,
            fmt, out_channels, out_rate);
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
    SDL_AudioStreamFlush(g_audio_resampler);

    int available = SDL_AudioStreamAvailable(g_audio_resampler);
    if (available <= 0) {
        return;
    }
    Uint8 *converted = (Uint8 *)alloca((size_t)available);
    if (!converted) {
        return;
    }
    int got = SDL_AudioStreamGet(g_audio_resampler, converted, (size_t)available);
    if (got > 0 && g_audio_device) {
        SDL_QueueAudio(g_audio_device, converted, (Uint32)got);
    }
}

int video_audio_open(void)
{
    if (g_audio_device) {
        return 0;
    }

    /* Locate the audio stream. */
    g_audio_stream = -1;
    for (unsigned i = 0; i < g_fmt_ctx->nb_streams; i++) {
        if ((int)i == g_video_stream) {
            continue;
        }
        if (g_fmt_ctx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            g_audio_stream = (int)i;
            break;
        }
    }
    if (g_audio_stream < 0) {
        return -1;
    }

    /* Open the Vorbis decoder. */
    const AVCodec *codec = avcodec_find_decoder(g_fmt_ctx->streams[g_audio_stream]->codecpar->codec_id);
    if (!codec) {
        return -1;
    }

    g_audio_codec_ctx = avcodec_alloc_context3(codec);
    if (!g_audio_codec_ctx) {
        return -1;
    }
    if (avcodec_parameters_to_context(g_audio_codec_ctx,
                                      g_fmt_ctx->streams[g_audio_stream]->codecpar) < 0) {
        avcodec_free_context(&g_audio_codec_ctx);
        g_audio_codec_ctx = NULL;
        return -1;
    }
    if (avcodec_open2(g_audio_codec_ctx, codec, NULL) < 0) {
        avcodec_free_context(&g_audio_codec_ctx);
        g_audio_codec_ctx = NULL;
        return -1;
    }

    g_audio_frame = av_frame_alloc();
    if (!g_audio_frame) {
        avcodec_free_context(&g_audio_codec_ctx);
        g_audio_codec_ctx = NULL;
        return -1;
    }

    /* Init SDL audio subsystem if needed, then open a queueing device. */
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        return -1;
    }

    /* The resampler has to exist before the first decoded frame is queued;
     * creating it lazily inside the queue path never ran because the queue
     * path bailed out on a NULL resampler, which left every climax clip
     * silent. */
    if (!g_audio_resampler) {
        g_audio_resampler = SDL_NewAudioStream(
            AUDIO_F32SYS, (Uint8)g_audio_codec_ctx->ch_layout.nb_channels,
            g_audio_codec_ctx->sample_rate, AUDIO_S16SYS, 2, 48000);
        if (!g_audio_resampler) {
            SDL_Log("video audio: resampler failed: %s", SDL_GetError());
        }
    }

    SDL_AudioSpec want;
    SDL_zero(want);
    want.freq = 48000;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    /* NULL callback: we feed audio via SDL_QueueAudio instead. */
    g_audio_device = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
    if (!g_audio_device) {
        av_frame_free(&g_audio_frame);
        g_audio_frame = NULL;
        avcodec_free_context(&g_audio_codec_ctx);
        g_audio_codec_ctx = NULL;
        SDL_Log("video audio: SDL_OpenAudioDevice failed: %s", SDL_GetError());
        return -1;
    }

    SDL_Log("video audio: device opened, stream=%d, rate=%d ch=%d",
         g_audio_stream, g_audio_codec_ctx->sample_rate,
         g_audio_codec_ctx->ch_layout.nb_channels);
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
    if (!g_open || g_audio_stream < 0 || !g_audio_codec_ctx) {
        SDL_Log("video audio: decode_to skipped (open=%d stream=%d codec=%d)",
             g_open, g_audio_stream, g_audio_codec_ctx != NULL);
        return;
    }

    double audio_tb = av_q2d(g_fmt_ctx->streams[g_audio_stream]->time_base);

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

    /* Then: process audio packets queued by the video decode loop. */
    while (!g_audio_hold_frame) {
        AVPacket *pkt = audio_pkt_dequeue();
        if (!pkt) {
            break;
        }
        if (avcodec_send_packet(g_audio_codec_ctx, pkt) != 0) {
            av_packet_free(&pkt);
            continue;
        }
        while (1) {
            int ret = avcodec_receive_frame(g_audio_codec_ctx, g_audio_frame);
            if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
                break;
            }
            if (ret < 0) {
                break;
            }
            video_audio_queue_or_hold(audio_tb, t);
            if (g_audio_hold_frame) {
                break;
            }
        }
        av_packet_free(&pkt);
    }

    /* Finally: if we still need more audio (queue empty, no hold frame),
     * read from the demuxer. Stop when audio PTS exceeds t. */
    if (!g_audio_hold_frame) {
        AVPacket *pkt = av_packet_alloc();
        if (pkt) {
            while (av_read_frame(g_fmt_ctx, pkt) >= 0) {
                if (pkt->stream_index == g_audio_stream) {
                    if (avcodec_send_packet(g_audio_codec_ctx, pkt) == 0) {
                        while (1) {
                            int ret = avcodec_receive_frame(g_audio_codec_ctx, g_audio_frame);
                            if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
                                break;
                            }
                            if (ret < 0) {
                                break;
                            }
                            video_audio_queue_or_hold(audio_tb, t);
                            if (g_audio_hold_frame) {
                                break;
                            }
                        }
                    }
                }
                av_packet_unref(pkt);
                if (g_audio_hold_frame) {
                    break;
                }
            }
            av_packet_free(&pkt);
        }
    }
}

void video_audio_start(void)
{
    if (!g_audio_device || g_audio_started) {
        return;
    }
    SDL_PauseAudioDevice(g_audio_device, 0);
    g_audio_started = 1;
}

void video_audio_stop(void)
{
    if (!g_audio_device) {
        return;
    }
    SDL_PauseAudioDevice(g_audio_device, 1);
    SDL_ClearQueuedAudio(g_audio_device);
    g_audio_started = 0;
}

void video_close(void)
{
    video_audio_stop();

    if (g_texture) {
        SDL_DestroyTexture(g_texture);
        g_texture = NULL;
    }
    if (g_sws_ctx) {
        sws_freeContext(g_sws_ctx);
        g_sws_ctx = NULL;
    }
    if (g_rgb_frame) {
        av_frame_free(&g_rgb_frame);
        g_rgb_frame = NULL;
    }
    if (g_frame) {
        av_frame_free(&g_frame);
        g_frame = NULL;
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
    if (g_audio_device) {
        SDL_CloseAudioDevice(g_audio_device);
        g_audio_device = 0;
    }
    if (g_fmt_ctx) {
        avformat_close_input(&g_fmt_ctx);
        g_fmt_ctx = NULL;
    }

    /* Free any remaining queued audio packets. */
    while (g_audio_pkt_head) {
        AudioPktNode *node = g_audio_pkt_head;
        av_packet_free(&node->pkt);
        g_audio_pkt_head = node->next;
        free(node);
    }
    g_audio_pkt_tail = NULL;

    g_video_stream = -1;
    g_audio_stream = -1;
    g_duration = 0.0;
    g_open = 0;
    g_have_frame = 0;
    g_frame_pts = 0.0;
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
