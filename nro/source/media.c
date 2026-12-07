/* Ogg page reader used only to measure how long a clip lasts.
 *
 * The Switch build has no Theora decoder, but keyframes.cfg still points at
 * the level's climax .ogv. The Ogg container's last granule position gives the
 * clip length without decoding a single frame, which is all the play view
 * needs to keep the final artwork moving until the ending is over. */
#include "media.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t read_le32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t read_be32(const unsigned char *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint16_t read_be16(const unsigned char *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint64_t read_le64(const unsigned char *p)
{
    uint64_t value = 0;
    for (int i = 7; i >= 0; i--) {
        value = (value << 8) | p[i];
    }
    return value;
}

typedef struct {
    uint32_t serial;
    int codec; /* 0 unknown, 1 Vorbis, 2 Theora */
    uint32_t sample_rate;
    uint32_t fps_num;
    uint32_t fps_den;
    int kfg_shift;
    uint64_t last_granule;
    int has_granule;
} ogg_stream;

double media_ogg_duration(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        return 0.0;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return 0.0;
    }
    long length = ftell(file);
    if (length <= 0 || length > 64L * 1024L * 1024L) {
        fclose(file);
        return 0.0;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return 0.0;
    }

    unsigned char *data = (unsigned char *)malloc((size_t)length);
    if (!data) {
        fclose(file);
        return 0.0;
    }
    size_t got = fread(data, 1, (size_t)length, file);
    fclose(file);
    if (got < 64) {
        free(data);
        return 0.0;
    }

    ogg_stream streams[8];
    memset(streams, 0, sizeof(streams));
    int stream_count = 0;

    size_t at = 0;
    while (at + 27 <= got) {
        if (memcmp(data + at, "OggS", 4) != 0) {
            at++;
            continue;
        }
        if (at + 27 > got) {
            break;
        }
        int segments = data[at + 26];
        if (at + 27 + (size_t)segments > got) {
            break;
        }
        size_t body_size = 0;
        for (int i = 0; i < segments; i++) {
            body_size += data[at + 27 + (size_t)i];
        }
        size_t body = at + 27 + (size_t)segments;
        if (body + body_size > got) {
            break;
        }

        uint32_t serial = read_le32(data + at + 14);
        uint64_t granule = read_le64(data + at + 6);

        int slot = -1;
        for (int i = 0; i < stream_count; i++) {
            if (streams[i].serial == serial) {
                slot = i;
                break;
            }
        }
        if (slot < 0 && stream_count < (int)(sizeof(streams) / sizeof(streams[0]))) {
            slot = stream_count++;
            streams[slot].serial = serial;
        }

        if (slot >= 0) {
            ogg_stream *stream = &streams[slot];
            if (stream->codec == 0 && body_size >= 16) {
                if (memcmp(data + body, "\x01vorbis", 7) == 0) {
                    stream->codec = 1;
                    stream->sample_rate = read_le32(data + body + 12);
                } else if (body_size >= 42 && memcmp(data + body, "\x80theora", 7) == 0) {
                    stream->codec = 2;
                    stream->fps_num = read_be32(data + body + 22);
                    stream->fps_den = read_be32(data + body + 26);
                    uint16_t quality_shift = read_be16(data + body + 40);
                    stream->kfg_shift = (quality_shift >> 5) & 31;
                }
            }
            /* A granule of all ones means the page completes no packet. */
            if (granule != UINT64_MAX) {
                stream->last_granule = granule;
                stream->has_granule = 1;
            }
        }

        at = body + body_size;
    }

    double best = 0.0;
    for (int i = 0; i < stream_count; i++) {
        const ogg_stream *stream = &streams[i];
        if (!stream->has_granule) {
            continue;
        }
        double seconds = 0.0;
        if (stream->codec == 1 && stream->sample_rate > 0) {
            seconds = (double)stream->last_granule / (double)stream->sample_rate;
        } else if (stream->codec == 2 && stream->fps_num > 0 && stream->fps_den > 0) {
            /* Theora packs the previous keyframe index and the frames since it
             * into one number: absolute frame = keyframe + offset. */
            uint64_t mask = (stream->kfg_shift > 0) ? ((1ULL << stream->kfg_shift) - 1ULL) : 0ULL;
            uint64_t frames = (stream->last_granule >> stream->kfg_shift) + (stream->last_granule & mask);
            seconds = (double)frames * (double)stream->fps_den / (double)stream->fps_num;
        }
        if (seconds > best) {
            best = seconds;
        }
    }

    free(data);
    return best;
}
