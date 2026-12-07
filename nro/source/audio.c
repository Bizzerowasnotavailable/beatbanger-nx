/* SDL audio mixer for the level song, decoded with stb_vorbis.
 *
 * The whole song is decoded once at level start and converted to the device
 * format through SDL_AudioStream. A pull callback then streams it, loops it
 * when the chart outlasts the track (the original does the same for base_level,
 * a 45 s song behind a 91 s chart), mixes hit clicks on top and reports how
 * many frames have been played. The chart clock reads that position, so notes
 * are timed against the song instead of the wall clock. */
#include "audio.h"

#include <SDL2/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stb_vorbis.h"

#define VOICES 6
#define CLICK_MS 45

static SDL_AudioDeviceID g_device;
static SDL_AudioSpec g_have;
static short *g_music;
static Uint32 g_music_frames;
static Uint32 g_cursor;
static Uint32 g_played_frames;
static int g_loaded;
static int g_ready;
static int g_playing;
static char g_error[240];

static int g_muffled;
static float g_lowpass;

static short g_click[CLICK_MS * 48];
static int g_click_len;
static int g_voice[VOICES];
static int g_voice_age[VOICES];

const char *audio_error(void)
{
    return g_error;
}

static void build_click(int rate)
{
    int frames = rate * CLICK_MS / 1000;
    if (frames > (int)(sizeof(g_click) / sizeof(g_click[0]))) {
        frames = (int)(sizeof(g_click) / sizeof(g_click[0]));
    }
    for (int i = 0; i < frames; i++) {
        double t = (double)i / (double)rate;
        double fade = exp(-t * 90.0);
        double tone = sin(2.0 * M_PI * 1050.0 * t);
        g_click[i] = (short)(tone * fade * 9000.0);
    }
    g_click_len = frames;
}

static void mix(void *userdata, Uint8 *stream, int len)
{
    (void)userdata;
    short *out = (short *)stream;
    int frames = len / (int)sizeof(short) / (g_have.channels ? g_have.channels : 1);
    for (int i = 0; i < frames; i++) {
        int sample = 0;
        if (g_loaded && g_cursor < g_music_frames) {
            sample = g_music[g_cursor * 2];
            g_cursor++;
            g_played_frames++;
            if (g_cursor >= g_music_frames) {
                g_cursor = 0; /* loop: charts can outlast the track */
            }
        }
        for (int v = 0; v < VOICES; v++) {
            if (g_voice[v] < 0) {
                continue;
            }
            int index = g_voice[v];
            if (index < g_click_len) {
                sample += g_click[index];
                g_voice[v] = index + 1;
                g_voice_age[v]++;
            }
            if (g_voice[v] >= g_click_len) {
                g_voice[v] = -1;
            }
        }
        if (g_muffled) {
            g_lowpass += 0.045f * ((float)sample - g_lowpass);
            sample = (int)(g_lowpass * 1.2f);
        } else {
            g_lowpass = (float)sample;
        }
        if (sample > 32767) {
            sample = 32767;
        } else if (sample < -32768) {
            sample = -32768;
        }
        short value = (short)sample;
        for (int c = 0; c < g_have.channels; c++) {
            out[i * g_have.channels + c] = value;
        }
    }
}

int audio_init(void)
{
    if (g_ready) {
        return 0;
    }
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        snprintf(g_error, sizeof(g_error), "SDL audio init: %s", SDL_GetError());
        return -1;
    }
    SDL_AudioSpec want;
    SDL_zero(want);
    want.freq = 48000;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 2048;
    want.callback = mix;
    g_device = SDL_OpenAudioDevice(NULL, 0, &want, &g_have, 0);
    if (g_device == 0) {
        snprintf(g_error, sizeof(g_error), "audio device: %s", SDL_GetError());
        return -1;
    }
    if (SDL_AUDIO_ISFLOAT(g_have.format) || !SDL_AUDIO_ISSIGNED(g_have.format)) {
        snprintf(g_error, sizeof(g_error), "unexpected device format 0x%04x", g_have.format);
        g_have.format = AUDIO_S16SYS;
    }
    for (int v = 0; v < VOICES; v++) {
        g_voice[v] = -1;
    }
    SDL_PauseAudioDevice(g_device, 1);
    build_click(g_have.freq);
    g_ready = 1;
    return 0;
}

void audio_unload(void)
{
    if (g_ready) {
        SDL_PauseAudioDevice(g_device, 1);
    }
    free(g_music);
    g_music = NULL;
    g_music_frames = 0;
    g_loaded = 0;
    g_cursor = 0;
    g_played_frames = 0;
    g_playing = 0;
}

