/* SDL audio mixer for the menu loop and the level song, decoded with
 * stb_vorbis.
 *
 * Two tracks can be resident at once: the menu songs under
 * data/_common/cutscene are decoded once and kept, and a level song is
 * decoded at start and replaces the active one. The mixer streams whichever
 * track is active, loops it when the chart outlasts the music (the original
 * does the same for base_level, a 45 s song behind a 91 s chart), mixes hit
 * clicks on top and reports how many frames have been played. The chart clock
 * reads that position, so notes are timed against the song instead of the
 * wall clock. */
#include "audio.h"

#include <SDL2/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stb_vorbis.h"

void bb_log(const char *fmt, ...);

#define VOICES 6
#define CLICK_MS 45

typedef struct {
    short *data;
    Uint32 frames;
} track;

static SDL_AudioDeviceID g_device;
static SDL_AudioSpec g_have;
static track g_song;
static track g_menu;
static track g_scene; /* one cutscene panel, decoded on demand */
static track *g_active;
static int g_active_loops = 1;
static Uint32 g_cursor;
static Uint32 g_played_frames;
static int g_ready;
static int g_playing;
static int g_paused;
static int g_has_menu;
static char g_error[240];

/* Background song decode state. */
static SDL_Thread *g_load_thread;
static SDL_mutex *g_load_lock;
static int g_load_busy;
static int g_load_ready;
static short *g_load_data;
static Uint32 g_load_frames;
static char g_load_path[512];

static int g_muffled;
static float g_lowpass;

/* 0..100 faders from the settings screen. Master scales every bus; each bus
 * also has its own level. Defaults are full volume so an old settings file
 * without these keys behaves exactly like before. */
static int g_vol_master = 100;
static int g_vol_music = 100;
static int g_vol_sfx = 100;
static int g_vol_voice = 100;

static int clamp_volume(int percent)
{
    if (percent < 0) {
        return 0;
    }
    if (percent > 100) {
        return 100;
    }
    return percent;
}

void audio_set_volume(int channel, int percent)
{
    percent = clamp_volume(percent);
    switch (channel) {
    case AUDIO_VOL_MASTER:
        g_vol_master = percent;
        break;
    case AUDIO_VOL_MUSIC:
        g_vol_music = percent;
        break;
    case AUDIO_VOL_SFX:
        g_vol_sfx = percent;
        break;
    case AUDIO_VOL_VOICE:
        g_vol_voice = percent;
        break;
    default:
        break;
    }
}

int audio_volume(int channel)
{
    switch (channel) {
    case AUDIO_VOL_MASTER:
        return g_vol_master;
    case AUDIO_VOL_MUSIC:
        return g_vol_music;
    case AUDIO_VOL_SFX:
        return g_vol_sfx;
    case AUDIO_VOL_VOICE:
        return g_vol_voice;
    default:
        return 100;
    }
}

/* Cutscene PCM queued by the video player. It mixes through this same device
 * (the Switch only gives us one reliably audible output) and silences the
 * looping song while it is active, so the climax clip is heard on its own
 * instead of under the track. */
static short *g_extra;
static Uint32 g_extra_frames;
static Uint32 g_extra_capacity;
static Uint32 g_extra_cursor;
static int g_extra_on;

static short g_click[CLICK_MS * 48];
static int g_click_len;
static int g_voice[VOICES];
static int g_voice_age[VOICES];

/* Base-pack one-shots. Each slot restarts when replayed, so holding a menu
 * direction cannot stack a dozen copies of the same sound. */
static struct {
    short *data;
    Uint32 frames;
    Uint32 cursor;
    int active;
} g_sfx[BB_SFX_COUNT];

