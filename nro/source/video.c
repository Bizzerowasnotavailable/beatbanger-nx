/* Climax .ogv playback for the ending phase.
 *
 * Uses FFmpeg (libavformat + libavcodec + libswscale), already present in
 * devkitPro's portlibs, to demux Ogg and decode Theora video frames. Each
 * decoded frame is converted YUV420P -> RGBA and uploaded to an SDL
 * streaming texture for full-screen display.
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

#include <stdio.h>
#include <string.h>

static AVFormatContext *g_fmt_ctx = NULL;
static AVCodecContext *g_codec_ctx = NULL;
static int g_video_stream = -1;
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

/* Decode the next frame from the demuxer into g_frame. Returns 1 when a
 * frame is available, 0 at end of stream. Sets g_frame_pts to the frame's
 * presentation time in seconds. */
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

    if (avformat_open_input(&g_fmt_ctx, path, NULL, NULL) != 0) {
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
    for (unsigned i = 0; i < g_fmt_ctx->nb_streams; i++) {
        if (g_fmt_ctx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
            g_video_stream = (int)i;
            break;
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
     * is decoded exactly once. */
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

    /* Create the streaming texture on first use, then refresh it. */
    if (!g_texture) {
        g_texture = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_RGBA8888,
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

void video_close(void)
{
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
    if (g_fmt_ctx) {
        avformat_close_input(&g_fmt_ctx);
        g_fmt_ctx = NULL;
    }

    g_video_stream = -1;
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
}