int audio_load(const char *ogg_path)
{
    audio_unload();
    if (audio_init() != 0) {
        return -1;
    }

    int channels = 0;
    int rate = 0;
    short *raw = NULL;
    int frames = stb_vorbis_decode_filename(ogg_path, &channels, &rate, &raw);
    if (frames <= 0 || !raw || channels <= 0 || rate <= 0) {
        snprintf(g_error, sizeof(g_error), "decode %s: %d", ogg_path, frames);
        free(raw);
        return -1;
    }

    SDL_AudioStream *stream = SDL_NewAudioStream(AUDIO_S16SYS, (Uint8)channels, rate, g_have.format,
                                                 (Uint8)(g_have.channels ? g_have.channels : 2), g_have.freq);
    if (!stream) {
        snprintf(g_error, sizeof(g_error), "resample: %s", SDL_GetError());
        free(raw);
        return -1;
    }
    if (SDL_AudioStreamPut(stream, raw, frames * channels * (int)sizeof(short)) != 0) {
        snprintf(g_error, sizeof(g_error), "stream put: %s", SDL_GetError());
        SDL_FreeAudioStream(stream);
        free(raw);
        return -1;
    }
    SDL_AudioStreamFlush(stream);
    int available = SDL_AudioStreamAvailable(stream);
    if (available <= 0) {
        snprintf(g_error, sizeof(g_error), "stream empty");
        SDL_FreeAudioStream(stream);
        free(raw);
        return -1;
    }
    short *converted = (short *)malloc((size_t)available);
    if (!converted) {
        snprintf(g_error, sizeof(g_error), "out of memory for %d bytes", available);
        SDL_FreeAudioStream(stream);
        free(raw);
        return -1;
    }
    int got = SDL_AudioStreamGet(stream, converted, available);
    SDL_FreeAudioStream(stream);
    free(raw);
    if (got <= 0) {
        snprintf(g_error, sizeof(g_error), "stream get: %s", SDL_GetError());
        free(converted);
        return -1;
    }
    g_music = converted;
    int frame_bytes = (int)sizeof(short) * (g_have.channels ? g_have.channels : 1);
    g_music_frames = (Uint32)got / (Uint32)frame_bytes;
    g_loaded = 1;
    return 0;
}

void audio_play(void)
{
    if (!g_loaded || !g_ready) {
        return;
    }
    SDL_LockAudioDevice(g_device);
    g_cursor = 0;
    g_played_frames = 0;
    for (int v = 0; v < VOICES; v++) {
        g_voice[v] = -1;
    }
    SDL_UnlockAudioDevice(g_device);
    SDL_PauseAudioDevice(g_device, 0);
    g_playing = 1;
}

void audio_stop(void)
{
    if (!g_ready) {
        return;
    }
    SDL_PauseAudioDevice(g_device, 1);
    g_playing = 0;
}

void audio_hit(void)
{
    if (!g_ready || !g_playing || g_click_len == 0) {
        return;
    }
    SDL_LockAudioDevice(g_device);
    int slot = 0;
    for (int v = 0; v < VOICES; v++) {
        if (g_voice[v] < 0) {
            slot = v;
            break;
        }
        if (g_voice_age[v] < g_voice_age[slot]) {
            slot = v;
        }
    }
    g_voice[slot] = 0;
    g_voice_age[slot] = 0;
    SDL_UnlockAudioDevice(g_device);
}

void audio_set_muffled(int on)
{
    g_muffled = on != 0;
}

double audio_position(void)
{
    if (!g_loaded || !g_ready) {
        return 0.0;
    }
    SDL_LockAudioDevice(g_device);
    Uint32 played = g_played_frames;
    SDL_UnlockAudioDevice(g_device);
    /* The callback fills a device buffer that reaches the speakers one buffer
     * later, so the count above is ahead of what is heard by g_have.samples.
     * The chart clock and the picture both read this, and both have to agree
     * with the audio or the animation sits off the beat. */
    Uint32 buffer = g_have.samples;
    if (played <= buffer) {
        return 0.0;
    }
    return (double)(played - buffer) / (double)g_have.freq;
}

double audio_length(void)
{
    if (!g_loaded || g_have.freq <= 0) {
        return 0.0;
    }
    return (double)g_music_frames / (double)g_have.freq;
}

int audio_rate(void)
{
    return g_ready ? g_have.freq : 0;
}

int audio_channels(void)
{
    return g_ready ? g_have.channels : 0;
}