/* Per-level voice_bank clips. */
static struct {
    short *data;
    Uint32 frames;
    Uint32 cursor;
    int active;
} g_voice_clips[BB_VOICE_CLIPS];
static int g_voice_clip_count;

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
    int music_gain = (g_vol_master * g_vol_music + 50) / 100;
    int sfx_gain = (g_vol_master * g_vol_sfx + 50) / 100;
    int voice_gain = (g_vol_master * g_vol_voice + 50) / 100;
    for (int i = 0; i < frames; i++) {
        int sample = 0;
        /* Paused freezes the song and the cutscene clip, not the interface
         * sounds: the pause menu still needs its move and confirm beeps. */
        if (g_active && !g_paused && g_cursor < g_active->frames) {
            int gain = g_active == &g_scene ? voice_gain : music_gain;
            sample = g_extra_on ? 0 : g_active->data[g_cursor * 2] * gain / 100;
            g_cursor++;
            g_played_frames++;
            if (g_cursor >= g_active->frames && g_active_loops) {
                g_cursor = 0; /* loop: charts can outlast the track */
            }
        }
        if (g_extra_on && !g_paused && g_extra_cursor < g_extra_frames) {
            int left = g_extra[g_extra_cursor * 2];
            int right = g_extra[g_extra_cursor * 2 + 1];
            sample += (left + right) / 2 * voice_gain / 100;
            g_extra_cursor++;
        }
        for (int s = 0; s < BB_SFX_COUNT; s++) {
            if (!g_sfx[s].active) {
                continue;
            }
            if (g_sfx[s].cursor < g_sfx[s].frames) {
                int left = g_sfx[s].data[g_sfx[s].cursor * 2];
                int right = g_sfx[s].data[g_sfx[s].cursor * 2 + 1];
                int gain = s == BB_SFX_CLIMAX ? voice_gain : sfx_gain;
                sample += (left + right) / 2 * gain / 100;
                g_sfx[s].cursor++;
            } else {
                g_sfx[s].active = 0;
            }
        }
        for (int v = 0; v < g_voice_clip_count; v++) {
            if (!g_voice_clips[v].active) {
                continue;
            }
            if (g_voice_clips[v].cursor < g_voice_clips[v].frames) {
                int left = g_voice_clips[v].data[g_voice_clips[v].cursor * 2];
                int right = g_voice_clips[v].data[g_voice_clips[v].cursor * 2 + 1];
                sample += (left + right) / 2 * voice_gain / 100;
                g_voice_clips[v].cursor++;
            } else {
                g_voice_clips[v].active = 0;
            }
        }
        for (int v = 0; v < VOICES; v++) {
            if (g_voice[v] < 0) {
                continue;
            }
            int index = g_voice[v];
            if (index < g_click_len) {
                sample += g_click[index] * sfx_gain / 100;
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

static void reset_voices(void)
{
    for (int v = 0; v < VOICES; v++) {
        g_voice[v] = -1;
        g_voice_age[v] = 0;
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
    reset_voices();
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
    free(g_song.data);
    free(g_menu.data);
    free(g_scene.data);
    for (int s = 0; s < BB_SFX_COUNT; s++) {
        free(g_sfx[s].data);
        g_sfx[s].data = NULL;
        g_sfx[s].frames = 0;
        g_sfx[s].cursor = 0;
        g_sfx[s].active = 0;
    }
    for (int v = 0; v < g_voice_clip_count; v++) {
        free(g_voice_clips[v].data);
        memset(&g_voice_clips[v], 0, sizeof(g_voice_clips[v]));
    }
    g_voice_clip_count = 0;
    free(g_extra);
    g_extra = NULL;
    g_extra_frames = 0;
    g_extra_capacity = 0;
    g_extra_cursor = 0;
    g_extra_on = 0;
    g_song.data = NULL;
    g_song.frames = 0;
    g_menu.data = NULL;
    g_menu.frames = 0;
    g_scene.data = NULL;
    g_scene.frames = 0;
    g_active = NULL;
    g_active_loops = 1;
    g_has_menu = 0;
    g_cursor = 0;
    g_played_frames = 0;
    g_playing = 0;
    g_paused = 0;
    g_muffled = 0;
    g_lowpass = 0.0f;
    audio_load_cancel();
    if (g_load_lock) {
        SDL_DestroyMutex(g_load_lock);
        g_load_lock = NULL;
    }
}

/* Decodes an OGG into the device format. Caller frees. */
static short *decode_track(const char *ogg_path, Uint32 *frames_out)
{
    int channels = 0;
    int rate = 0;
    short *raw = NULL;
    int frames = stb_vorbis_decode_filename(ogg_path, &channels, &rate, &raw);
    if (frames <= 0 || !raw || channels <= 0 || rate <= 0) {
        snprintf(g_error, sizeof(g_error), "decode %s: %d", ogg_path, frames);
        free(raw);
        return NULL;
    }

    SDL_AudioStream *stream = SDL_NewAudioStream(AUDIO_S16SYS, (Uint8)channels, rate, g_have.format,
                                                 (Uint8)(g_have.channels ? g_have.channels : 2), g_have.freq);
    if (!stream) {
        snprintf(g_error, sizeof(g_error), "resample: %s", SDL_GetError());
        free(raw);
        return NULL;
    }
    if (SDL_AudioStreamPut(stream, raw, frames * channels * (int)sizeof(short)) != 0) {
        snprintf(g_error, sizeof(g_error), "stream put: %s", SDL_GetError());
        SDL_FreeAudioStream(stream);
        free(raw);
        return NULL;
    }
    SDL_AudioStreamFlush(stream);
    int available = SDL_AudioStreamAvailable(stream);
    if (available <= 0) {
        snprintf(g_error, sizeof(g_error), "stream empty");
        SDL_FreeAudioStream(stream);
        free(raw);
        return NULL;
    }
    short *converted = (short *)malloc((size_t)available);
    if (!converted) {
        snprintf(g_error, sizeof(g_error), "out of memory for %d bytes", available);
        SDL_FreeAudioStream(stream);
        free(raw);
        return NULL;
    }
    int got = SDL_AudioStreamGet(stream, converted, available);
    SDL_FreeAudioStream(stream);
    free(raw);
    if (got <= 0) {
        snprintf(g_error, sizeof(g_error), "stream get: %s", SDL_GetError());
        free(converted);
        return NULL;
    }
    int frame_bytes = (int)sizeof(short) * (g_have.channels ? g_have.channels : 1);
    *frames_out = (Uint32)got / (Uint32)frame_bytes;
    return converted;
}

/* Background song decode: the worker turns the OGG into device PCM while the
 * splash and the lead-in run, so the song no longer blocks the start. */
static int load_worker(void *data)
{
    (void)data;
    Uint32 frames = 0;
    short *pcm = decode_track(g_load_path, &frames);
    SDL_LockMutex(g_load_lock);
    g_load_data = pcm;
    g_load_frames = frames;
    g_load_ready = 1;
    g_load_busy = 0;
    SDL_UnlockMutex(g_load_lock);
    return 0;
}

int audio_load_async(const char *ogg_path)
{
    if (audio_init() != 0) {
        return -1;
    }
    if (g_load_busy) {
        return -1;
    }
    if (g_load_thread) {
        SDL_WaitThread(g_load_thread, NULL);
        g_load_thread = NULL;
    }
    if (!g_load_lock) {
        g_load_lock = SDL_CreateMutex();
    }
    if (!g_load_lock) {
        return -1;
    }
    snprintf(g_load_path, sizeof(g_load_path), "%s", ogg_path);
    SDL_LockMutex(g_load_lock);
    g_load_ready = 0;
    g_load_busy = 1;
    SDL_UnlockMutex(g_load_lock);
    g_load_thread = SDL_CreateThreadWithStackSize(load_worker, "bb-song", 512 * 1024, NULL);
    if (!g_load_thread) {
        g_load_busy = 0;
        return -1;
    }
    return 0;
}

/* 0 while decoding, 1 when the song is installed, -1 when the decode failed. */
int audio_load_poll(void)
{
    if (!g_load_lock) {
        return -1;
    }
    SDL_LockMutex(g_load_lock);
    int ready = g_load_ready;
    short *pcm = g_load_data;
    Uint32 frames = g_load_frames;
    if (ready) {
        g_load_data = NULL;
        g_load_ready = 0;
    }
    SDL_UnlockMutex(g_load_lock);
    if (!ready) {
        return 0;
    }
    if (!pcm) {
        return -1;
    }
    SDL_LockAudioDevice(g_device);
    free(g_song.data);
    g_song.data = pcm;
    g_song.frames = frames;
    g_active = NULL;
    g_cursor = 0;
    g_played_frames = 0;
    g_muffled = 0;
    g_lowpass = 0.0f;
    SDL_UnlockAudioDevice(g_device);
    return 1;
}

/* Drops a decode that is still running, for a run that is being left. */
void audio_load_cancel(void)
{
    if (g_load_thread) {
        SDL_WaitThread(g_load_thread, NULL);
        g_load_thread = NULL;
    }
    if (!g_load_lock) {
        return;
    }
    SDL_LockMutex(g_load_lock);
    if (g_load_data) {
        free(g_load_data);
        g_load_data = NULL;
    }
    g_load_ready = 0;
    g_load_busy = 0;
    SDL_UnlockMutex(g_load_lock);
}

int audio_load(const char *ogg_path)
{
    if (audio_init() != 0) {
        return -1;
    }
    Uint32 frames = 0;
    short *data = decode_track(ogg_path, &frames);
    if (!data) {
        return -1;
    }

    SDL_LockAudioDevice(g_device);
    free(g_song.data);
    g_song.data = data;
    g_song.frames = frames;
    g_active = NULL;
    g_cursor = 0;
    g_played_frames = 0;
    g_muffled = 0;
    g_lowpass = 0.0f;
    SDL_UnlockAudioDevice(g_device);
    return 0;
}

/* Loads a menu track once and keeps it next to the level song, so going back
 * to the menu does not decode it again. Failure is not fatal: the menu simply
 * stays silent. */
int audio_menu_load(const char *ogg_path)
{
    if (audio_init() != 0) {
        return -1;
    }
    Uint32 frames = 0;
    short *data = decode_track(ogg_path, &frames);
    if (!data) {
        return -1;
    }

    SDL_LockAudioDevice(g_device);
    free(g_menu.data);
    g_menu.data = data;
    g_menu.frames = frames;
    g_has_menu = 1;
    SDL_UnlockAudioDevice(g_device);
    return 0;
}

static void start_track(track *selected, int loops)
{
    if (!selected || !selected->data || !g_ready) {
        return;
    }
    SDL_LockAudioDevice(g_device);
    g_active = selected;
    g_active_loops = loops;
    g_cursor = 0;
    g_played_frames = 0;
    reset_voices();
    for (int s = 0; s < BB_SFX_COUNT; s++) {
        g_sfx[s].active = 0;
    }
    g_muffled = 0;
    g_lowpass = 0.0f;
    SDL_UnlockAudioDevice(g_device);
    SDL_PauseAudioDevice(g_device, 0);
    g_playing = 1;
    g_paused = 0;
}

void audio_play(void)
{
    start_track(&g_song, 1);
}

void audio_menu_play(void)
{
    if (g_has_menu) {
        start_track(&g_menu, 1);
    }
}

void audio_stop(void)
{
    if (!g_ready) {
        return;
    }
    SDL_LockAudioDevice(g_device);
    g_extra_on = 0;
    g_extra_cursor = 0;
    g_extra_frames = 0;
    for (int s = 0; s < BB_SFX_COUNT; s++) {
        g_sfx[s].active = 0;
    }
    SDL_UnlockAudioDevice(g_device);
    SDL_PauseAudioDevice(g_device, 1);
    g_playing = 0;
    g_paused = 0;
}

void audio_pause(void)
{
    if (!g_ready || g_paused) {
        return;
    }
    /* Freeze the mixer, not the device. Pausing the device made every sound
     * effect unpause it again, so a pause-menu beep restarted the song. The
     * played-frame counter stops with the song, so the chart clock stops too. */
    g_paused = 1;
}

void audio_resume(void)
{
    if (!g_ready || !g_paused) {
        return;
    }
    g_paused = 0;
    SDL_PauseAudioDevice(g_device, 0);
}

int audio_sfx_load(int id, const char *ogg_path)
{
    if (id < 0 || id >= BB_SFX_COUNT || !ogg_path || !ogg_path[0]) {
        return -1;
    }
    if (audio_init() != 0) {
        return -1;
    }
    Uint32 frames = 0;
    short *data = decode_track(ogg_path, &frames);
    if (!data) {
        return -1;
    }
    SDL_LockAudioDevice(g_device);
    free(g_sfx[id].data);
    g_sfx[id].data = data;
    g_sfx[id].frames = frames;
    g_sfx[id].cursor = 0;
    g_sfx[id].active = 0;
    SDL_UnlockAudioDevice(g_device);
    return 0;
}

int audio_voice_load(const char *ogg_path)
{
    if (!ogg_path || !ogg_path[0] || g_voice_clip_count >= BB_VOICE_CLIPS) {
        return -1;
    }
    if (audio_init() != 0) {
        return -1;
    }
    Uint32 frames = 0;
    short *data = decode_track(ogg_path, &frames);
    if (!data) {
        return -1;
    }
    int slot = g_voice_clip_count++;
    SDL_LockAudioDevice(g_device);
    g_voice_clips[slot].data = data;
    g_voice_clips[slot].frames = frames;
    g_voice_clips[slot].cursor = 0;
    g_voice_clips[slot].active = 0;
    SDL_UnlockAudioDevice(g_device);
    return slot;
}

void audio_voice_play(int slot)
{
    if (!g_ready || slot < 0 || slot >= g_voice_clip_count || !g_voice_clips[slot].data) {
        return;
    }
    SDL_LockAudioDevice(g_device);
    int playing = 0;
    for (int v = 0; v < g_voice_clip_count; v++) {
        if (g_voice_clips[v].active) {
            playing++;
        }
    }
    if (g_voice_clips[slot].active || playing >= 4) {
        SDL_UnlockAudioDevice(g_device);
        return;
    }
    g_voice_clips[slot].cursor = 0;
    g_voice_clips[slot].active = 1;
    SDL_UnlockAudioDevice(g_device);
    SDL_PauseAudioDevice(g_device, 0);
}

void audio_voice_unload_all(void)
{
    if (!g_ready) {
        return;
    }
    SDL_LockAudioDevice(g_device);
    for (int v = 0; v < g_voice_clip_count; v++) {
        free(g_voice_clips[v].data);
        memset(&g_voice_clips[v], 0, sizeof(g_voice_clips[v]));
    }
    g_voice_clip_count = 0;
    SDL_UnlockAudioDevice(g_device);
}

void audio_sfx_play(int id)
{
    if (!g_ready || id < 0 || id >= BB_SFX_COUNT || !g_sfx[id].data || g_sfx[id].frames == 0) {
        return;
    }
    SDL_LockAudioDevice(g_device);
    g_sfx[id].cursor = 0;
    g_sfx[id].active = 1;
    SDL_UnlockAudioDevice(g_device);
    SDL_PauseAudioDevice(g_device, 0);
}

void audio_hit(void)
{
    if (!g_ready || !g_playing || g_paused || g_click_len == 0) {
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

/* Cutscene playback: the decoded clip is appended ahead of playback on the
 * mixer's own thread, and the mixer stops advancing the song's samples while
 * it is active (the clock still advances, so the video keeps its timing). */
int audio_extra_begin(void)
{
    if (audio_init() != 0) {
        return -1;
    }
    SDL_LockAudioDevice(g_device);
    g_extra_on = 1;
    g_extra_cursor = 0;
    g_extra_frames = 0;
    SDL_UnlockAudioDevice(g_device);
    bb_log("mixer: extra begin, device %d Hz %d ch", g_have.freq, g_have.channels);
    if (g_paused) {
        g_paused = 0;
    }
    SDL_PauseAudioDevice(g_device, 0);
    return 0;
}

void audio_extra_append(const void *pcm, int bytes)
{
    if (!g_ready || !pcm || bytes <= 0) {
        return;
    }
    int frame_bytes = (int)sizeof(short) * 2;
    Uint32 frames = (Uint32)bytes / (Uint32)frame_bytes;
    if (frames == 0) {
        return;
    }
    SDL_LockAudioDevice(g_device);
    if (g_extra_frames + frames > g_extra_capacity) {
        Uint32 capacity = g_extra_capacity ? g_extra_capacity : 48000u;
        while (capacity < g_extra_frames + frames) {
            capacity *= 2;
        }
        short *grown = (short *)realloc(g_extra, (size_t)capacity * 2 * sizeof(short));
        if (!grown) {
            SDL_UnlockAudioDevice(g_device);
            return;
        }
        g_extra = grown;
        g_extra_capacity = capacity;
    }
    memcpy(g_extra + g_extra_frames * 2, pcm, (size_t)frames * 2 * sizeof(short));
    g_extra_frames += frames;
    Uint32 cursor = g_extra_cursor;
    Uint32 total = g_extra_frames;
    SDL_UnlockAudioDevice(g_device);
    static int appends = 0;
    appends++;
    if (appends == 1) {
        bb_log("mixer: extra got %d bytes (%u frames)", bytes, frames);
    } else if ((appends % 120) == 0) {
        bb_log("mixer: extra %u/%u frames consumed", cursor, total);
    }
}

void audio_extra_end(void)
{
    if (!g_ready) {
        return;
    }
    SDL_LockAudioDevice(g_device);
    g_extra_on = 0;
    g_extra_cursor = 0;
    g_extra_frames = 0;
    SDL_UnlockAudioDevice(g_device);
}

double audio_position(void)
{
    if (!g_active || !g_ready) {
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
    if (!g_song.data || g_have.freq <= 0) {
        return 0.0;
    }
    return (double)g_song.frames / (double)g_have.freq;
}

double audio_menu_length(void)
{
    if (!g_menu.data || g_have.freq <= 0) {
        return 0.0;
    }
    return (double)g_menu.frames / (double)g_have.freq;
}

/* Decodes every clip of a cutscene panel and sums them into one scene track,
 * so a line of dialogue and its sound effects play together. The scene track
 * is separate from the menu and song slots and never loops: the panel is over
 * when its audio ends. */
int audio_scene_load(const char *const *paths, int count)
{
    if (audio_init() != 0) {
        return -1;
    }
    short *mixed = NULL;
    Uint32 mixed_frames = 0;

    for (int i = 0; i < count; i++) {
        Uint32 frames = 0;
        short *data = decode_track(paths[i], &frames);
        if (!data) {
            continue;
        }
        if (frames > mixed_frames) {
            short *grown = (short *)realloc(mixed, (size_t)frames * 2 * sizeof(short));
            if (!grown) {
                free(data);
                break;
            }
            memset(grown + (size_t)mixed_frames * 2, 0,
                   (size_t)(frames - mixed_frames) * 2 * sizeof(short));
            mixed = grown;
            mixed_frames = frames;
        }
        for (Uint32 s = 0; s < frames * 2; s++) {
            int value = (int)mixed[s] + (int)data[s];
            if (value > 32767) {
                value = 32767;
            } else if (value < -32768) {
                value = -32768;
            }
            mixed[s] = (short)value;
        }
        free(data);
    }

    if (!mixed) {
        return -1;
    }
    SDL_LockAudioDevice(g_device);
    if (g_active == &g_scene) {
        g_active = NULL;
    }
    free(g_scene.data);
    g_scene.data = mixed;
    g_scene.frames = mixed_frames;
    SDL_UnlockAudioDevice(g_device);
    return 0;
}

void audio_scene_play(void)
{
    if (g_scene.data) {
        start_track(&g_scene, 0);
    }
}

void audio_scene_stop(void)
{
    if (!g_ready) {
        return;
    }
    SDL_LockAudioDevice(g_device);
    if (g_active == &g_scene) {
        g_active = NULL;
        g_cursor = 0;
    }
    SDL_UnlockAudioDevice(g_device);
}

double audio_scene_length(void)
{
    if (!g_scene.data || g_have.freq <= 0) {
        return 0.0;
    }
    return (double)g_scene.frames / (double)g_have.freq;
}

int audio_rate(void)
{
    return g_ready ? g_have.freq : 0;
}

int audio_channels(void)
{
    return g_ready ? g_have.channels : 0;
}
