/* Beat Banger NX - Nintendo Switch front end.
 *
 * Drag-and-drop boot: the install is discovered on the SD card, so copying
 * `Beat Banger/` (or just its `data/` folder) under sdmc:/switch/ is enough.
 * A staged manifest is optional and, when present, is verified before boot.
 *
 * Rendering and input are SDL2; all game logic is the portable engine in
 * ../engine.
 */
#include <switch.h>
#include <SDL2/SDL.h>

#include <dirent.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "bb.h"
#include "audio.h"
#include "cutscene.h"
#include "media.h"
#include "playview.h"
#include "sprites.h"
#include "text.h"
#include "video.h"

#include <SDL2/SDL_image.h>

#define SCREEN_W     1280
#define SCREEN_H     720
#define BB_VERSION   "7.7.0"
#define VISIBLE_SEC  2.2
/* Padding in front of every song. Charts put their first note on 0.0, so
 * without it the note is at the receptor the moment the audio starts. */
#define LEAD_IN_SEC  2.5
#define INPUT_WINDOW 0.180
#define ENDING_FPS   8.0
#define ENDING_MIN   2.0
#define MENU_PULSE_BPM 110.0
#define PATH_MAX_LEN 768

typedef enum {
    VIEW_ERROR = 0,
    VIEW_MENU,
    VIEW_PLAY,
    VIEW_RESULTS,
    VIEW_TITLE,
    VIEW_MODS,
    VIEW_ACHIEVEMENTS,
    VIEW_DIFFICULTY,
    VIEW_MODIFIERS,
    VIEW_OPTIONS,
    VIEW_SPLASH,
    VIEW_CUTSCENE,
    VIEW_EXTRAS,
    VIEW_GALLERY,
    VIEW_SHOP,
} view_t;

typedef struct {
    int up, down, left, right, a, b, plus, x, y, l, r;
    int lane[4]; /* play lanes: B, A, Y, X by default, remappable */
    int raw[SDL_CONTROLLER_BUTTON_MAX]; /* raw controller buttons for rebinding */
} pad_state;

typedef struct {
    SDL_Window *window;
    SDL_Renderer *renderer;
    SDL_GameController *pad;

    bb_arena arena;      /* install metadata + optional manifest */
    bb_arena play_arena; /* one run: chart json + notes */
    bb_install install;
    bb_chartset chartset;
    bb_sprites sprites;
    char sprite_status[192];
    bb_state state;
    uint8_t *judged;

    view_t view;
    char error[1024];

    int level_index;
    int chart_index;
    int menu_offset;
    int volume_index;         /* current volume tab */
    int volume_count;         /* number of volume tabs */
    char volume_names[8][48]; /* volume display names */
    int volume_start[8];      /* starting level index per volume */
    int volume_levels[8];     /* level count per volume */
    /* Circular level portraits for the select carousel, cached by level. */
    SDL_Texture *portraits[3];
    int portrait_index[3];

    /* Chart icons on the difficulty cards, cached by chart. */
    SDL_Texture *chart_icons[4];
    int chart_icon_level[4];
    int chart_icon_chart[4];

    /* Chartset currently parsed for the difficulty screen / a run. */
    int chartset_level;

    /* Pre-song splash screen. */
    SDL_Texture *splash_art;
    double splash_started;

    /* Photo cutscene: the level's pre script before the song, and its post
     * script after the victory screen. */
    bb_cutscene cutscene;
    int cutscene_post;
    int miss_lane;
    double miss_at;
    const char *miss_word; /* WHAT!/BOO!/HUH!/WHAT! for the lost life */
    double fail_at;        /* wall clock when the last life went */
    int seen_scene_transitions;
    double scene_flash_at; /* wall clock of the blink masking a scene switch */
    int hit_lane;
    double hit_at;
    int frozen; /* miss state: the loop stops, the art greys, the song muffles */
    double freeze_time;
    int scroll_side; /* bb_scroll_mode for the play view */
    int botplay;     /* OPTIONS: the game scores every note itself */
    int skip_ending; /* OPTIONS: start at the last 4 notes, straight to the climax */
    int skip_cutscenes; /* OPTIONS: jump over the pre and post photo panels */
    int streamer_mode; /* DEV: skip climax videos, keep the sprite fallback */
    int audio_offset;  /* ms, positive when the TV delays the sound */
    int note_speed;    /* percent, 50..200; 100 is 1.0x */
    int no_hud;        /* hide hearts, score, stars and progress */
    int no_beatbar;    /* hide only the song progress bar */
    int splash_loading; /* the splash is waiting for the level to load */
    int load_ready;     /* the jobs are done: show the first animation frame */
    int pending_skip;   /* SKIP TO ENDING was requested for this run */
    float load_progress; /* real load progress, 0..1 */
    int log_level;     /* 0 off, 1 normal, 2 debug */
    int toys;          /* bit 0: Jasmine toy owned */
    int honks;         /* Jasmine nose honks */
    int owned;         /* shop items, bit per shop item */
    int gallery_views; /* images looked at in the gallery */
    unsigned achievements; /* bit per achievement_def */
    unsigned long long perfect_levels; /* bit per level with a perfect clear */
    unsigned ach_toast_queue;
    int ach_toast_index;
    double ach_toast_at;
    int ach_index;
    int menu_index;
    int mod_index; /* selected row in the main-menu MODS browser */
    int extras_index;  /* row in the EXTRAS hub */
    int gallery_index; /* level art shown in the gallery */
    int shop_index;    /* row in the shop */

    /* Settings overlay: section tab, selected row and an in-progress button
     * rebind. Volumes are 0..100 and are applied to the mixer live. */
    int settings_section;
    int settings_row;
    int binding;
    int master_volume;
    int music_volume;
    int sfx_volume;
    int voice_volume;
    int bind_lane[4];
    int bind_pause;

    /* Progression: levels before this index are playable (0 is always Cathy). */
    int unlocked_levels;
    int unlock_rank[64]; /* retail position of each level index (Vol1 first) */
    int results_index;   /* victory buttons: 0 CONTINUE, 1 RETRY LEVEL */

    double song_time;
    double song_started;
    double skip_start_time; /* song_time to begin at when skip_ending is on */
    double skip_started;    /* wall clock when skip began, -1.0 when inactive */
    double end_time;
    int ending; /* chart is over: let the last sheet finish on its own */
    double ending_at;
    double ending_song;
    int ending_video; /* climax .ogv is playing instead of the sprite loop */
    char ending_clip[PATH_MAX_LEN]; /* path to the climax clip, if any */
    int ending_sfx;                /* level has a dedicated climax .ogg */
    int cursor;
    int result_counted; /* the run's EXP has already been awarded */
    int last_judgement;
    double last_judgement_at;
    int audio_loaded;
    int audio_pending;  /* song decoded, playback waits for the lead-in */
    int audio_decoding; /* song decode is still running on the worker */
    double lead_in;    /* seconds of padding before the song starts */
    double lead_in_at; /* wall clock when the pending song may start */
    /* voice_bank clips preloaded for this run, one audio slot per unique file */
    const char *voice_paths[BB_VOICE_CLIPS];
    int voice_bank_slots[BB_KF_VOICE_BANKS][BB_KF_VOICE_PATHS];
    int voice_slot_map[BB_VOICE_CLIPS]; /* unique index -> audio slot */
    int voice_clip_count;
    SDL_Thread *voice_thread;
    int voice_ready; /* the worker has loaded every clip */
    char voice_dir[PATH_MAX_LEN];
    unsigned voice_rng;
    int paused;
    double pause_started;
    int pause_index;        /* highlighted row on the pause menu */
    int options_from_pause; /* SETTINGS opened from the pause menu */
    int unpausing;       /* 3-2-1 resume countdown in progress */
    double unpause_started; /* wall clock when countdown started */

    /* Menu loop kept decoded next to the level song, so returning from a run
     * does not pay for the decode again. */
    char menu_music_path[PATH_MAX_LEN];
    int menu_music_ready;

    pad_state pad_now;
    pad_state pad_prev;

    /* File-gated self test: sdmc:/switch/beatbanger-nx.selftest autoplays the
     * first level so the play loop can be checked without input hardware. */
    int selftest;
    double selftest_log;
    double selftest_quit;
    int slow_frames; /* diagnostic: frames over 30 ms, capped in the log */
} app;

/* ------------------------------------------------------------------ log */

/* Boot log on the SD card, so a failed scan can be diagnosed without a
 * debugger: sdmc:/switch/beatbanger-nx.log */
static const char *g_log_path = "sdmc:/switch/beatbanger-nx.log";
static int g_log_ready = 0;
static int g_log_level = 1; /* 0 off, 1 normal, 2 debug */

void bb_scan_trace(const char *message);

/* Opened and closed per line on purpose: if the guest dies mid-boot, the last
 * line on the card is the last statement that ran. */
static void log_write(const char *fmt, va_list args)
{
    if (!g_log_ready) {
        return;
    }
    FILE *handle = fopen(g_log_path, "a");
    if (!handle) {
        return;
    }
    fprintf(handle, "[%6u] ", (unsigned)SDL_GetTicks());
    vfprintf(handle, fmt, args);
    fputc('\n', handle);
    fclose(handle);
}

void bb_log(const char *fmt, ...)
{
    if (g_log_level < 1) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    log_write(fmt, args);
    va_end(args);
}

/* Per-frame and per-sheet detail: only written with LOGGING set to DEBUG. */
void bb_log_debug(const char *fmt, ...)
{
    if (g_log_level < 2) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    log_write(fmt, args);
    va_end(args);
}

#define blog(...) bb_log(__VA_ARGS__)

void bb_scan_trace(const char *message)
{
    blog("scan: %s", message);
}

/* ---------------------------------------------------- rank and (S)EXP
 *
 * One global level, exactly like the retail game: clearing a song awards
 * 50 / 100 / 150 EXP by difficulty, failing or giving up costs 10, and the
 * title follows the published rank ladder. Progress lives on the SD card so
 * it survives a reboot. */

static const char *const RANK_NAMES[] = {
    "VIRGIN", "NEWBIE", "AMATEUR", "ROOKIE", "PROFESSIONAL", "PORNSTAR", "THE GOAT", "BEAT BANGER",
};
static const int RANK_EXP[] = { 0, 100, 200, 300, 500, 1000, 3000, 9999 };
#define RANK_COUNT ((int)(sizeof(RANK_NAMES) / sizeof(RANK_NAMES[0])))

static int g_exp;
static const char *g_settings_path = "sdmc:/switch/beatbanger-nx.txt";
static const char *g_legacy_progress_path = "sdmc:/switch/beatbanger-nx.progress";

/* One plain text file holds the rank progress and the options:
 *
 *   exp=250
 *   note_scroll=1
 *   botplay=0
 *   skip_ending=0
 *   skip_cutscenes=0
 *   streamer_mode=0
 *   achievements=0
 *   perfect_levels=0
 *
 * It is read once at boot and rewritten whenever something changes, so the
 * settings survive a reboot the way the retail options do. */
static void settings_save(const app *a)
{
    /* Write a temporary file, then swap it in. A power loss or a pulled SD
     * card can then never leave a half-written save behind. */
    char temp[PATH_MAX_LEN];
    snprintf(temp, sizeof(temp), "%s.tmp", g_settings_path);
    FILE *handle = fopen(temp, "wb");
    if (!handle) {
        blog("settings: cannot write %s", temp);
        return;
    }
    fprintf(handle, "exp=%d\n", g_exp);
    fprintf(handle, "note_scroll=%d\n", a->scroll_side ? 1 : 0);
    fprintf(handle, "botplay=%d\n", a->botplay ? 1 : 0);
    fprintf(handle, "skip_ending=%d\n", a->skip_ending ? 1 : 0);
    fprintf(handle, "skip_cutscenes=%d\n", a->skip_cutscenes ? 1 : 0);
    fprintf(handle, "streamer_mode=%d\n", a->streamer_mode ? 1 : 0);
    fprintf(handle, "audio_offset=%d\n", a->audio_offset);
    fprintf(handle, "note_speed=%d\n", a->note_speed);
    fprintf(handle, "no_hud=%d\n", a->no_hud ? 1 : 0);
    fprintf(handle, "no_beatbar=%d\n", a->no_beatbar ? 1 : 0);
    fprintf(handle, "log_level=%d\n", a->log_level);
    fprintf(handle, "toys=%d\n", a->toys);
    fprintf(handle, "honks=%d\n", a->honks);
    fprintf(handle, "owned=%d\n", a->owned);
    fprintf(handle, "gallery_views=%d\n", a->gallery_views);
    fprintf(handle, "achievements=%u\n", a->achievements);
    fprintf(handle, "perfect_levels=%llu\n", a->perfect_levels);
    fprintf(handle, "master_volume=%d\n", a->master_volume);
    fprintf(handle, "music_volume=%d\n", a->music_volume);
    fprintf(handle, "sfx_volume=%d\n", a->sfx_volume);
    fprintf(handle, "voice_volume=%d\n", a->voice_volume);
    fprintf(handle, "bind_lane0=%d\n", a->bind_lane[0]);
    fprintf(handle, "bind_lane1=%d\n", a->bind_lane[1]);
    fprintf(handle, "bind_lane2=%d\n", a->bind_lane[2]);
    fprintf(handle, "bind_lane3=%d\n", a->bind_lane[3]);
    fprintf(handle, "bind_pause=%d\n", a->bind_pause);
    fprintf(handle, "unlocked_levels=%d\n", a->unlocked_levels);
    if (fflush(handle) != 0 || fclose(handle) != 0) {
        remove(temp);
        blog("settings: write failed");
        return;
    }
    /* POSIX rename replaces the target. On FAT it can refuse, so retry once
     * after removing the old file. */
    if (rename(temp, g_settings_path) != 0) {
        remove(g_settings_path);
        if (rename(temp, g_settings_path) != 0) {
            remove(temp);
            blog("settings: could not swap in the new file");
        }
    }
}

static void settings_load(app *a)
{
    FILE *handle = fopen(g_settings_path, "rb");
    if (!handle) {
        /* Migrate the 5.x EXP-only file the first time the new one is needed. */
        handle = fopen(g_legacy_progress_path, "rb");
        if (!handle) {
            blog("settings: none yet");
            return;
        }
        int legacy = 0;
        if (fscanf(handle, "%d", &legacy) == 1 && legacy > 0) {
            g_exp = legacy;
        }
        fclose(handle);
        blog("settings: migrated exp=%d from the old progress file", g_exp);
        settings_save(a);
        return;
    }

    char line[128];
    while (fgets(line, sizeof(line), handle)) {
        int value = 0;
        unsigned mask = 0;
        unsigned long long level_mask = 0;
        if (sscanf(line, "exp=%d", &value) == 1) {
            g_exp = value;
        } else if (sscanf(line, "note_scroll=%d", &value) == 1) {
            a->scroll_side = value != 0;
        } else if (sscanf(line, "botplay=%d", &value) == 1) {
            a->botplay = value != 0;
        } else if (sscanf(line, "skip_ending=%d", &value) == 1) {
            a->skip_ending = value != 0;
        } else if (sscanf(line, "skip_cutscenes=%d", &value) == 1) {
            a->skip_cutscenes = value != 0;
        } else if (sscanf(line, "streamer_mode=%d", &value) == 1) {
            a->streamer_mode = value != 0;
        } else if (sscanf(line, "audio_offset=%d", &value) == 1) {
            a->audio_offset = value;
        } else if (sscanf(line, "note_speed=%d", &value) == 1) {
            a->note_speed = value;
        } else if (sscanf(line, "no_hud=%d", &value) == 1) {
            a->no_hud = value != 0;
        } else if (sscanf(line, "no_beatbar=%d", &value) == 1) {
            a->no_beatbar = value != 0;
        } else if (sscanf(line, "log_level=%d", &value) == 1) {
            a->log_level = value;
        } else if (sscanf(line, "toys=%d", &value) == 1) {
            a->toys = value;
        } else if (sscanf(line, "honks=%d", &value) == 1) {
            a->honks = value;
        } else if (sscanf(line, "owned=%d", &value) == 1) {
            a->owned = value;
        } else if (sscanf(line, "gallery_views=%d", &value) == 1) {
            a->gallery_views = value;
        } else if (sscanf(line, "achievements=%u", &mask) == 1) {
            a->achievements = mask;
        } else if (sscanf(line, "perfect_levels=%llu", &level_mask) == 1) {
            a->perfect_levels = level_mask;
        } else if (sscanf(line, "master_volume=%d", &value) == 1) {
            a->master_volume = value;
        } else if (sscanf(line, "music_volume=%d", &value) == 1) {
            a->music_volume = value;
        } else if (sscanf(line, "sfx_volume=%d", &value) == 1) {
            a->sfx_volume = value;
        } else if (sscanf(line, "voice_volume=%d", &value) == 1) {
            a->voice_volume = value;
        } else if (sscanf(line, "bind_lane0=%d", &value) == 1) {
            a->bind_lane[0] = value;
        } else if (sscanf(line, "bind_lane1=%d", &value) == 1) {
            a->bind_lane[1] = value;
        } else if (sscanf(line, "bind_lane2=%d", &value) == 1) {
            a->bind_lane[2] = value;
        } else if (sscanf(line, "bind_lane3=%d", &value) == 1) {
            a->bind_lane[3] = value;
        } else if (sscanf(line, "bind_pause=%d", &value) == 1) {
            a->bind_pause = value;
        } else if (sscanf(line, "unlocked_levels=%d", &value) == 1) {
            a->unlocked_levels = value;
        }
    }
    fclose(handle);
    if (g_exp < 0) {
        g_exp = 0;
    }
    if (a->master_volume < 0 || a->master_volume > 100) {
        a->master_volume = 100;
    }
    if (a->music_volume < 0 || a->music_volume > 100) {
        a->music_volume = 100;
    }
    if (a->sfx_volume < 0 || a->sfx_volume > 100) {
        a->sfx_volume = 100;
    }
    if (a->voice_volume < 0 || a->voice_volume > 100) {
        a->voice_volume = 100;
    }
    for (int i = 0; i < 4; i++) {
        if (a->bind_lane[i] < 0 || a->bind_lane[i] >= SDL_CONTROLLER_BUTTON_MAX) {
            static const int fallback[4] = { SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_A,
                                             SDL_CONTROLLER_BUTTON_Y, SDL_CONTROLLER_BUTTON_X };
            a->bind_lane[i] = fallback[i];
        }
    }
    if (a->bind_pause < 0 || a->bind_pause >= SDL_CONTROLLER_BUTTON_MAX) {
        a->bind_pause = SDL_CONTROLLER_BUTTON_START;
    }
    if (a->unlocked_levels < 1) {
        a->unlocked_levels = 1;
    }
    if (a->audio_offset < -300) {
        a->audio_offset = -300;
    }
    if (a->audio_offset > 300) {
        a->audio_offset = 300;
    }
    if (a->note_speed < 50) {
        a->note_speed = 50;
    }
    if (a->note_speed > 200) {
        a->note_speed = 200;
    }
    if (a->log_level < 0 || a->log_level > 2) {
        a->log_level = 1;
    }
    g_log_level = a->log_level;
    audio_set_volume(AUDIO_VOL_MASTER, a->master_volume);
    audio_set_volume(AUDIO_VOL_MUSIC, a->music_volume);
    audio_set_volume(AUDIO_VOL_SFX, a->sfx_volume);
    audio_set_volume(AUDIO_VOL_VOICE, a->voice_volume);
    blog("settings: exp=%d scroll=%d botplay=%d skip=%d cutscenes=%d streamer=%d ach=%u", g_exp,
         a->scroll_side, a->botplay, a->skip_ending, a->skip_cutscenes, a->streamer_mode,
         a->achievements);
}

typedef struct {
    const char *name;
    const char *desc;
} achievement_def;

static const achievement_def ACHIEVEMENTS[] = {
    { "Taste Of Victory", "Beat a level for the first time" },
    { "Combo King", "Win with a max combo" },
    { "Seriously?", "That was fast..." },
    { "Eyes Up Here", "I think you've stared long enough..." },
    { "Double Wide Surprise", "Perfect on Virgin Newbie" },
    { "Indulgence", "Perfect on Secret Weapon" },
    { "SixtyNine", "Nice" },
    { "Angry Bird", "Perfect on She Doesn't Like You" },
    { "Upstanding Employee", "Perfect on The Boss" },
    { "Not Bad For A Puppy", "Perfect on I Can Do It Better" },
    { "Chad", "Perfect 5 levels" },
    { "GigaChad", "Perfect 10 levels" },
    { "Honk If You're Horny", "Honk Jasmine's nose 20 times" },
    { "Serial Honker", "Honk Jasmine's nose 50 times" },
    { "Honk-a-holic", "Honk Jasmine's nose 100 times" },
};
#define ACHIEVEMENT_COUNT ((int)(sizeof(ACHIEVEMENTS) / sizeof(ACHIEVEMENTS[0])))

static int achievement_unlocked(const app *a, int index)
{
    return (a->achievements & (1u << index)) != 0;
}

static void achievement_unlock(app *a, int index)
{
    if (index < 0 || index >= ACHIEVEMENT_COUNT || achievement_unlocked(a, index)) {
        return;
    }
    a->achievements |= 1u << index;
    a->ach_toast_queue |= 1u << index;
    settings_save(a);
    blog("achievement: %s", ACHIEVEMENTS[index].name);
}

static const bb_level *current_level(const app *a);

static int achievement_level_has(app *a, const char *needle)
{
    const bb_level *level = current_level(a);
    if (!level || !level->title || (level->dir && strncmp(level->dir, "mods/", 5) == 0)) {
        return 0;
    }
    return strstr(level->title, needle) != NULL;
}

/* All Perfect/Great judgements, no misses, goods or bads. */
static int achievement_perfect_run(const app *a)
{
    return a->state.counts[BB_JUDGE_MISS] == 0 && a->state.counts[BB_JUDGE_GOOD] == 0 &&
           a->state.counts[BB_JUDGE_BAD] == 0 && a->state.counts[BB_JUDGE_PERFECT] > 0;
}

static void achievement_check_run(app *a)
{
    if (a->state.failed) {
        if (a->chart_index == 0 && a->song_time <= 5.0 && achievement_level_has(a, "She Does")) {
            achievement_unlock(a, 2);
        }
        return;
    }

    achievement_unlock(a, 0);

    bb_chart *chart = &a->chartset.charts[a->chart_index];
    if (chart->note_count > 0 && a->state.counts[BB_JUDGE_MISS] == 0 &&
        a->state.max_combo >= chart->note_count) {
        achievement_unlock(a, 1);
    }
    if (!achievement_perfect_run(a)) {
        return;
    }

    if (achievement_level_has(a, "Virgin Newbie")) {
        achievement_unlock(a, 4);
    }
    if (achievement_level_has(a, "Secret Weapon")) {
        achievement_unlock(a, 5);
    }
    if (achievement_level_has(a, "She Does")) {
        achievement_unlock(a, 7);
    }
    if (achievement_level_has(a, "The Boss")) {
        achievement_unlock(a, 8);
    }
    if (achievement_level_has(a, "I Can Do It Better")) {
        achievement_unlock(a, 9);
    }

    const bb_level *level = current_level(a);
    if (level && level->dir && strncmp(level->dir, "mods/", 5) != 0 &&
        a->level_index >= 0 && a->level_index < 64) {
        a->perfect_levels |= 1ULL << a->level_index;
    }
    int perfect_count = 0;
    for (int i = 0; i < 64; i++) {
        if (a->perfect_levels & (1ULL << i)) {
            perfect_count++;
        }
    }
    if (perfect_count >= 5) {
        achievement_unlock(a, 10);
    }
    if (perfect_count >= 10) {
        achievement_unlock(a, 11);
    }
    settings_save(a);
}

static void progress_award(app *a, int amount)
{
    g_exp += amount;
    if (g_exp < 0) {
        g_exp = 0;
    }
    blog("exp %+d -> %d", amount, g_exp);
    settings_save(a);
}

static int rank_index(void)
{
    int index = 0;
    for (int i = 1; i < RANK_COUNT; i++) {
        if (g_exp >= RANK_EXP[i]) {
            index = i;
        }
    }
    return index;
}

static void log_open(void)
{
    FILE *handle = fopen(g_log_path, "w");
    if (!handle) {
        g_log_path = "sdmc:/beatbanger-nx.log";
        handle = fopen(g_log_path, "w");
    }
    if (!handle) {
        return;
    }
    fclose(handle);
    g_log_ready = 1;
    blog("beatbanger-nx %s", BB_VERSION);
}

/* ------------------------------------------------------------------ util */

static const SDL_Color COL_BG = { 10, 10, 16, 255 };
static const SDL_Color COL_TEXT = { 245, 245, 250, 255 };
static const SDL_Color COL_DIM = { 150, 150, 170, 255 };
static const SDL_Color COL_BAD = { 230, 90, 90, 255 };
static const SDL_Color COL_ORANGE = { 255, 165, 60, 255 };

static void compute_volumes(app *a);
static int volume_sort_index(const char *pack);

static double now_seconds(void)
{
    return (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency();
}

static void fill(SDL_Renderer *renderer, int x, int y, int w, int h, SDL_Color color)
{
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    SDL_Rect rect = { x, y, w, h };
    SDL_RenderFillRect(renderer, &rect);
}

static void draw_text(SDL_Renderer *renderer, int x, int y, int scale, const char *text, SDL_Color color)
{
    bb_text_draw(renderer, x, y, scale, text, color);
}

static int text_width(const char *text, int scale)
{
    return bb_text_width(text, scale);
}

static void draw_text_centered(SDL_Renderer *renderer, int center_x, int y, int scale, const char *text, SDL_Color color)
{
    draw_text(renderer, center_x - text_width(text, scale) / 2, y, scale, text, color);
}

/* The level's own art while its chart, sheets and song are decoding. */
static void splash(app *a, const char *title, const char *subtitle);
static void begin_splash(app *a);
static void load_base_sfx(app *a);
static void finish_run(app *a);
static int start_cutscene(app *a, int post);
static void finish_cutscene(app *a);
static void draw_mods(app *a);
static void fill_rounded(SDL_Renderer *r, int x, int y, int w, int h, int radius, SDL_Color color);

/* Loading bar, bottom-left. While a level loads it follows the real jobs
 * (song, first sheet, voice bank); the menu boot keeps a timed fill. */
static void draw_loading_bar(app *a, int x, int y, int w, int h)
{
    double progress = a->splash_loading ? (double)a->load_progress
                                        : (now_seconds() - a->splash_started) / 1.2;
    if (progress < 0.0) {
        progress = 0.0;
    }
    if (progress > 1.0) {
        progress = 1.0;
    }
    fill(a->renderer, x - 1, y - 1, w + 2, h + 2, (SDL_Color){ 98, 98, 112, 255 });
    fill(a->renderer, x, y, w, h, (SDL_Color){ 28, 28, 36, 255 });
    int filled = (int)((double)w * progress);
    if (filled > 0) {
        fill(a->renderer, x, y, filled, h, COL_TEXT);
    }
}

static void splash_song(app *a, const bb_level *level)
{
    char path[PATH_MAX_LEN];
    snprintf(path, sizeof(path), "%s/%s/splash.png", level->root, level->dir);
    SDL_Texture *art = IMG_LoadTexture(a->renderer, path);
    if (!art) {
        splash(a, "LOADING MUSIC", level->title);
        return;
    }
    SDL_RenderCopy(a->renderer, art, NULL, NULL);
    SDL_SetRenderDrawBlendMode(a->renderer, SDL_BLENDMODE_BLEND);
    fill(a->renderer, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 0, 0, 0, 90 });
    SDL_SetRenderDrawBlendMode(a->renderer, SDL_BLENDMODE_NONE);
    draw_text(a->renderer, 40, SCREEN_H - 94, 2, level->title, COL_TEXT);
    draw_loading_bar(a, 40, SCREEN_H - 52, 280, 8);
    SDL_RenderPresent(a->renderer);
    SDL_DestroyTexture(art);
}

static void splash(app *a, const char *title, const char *subtitle)
{
    fill(a->renderer, 0, 0, SCREEN_W, SCREEN_H, COL_BG);
    draw_text_centered(a->renderer, SCREEN_W / 2, 300, 3, title, COL_TEXT);
    if (subtitle) {
        draw_text_centered(a->renderer, SCREEN_W / 2, 350, 1, subtitle, COL_DIM);
    }
    SDL_RenderPresent(a->renderer);
}

/* Menu boot splash: the install's album placeholder, not a text card. */
static void splash_album_thumb(app *a)
{
    char path[PATH_MAX_LEN];
    snprintf(path, sizeof(path), "%s/_template/template_album_thumb.png",
             a->install.root ? a->install.root : "");
    SDL_Texture *art = IMG_LoadTexture(a->renderer, path);
    if (!art) {
        blog("splash: no album thumb at %s", path);
        splash(a, "LOADING MUSIC", "MENU LOOP");
        return;
    }

    int w = 0, h = 0;
    SDL_QueryTexture(art, NULL, NULL, &w, &h);
    SDL_Rect dst = { 0, 0, SCREEN_W, SCREEN_H };
    if (w > 0 && h > 0) {
        double scale = (double)SCREEN_W / (double)w;
        if ((double)SCREEN_H / (double)h < scale) {
            scale = (double)SCREEN_H / (double)h;
        }
        dst.w = (int)(w * scale);
        dst.h = (int)(h * scale);
        dst.x = (SCREEN_W - dst.w) / 2;
        dst.y = (SCREEN_H - dst.h) / 2;
    }

    fill(a->renderer, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 0, 0, 0, 255 });
    SDL_RenderCopy(a->renderer, art, NULL, &dst);
    a->splash_started = now_seconds();
    draw_loading_bar(a, 40, SCREEN_H - 52, 280, 8);
    SDL_RenderPresent(a->renderer);
    SDL_DestroyTexture(art);
}

/* ------------------------------------------------------------------ state */

static void set_error(app *a, const char *message)
{
    blog("error: %s", message);
    snprintf(a->error, sizeof(a->error), "%s", message);
    a->view = VIEW_ERROR;
}

static const bb_level *current_level(const app *a)
{
    if (a->level_index < 0 || a->level_index >= a->install.level_count) {
        return NULL;
    }
    return &a->install.levels[a->level_index];
}

static int level_is_mod(const bb_level *level)
{
    return level && level->dir && strncmp(level->dir, "mods/", 5) == 0;
}

static int mod_level_count(const app *a)
{
    int count = 0;
    for (int i = 0; i < a->install.level_count; i++) {
        if (level_is_mod(&a->install.levels[i])) {
            count++;
        }
    }
    return count;
}

static int mod_level_at(const app *a, int ordinal)
{
    int seen = 0;
    for (int i = 0; i < a->install.level_count; i++) {
        if (!level_is_mod(&a->install.levels[i])) {
            continue;
        }
        if (seen == ordinal) {
            return i;
        }
        seen++;
    }
    return -1;
}

static void default_palette(bb_chartset *set)
{
    static const float fallback[4][4] = {
        { 26, 141, 199, 255 },
        { 237, 121, 12, 255 },
        { 199, 43, 22, 255 },
        { 170, 43, 100, 255 },
    };
    if (set->color_count >= 4) {
        return;
    }
    for (int lane = 0; lane < 4; lane++) {
        for (int i = 0; i < 4; i++) {
            set->colors[lane][i] = fallback[lane][i];
        }
    }
    set->color_count = 4;
}

/* ------------------------------------------------------------------- boot */


/* Mount the SD card, then prove it with a real directory read. Some
 * environments (emulators, loaders) refuse the usual mount call or already
 * have the device bound, so the manual path is tried as a fallback. */
static Result mount_sd(void)
{
    Result rc = fsdevMountSdmc();
    blog("fsdevMountSdmc rc=0x%08x", rc);

    DIR *probe = opendir("sdmc:/");
    blog("opendir(sdmc:/) -> %s", probe ? "ok" : "fail");
    if (probe) {
        closedir(probe);
        return 0;
    }

    Result init = fsInitialize();
    blog("fsInitialize rc=0x%08x", init);

    FsFileSystem fs;
    rc = fsOpenSdCardFileSystem(&fs);
    blog("fsOpenSdCardFileSystem rc=0x%08x", rc);
    if (R_SUCCEEDED(rc)) {
        int index = fsdevMountDevice("sdmc", fs);
        blog("fsdevMountDevice -> %d", index);
        probe = opendir("sdmc:/");
        blog("opendir after manual mount -> %s", probe ? "ok" : "fail");
        if (probe) {
            closedir(probe);
            return 0;
        }
    }
    return rc;
}

/* Returns 0 when there is nothing to verify or verification passed, -1 when a
 * manifest exists but the files do not match (error already shown). */
static int try_manifest(app *a)
{
    char candidates[3][PATH_MAX_LEN];
    snprintf(candidates[0], sizeof(candidates[0]), "sdmc:/switch/beatbanger/manifest.json");
    snprintf(candidates[1], sizeof(candidates[1]), "%s/manifest.json", a->install.root);
    snprintf(candidates[2], sizeof(candidates[2]), "%s/../manifest.json", a->install.root);

    for (int i = 0; i < 3; i++) {
        bb_manifest manifest;
        int loaded = bb_manifest_load(&a->arena, candidates[i], &manifest);
        blog("manifest %s -> %d", candidates[i], loaded);
        if (loaded != 0) {
            continue;
        }
        char prefix[PATH_MAX_LEN];
        snprintf(prefix, sizeof(prefix), "%s", candidates[i]);
        char *slash = strrchr(prefix, '/');
        if (!slash) {
            continue;
        }
        *slash = '\0';

        splash(a, "VERIFYING GAME FILES", "SHA-256 MANIFEST - THIS CAN TAKE A MOMENT");
        int checked = 0;
        int failures = bb_manifest_verify(&manifest, prefix, &checked);
        if (failures > 0) {
            snprintf(a->error, sizeof(a->error),
                     "GAME FILE CHECK FAILED\n%d OF %d FILES MISSING OR MODIFIED\n"
                     "RE-STAGE OR DELETE THE MANIFEST TO RUN UNVERIFIED",
                     failures, checked + failures);
            a->view = VIEW_ERROR;
            return -1;
        }
        a->install.source = BB_SOURCE_VERIFIED;
        a->install.verified_files = checked;
        a->install.source_path = bb_strdup(&a->arena, candidates[i]);
        if (manifest.engine && manifest.engine[0]) {
            a->install.engine = manifest.engine;
        }
        blog("manifest ok: %s (%d files)", candidates[i], checked);
        return 0;
    }
    return 0;
}

static int scan_install(app *a, int allow_manifest)
{
    bb_arena_reset(&a->arena);

    splash(a, "SCANNING GAME FILES", "sdmc:/switch/beatbanger");

    /* One folder only: no walking a full SD card. */
    static const char *roots[] = { "sdmc:/switch/beatbanger" };
    int scan = bb_scan_install(&a->arena, &a->install, roots, 1);
    blog("scan result=%d", scan);
    blog("probes:\n%s", a->install.tried);
    blog("root=%s engine=%s levels=%d", a->install.root ? a->install.root : "(none)",
         a->install.engine ? a->install.engine : "", a->install.level_count);
    for (int i = 0; i < a->install.level_count; i++) {
        const bb_level *lv = &a->install.levels[i];
        blog("  [%d] %s | %s | charts=%d notes=%d song_ok=%d dir=%s", i, lv->id, lv->title, lv->chart_count,
             lv->note_count, lv->song_ok, lv->dir);
    }
    if (scan != BB_SCAN_OK) {
        snprintf(a->error, sizeof(a->error),
                 "NO BEAT BANGER DATA FOUND\n\n"
                 "PUT YOUR OWN 'Beat Banger' FOLDER\nOR JUST ITS data FOLDER IN:\n"
                 "  sdmc:/switch/beatbanger/\n\n"
                 "ACCEPTED SHAPES:\n"
                 "  beatbanger/data/<pack>/<level>/config/notes.cfg\n"
                 "  beatbanger/Beat Banger/data/...\n\n"
                 "CHECKED:\n%s",
                 a->install.tried);
        a->view = VIEW_ERROR;
        return -1;
    }

    if (allow_manifest && try_manifest(a) < 0) {
        return -1;
    }

    if (a->install.source != BB_SOURCE_VERIFIED) {
        int playable = 0;
        for (int i = 0; i < a->install.level_count; i++) {
            if (a->install.levels[i].song_ok) {
                playable++;
            }
        }
        if (playable == 0) {
            snprintf(a->error, sizeof(a->error),
                     "GAME DATA INCOMPLETE\nFOUND %d LEVELS BUT NO READABLE SONG\n"
                     "COPY THE WHOLE data FOLDER FROM YOUR INSTALL\n\n"
                     "ROOT: %s",
                     a->install.level_count, a->install.root);
            a->view = VIEW_ERROR;
            return -1;
        }
    }

    if (a->level_index >= a->install.level_count) {
        a->level_index = 0;
        a->menu_offset = 0;
    }
    compute_volumes(a);
    /* Unlock order is the displayed order: volume tabs in retail order, then
     * each volume's levels. Raw level indices depend on pack scan order. */
    for (int i = 0; i < a->install.level_count && i < 64; i++) {
        a->unlock_rank[i] = i;
    }
    int rank = 0;
    for (int v = 0; v < a->volume_count; v++) {
        for (int i = a->volume_start[v]; i < a->volume_start[v] + a->volume_levels[v]; i++) {
            if (i >= 0 && i < a->install.level_count && i < 64) {
                a->unlock_rank[i] = rank++;
            }
        }
    }
    for (int i = 0; i < a->install.level_count && i < 64; i++) {
        if (level_is_mod(&a->install.levels[i])) {
            /* Mods live in their own menu and never consume retail unlocks. */
            a->unlock_rank[i] = -1;
        }
    }
    if (a->unlocked_levels < 1) {
        a->unlocked_levels = 1;
    }
    if (a->unlocked_levels > a->install.level_count) {
        a->unlocked_levels = a->install.level_count;
    }
    load_base_sfx(a);
    a->view = VIEW_MENU;
    return 0;
}

/* Group levels into volume tabs by their pack directory (bb_vol_1, bb_vol_2,
 * bb_extras, ...). Levels are already sorted pack-by-pack from the scan, so a
 * single pass finds each contiguous run. */
static void compute_volumes(app *a)
{
    a->volume_count = 0;
    a->volume_index = 0;
    if (a->install.level_count <= 0) {
        return;
    }

    /* Group levels by the pack directory in their path (bb_vol_1, bb_vol_2,
     * bb_extras), skipping the base pack, then sort the groups into the retail
     * order: Volume 1, Volume 2, Extras. Grouping by name instead of by run
     * keeps the tabs right whatever order the scan returns packs in. */
    typedef struct {
        char pack[48];
        int start;
        int count;
    } Vol;
    Vol vols[8];
    int nvol = 0;

    for (int i = 0; i < a->install.level_count; i++) {
        const char *dir = a->install.levels[i].dir;
        if (strncmp(dir, "mods/", 5) == 0) {
            continue;
        }
        const char *slash = strchr(dir, '/');
        if (!slash || slash == dir) {
            continue;
        }
        size_t len = (size_t)(slash - dir);
        if (len >= sizeof(vols[0].pack)) {
            continue;
        }
        char pack[48];
        memcpy(pack, dir, len);
        pack[len] = '\0';
        if (strcmp(pack, "base") == 0) {
            continue;
        }

        int found = -1;
        for (int v = 0; v < nvol; v++) {
            if (strcmp(vols[v].pack, pack) == 0) {
                found = v;
                break;
            }
        }
        if (found < 0) {
            if (nvol >= 8) {
                continue;
            }
            snprintf(vols[nvol].pack, sizeof(vols[nvol].pack), "%s", pack);
            vols[nvol].start = i;
            vols[nvol].count = 0;
            found = nvol++;
        }
        vols[found].count++;
    }

    /* Retail order: vol1, vol2, extras. */
    for (int i = 0; i < nvol - 1; i++) {
        for (int j = i + 1; j < nvol; j++) {
            if (volume_sort_index(vols[j].pack) < volume_sort_index(vols[i].pack)) {
                Vol tmp = vols[i];
                vols[i] = vols[j];
                vols[j] = tmp;
            }
        }
    }

    for (int v = 0; v < nvol; v++) {
        snprintf(a->volume_names[v], sizeof(a->volume_names[0]), "%s", vols[v].pack);
        a->volume_start[v] = vols[v].start;
        a->volume_levels[v] = vols[v].count;
        a->volume_count++;
    }
}

/* Volume names for the top-left header. */
static const char *volume_header(const char *pack)
{
    if (strcmp(pack, "bb_vol_1") == 0) {
        return "VOLUME 1";
    }
    if (strcmp(pack, "bb_vol_2") == 0) {
        return "VOLUME 2";
    }
    if (strcmp(pack, "bb_extras") == 0) {
        return "EXTRAS";
    }
    if (strcmp(pack, "mods") == 0) {
        return "MODS";
    }
    return pack;
}

static const char *volume_tab(const char *pack)
{
    if (strcmp(pack, "bb_vol_1") == 0) {
        return "VOL.1";
    }
    if (strcmp(pack, "bb_vol_2") == 0) {
        return "VOL.2";
    }
    if (strcmp(pack, "bb_extras") == 0) {
        return "EXTRAS";
    }
    if (strcmp(pack, "mods") == 0) {
        return "MODS";
    }
    return pack;
}

static const char *volume_subtitle(const char *pack)
{
    if (strcmp(pack, "bb_vol_1") == 0) {
        return "THE AUDITION";
    }
    if (strcmp(pack, "bb_vol_2") == 0) {
        return "THE PROMOTION";
    }
    if (strcmp(pack, "bb_extras") == 0) {
        return "SPECIAL FEATURES";
    }
    if (strcmp(pack, "mods") == 0) {
        return "COMMUNITY CHARTS";
    }
    return pack;
}

/* Sort volumes in the desired order: vol1, vol2, extra. */
static int volume_sort_index(const char *pack)
{
    if (strcmp(pack, "bb_vol_1") == 0) {
        return 0;
    }
    if (strcmp(pack, "bb_vol_2") == 0) {
        return 1;
    }
    if (strcmp(pack, "bb_extras") == 0) {
        return 2;
    }
    if (strcmp(pack, "mods") == 0) {
        return 3;
    }
    return 99;
}

/* Return a pretty name for a volume pack directory (used for internal names). */
static const char *volume_pretty_name(const char *pack) __attribute__((unused));
static const char *volume_pretty_name(const char *pack)
{
    return volume_header(pack);
}

/* -------------------------------------------------------------- menu music */

/* The install's non-level tracks live under data/_common/cutscene. The short
 * lofi loop decodes fastest at boot; the long theme and the old song are
 * fallbacks for installs that only carry one of them. */
static int find_menu_music(app *a)
{
    static const char *const names[] = { "mus_lofi_2.ogg", "mus_lofi.ogg", "mus_song_old_bb.ogg" };
    a->menu_music_path[0] = '\0';
    if (!a->install.root || !a->install.root[0]) {
        return -1;
    }
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        snprintf(a->menu_music_path, sizeof(a->menu_music_path), "%s/_common/cutscene/%s", a->install.root,
                 names[i]);
        FILE *probe = fopen(a->menu_music_path, "rb");
        if (!probe) {
            continue;
        }
        char magic[4] = { 0 };
        size_t got = fread(magic, 1, 4, probe);
        fclose(probe);
        if (got == 4 && memcmp(magic, "OggS", 4) == 0) {
            return 0;
        }
    }
    a->menu_music_path[0] = '\0';
    return -1;
}

/* Base-pack UI and game-state sounds: menu move/confirm, game over, level
 * start and the shutter used by every blink transition. */
static void path_join(char *out, size_t size, const char *dir, const char *name)
{
    size_t dir_len = strlen(dir);
    if (dir_len >= size) {
        dir_len = size - 1;
    }
    memcpy(out, dir, dir_len);
    size_t name_len = strlen(name);
    if (dir_len + name_len >= size) {
        name_len = size - dir_len - 1;
    }
    memcpy(out + dir_len, name, name_len);
    out[dir_len + name_len] = '\0';
}

static void voice_join(app *a)
{
    if (a->voice_thread) {
        SDL_WaitThread(a->voice_thread, NULL);
        a->voice_thread = NULL;
    }
}

/* Decodes the clip list on a worker while the chart and song load. The first
 * note of the lead-in skips a voice only if the worker is still busy. */
static int voice_worker(void *data)
{
    app *a = (app *)data;
    char base[PATH_MAX_LEN];
    path_join(base, sizeof(base), a->voice_dir, "/");
    for (int i = 0; i < a->voice_clip_count; i++) {
        char full[PATH_MAX_LEN];
        path_join(full, sizeof(full), base, a->voice_paths[i]);
        a->voice_slot_map[i] = audio_voice_load(full);
    }
    a->voice_ready = 1;
    blog("voice: %d clips ready", a->voice_clip_count);
    return 0;
}

/* Decode every clip referenced by keyframes voice_bank before the song starts.
 * Loading on the first trigger would stutter the note it belongs to. */
static void load_voice_banks(app *a, const char *level_dir)
{
    voice_join(a);
    audio_voice_unload_all();
    a->voice_clip_count = 0;
    a->voice_rng = 0x9e3779b9u;
    a->voice_ready = 0;
    for (int i = 0; i < BB_VOICE_CLIPS; i++) {
        a->voice_slot_map[i] = -1;
    }
    for (int b = 0; b < BB_KF_VOICE_BANKS; b++) {
        for (int p = 0; p < BB_KF_VOICE_PATHS; p++) {
            a->voice_bank_slots[b][p] = -1;
        }
    }

    const bb_keyframes *kf = &a->sprites.keyframes;
    if (!kf->voice_bank_count) {
        a->voice_ready = 1;
        return;
    }
    path_join(a->voice_dir, sizeof(a->voice_dir), level_dir, "/audio");

    for (int b = 0; b < kf->voice_bank_count; b++) {
        const bb_kf_voice_bank *bank = &kf->voice_bank[b];
        for (int p = 0; p < bank->path_count; p++) {
            const char *rel = bank->paths[p];
            int unique = -1;
            for (int i = 0; i < a->voice_clip_count; i++) {
                if (a->voice_paths[i] && strcmp(a->voice_paths[i], rel) == 0) {
                    unique = i;
                    break;
                }
            }
            if (unique < 0 && a->voice_clip_count < BB_VOICE_CLIPS) {
                unique = a->voice_clip_count;
                a->voice_paths[unique] = rel;
                a->voice_clip_count = unique + 1;
            }
            a->voice_bank_slots[b][p] = unique;
        }
    }

    if (a->voice_clip_count == 0) {
        a->voice_ready = 1;
        return;
    }
    a->voice_thread = SDL_CreateThreadWithStackSize(voice_worker, "bb-voice", 512 * 1024, a);
    if (!a->voice_thread) {
        /* Out of threads: decode here so the level still has its voices. */
        char base[PATH_MAX_LEN];
        path_join(base, sizeof(base), a->voice_dir, "/");
        for (int i = 0; i < a->voice_clip_count; i++) {
            char full[PATH_MAX_LEN];
            path_join(full, sizeof(full), base, a->voice_paths[i]);
            a->voice_slot_map[i] = audio_voice_load(full);
        }
        a->voice_ready = 1;
    }
    blog("voice: banks=%d clips=%d", kf->voice_bank_count, a->voice_clip_count);
}

/* A successfully hit trigger_voice note picks a random clip from the bank that
 * is active at that chart timestamp. */
static void trigger_note_voice(app *a, const bb_note *note)
{
    if (!note->trigger_voice || !a->voice_ready) {
        return;
    }
    int bank = bb_keyframes_voice_bank_index(&a->sprites.keyframes, note->t);
    if (bank < 0) {
        return;
    }
    int count = a->sprites.keyframes.voice_bank[bank].path_count;
    if (count <= 0) {
        return;
    }
    a->voice_rng = a->voice_rng * 1664525u + 1013904223u;
    int pick = (int)((a->voice_rng >> 16) % (unsigned)count);
    int unique = a->voice_bank_slots[bank][pick];
    if (unique >= 0) {
        audio_voice_play(a->voice_slot_map[unique]);
    }
}

/* First .ogg in the level audio folder whose name mentions climax. */
static int find_level_climax(const char *level_dir, char *out, size_t size)
{
    char dir[PATH_MAX_LEN];
    path_join(dir, sizeof(dir), level_dir, "/audio");
    DIR *handle = opendir(dir);
    if (!handle) {
        return 0;
    }
    int found = 0;
    struct dirent *entry;
    while (!found && (entry = readdir(handle)) != NULL) {
        const char *name = entry->d_name;
        const char *ext = strrchr(name, '.');
        if (!strstr(name, "climax") || !ext || strcmp(ext, ".ogg") != 0) {
            continue;
        }
        char full[PATH_MAX_LEN];
        path_join(full, sizeof(full), dir, "/");
        path_join(out, size, full, name);
        found = 1;
    }
    closedir(handle);
    return found;
}

static void load_base_sfx(app *a)
{
    if (!a->install.root || !a->install.root[0]) {
        return;
    }
    static const struct {
        int id;
        const char *name;
    } files[] = {
        { BB_SFX_MOVE, "sfx_squish.ogg" },
        { BB_SFX_CONFIRM, "sfx_slap.ogg" },
        { BB_SFX_GAME_OVER, "sfx_game_over.ogg" },
        { BB_SFX_LEVEL_START, "sfx_level_start.ogg" },
        { BB_SFX_SHUTTER, "sfx_shutter.ogg" },
    };
    char dir[PATH_MAX_LEN - 64];
    snprintf(dir, sizeof(dir), "%s/base/base_level/audio", a->install.root);
    int loaded = 0;
    for (unsigned i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        char path[PATH_MAX_LEN];
        snprintf(path, sizeof(path), "%s/%.32s", dir, files[i].name);
        if (audio_sfx_load(files[i].id, path) == 0) {
            loaded++;
        } else {
            blog("sfx: missing %s", path);
        }
    }
    blog("sfx: %d/%d from %s", loaded, (int)(sizeof(files) / sizeof(files[0])), dir);
}

static void load_menu_music(app *a)
{
    if (a->menu_music_ready) {
        return;
    }
    if (find_menu_music(a) != 0) {
        blog("menu music: none");
        return;
    }
    splash_album_thumb(a);
    if (audio_menu_load(a->menu_music_path) == 0) {
        a->menu_music_ready = 1;
        blog("menu music: %s len=%.1fs", a->menu_music_path, audio_menu_length());
    } else {
        blog("menu music failed: %s", audio_error());
    }
}

static void resume_menu_music(app *a)
{
    if (a->menu_music_ready) {
        audio_menu_play();
    }
}

/* ------------------------------------------------------------------- play */

static void start_level(app *a, int from_splash)
{
    const bb_level *level = current_level(a);
    if (!level) {
        return;
    }
    bb_arena_reset(&a->play_arena);

    char notes_path[PATH_MAX_LEN];
    if (level->chart_file && level->chart_file[0]) {
        snprintf(notes_path, sizeof(notes_path), "%s", level->chart_file);
    } else {
        snprintf(notes_path, sizeof(notes_path), "%s/%s/config/notes.cfg", level->root, level->dir);
    }

    int charts = bb_chartset_load(&a->play_arena, notes_path, level->bpm, &a->chartset);
    if (charts <= 0) {
        set_error(a, "CHART COULD NOT BE READ\nCHECK THAT THE data FOLDER IS COMPLETE");
        return;
    }
    if (a->chart_index >= a->chartset.chart_count) {
        a->chart_index = 0;
    }
    default_palette(&a->chartset);
    a->chartset_level = a->level_index;
    splash_song(a, level);

    bb_sprites_unload(&a->sprites);
    char level_dir[PATH_MAX_LEN];
    snprintf(level_dir, sizeof(level_dir), "%s/%s", level->root, level->dir);

    /* Each level ships its own shutter. Climax clips normally carry their own
     * Vorbis track; a dedicated climax .ogg wins when the level provides one. */
    char level_sfx[PATH_MAX_LEN];
    path_join(level_sfx, sizeof(level_sfx), level_dir, "/audio/sfx_shutter.ogg");
    if (audio_sfx_load(BB_SFX_SHUTTER, level_sfx) != 0) {
        path_join(level_sfx, sizeof(level_sfx), a->install.root, "/base/base_level/audio/sfx_shutter.ogg");
        blog("sfx: level shutter missing, base -> %d", audio_sfx_load(BB_SFX_SHUTTER, level_sfx));
    } else {
        blog("sfx: level shutter %s", level_sfx);
    }
    a->ending_sfx = 0;
    if (find_level_climax(level_dir, level_sfx, sizeof(level_sfx))) {
        a->ending_sfx = audio_sfx_load(BB_SFX_CLIMAX, level_sfx) == 0;
        blog("sfx: level climax %s -> %d", level_sfx, a->ending_sfx);
    }

    int loops = bb_sprites_load(&a->sprites, &a->play_arena, a->renderer, level_dir);
    blog("sprites: loops=%d camera=%d bg=%d dir=%s", loops, a->sprites.keyframes.camera_count,
         a->sprites.keyframes.background_count, level_dir);
    a->sprite_status[0] = '\0';
    load_voice_banks(a, level_dir);

    bb_chart *chart = &a->chartset.charts[a->chart_index];
    a->judged = (uint8_t *)bb_alloc(&a->play_arena, (size_t)chart->note_count + 1);
    if (!a->judged) {
        set_error(a, "OUT OF MEMORY WHILE LOADING THE CHART");
        return;
    }

    a->audio_loaded = 0;
    a->audio_pending = 0;
    a->audio_decoding = 0;
    a->paused = 0;
    a->result_counted = 0;
    if (level->song && level->song[0]) {
        /* The decode runs on a worker while the splash and the lead-in play,
         * so the song no longer blocks the start of the level. */
        if (audio_load_async(level->song) == 0) {
            a->audio_decoding = 1;
            blog("audio: %s decoding in background", level->song);
        } else {
            audio_stop();
            blog("audio failed: %s", audio_error());
        }
    } else {
        audio_stop();
    }
    audio_sfx_play(BB_SFX_LEVEL_START);

    a->frozen = 0;
    a->sprites.frozen = 0;
    a->ending = 0;
    a->ending_at = 0.0;
    a->ending_song = 0.0;
    a->ending_video = 0;
    a->ending_clip[0] = '\0';
    audio_set_muffled(0);
    bb_state_init(&a->state, chart->note_count);
    a->cursor = 0;
    a->last_judgement = BB_JUDGE_COUNT;
    a->last_judgement_at = -10.0;
    a->miss_word = "";
    a->fail_at = 0.0;
    a->seen_scene_transitions = a->sprites.transitions;
    a->scene_flash_at = 0.0;
    a->skip_started = -1.0;
    /* SKIP TO ENDING: start at the last 4 notes, straight to the climax. */
    if (a->skip_ending && chart->note_count > 0) {
        int skip_to = chart->note_count - 4;
        if (skip_to < 0) {
            skip_to = 0;
        }
        for (int i = 0; i < skip_to; i++) {
            a->judged[i] = 1;
        }
        a->cursor = skip_to;
        a->skip_start_time = (double)chart->notes[skip_to].t;
        a->skip_started = now_seconds();
        blog("skip: starting at note %d of %d (t=%.2f)", skip_to, chart->note_count,
             a->skip_start_time);
    }
    a->song_started = now_seconds();
    /* SKIP starts mid-song, so only a normal start gets the padding. */
    a->lead_in = a->skip_started >= 0.0 ? 0.0 : LEAD_IN_SEC;
    a->lead_in_at = a->song_started + a->lead_in;
    /* Positive calibration means the TV plays the sound late. Subtracting it
     * makes the chart wait for the sound the player actually hears. */
    double audio_off = (double)a->audio_offset / 1000.0;
    if (a->skip_started >= 0.0) {
        a->song_time = a->skip_start_time - level->song_offset - audio_off;
    } else {
        a->song_time = -level->song_offset - a->lead_in - audio_off;
    }

    /* The chart's last note hands over to a short climax clip. There is no
     * Theora decoder in this build, but the container still reports its
     * length, so the last sprite loop can keep moving for the same time
     * instead of holding the last frame while the results wait. */
    double chart_end = bb_chart_duration(chart);
    double tail = 0.0;
    int video = bb_keyframes_video_index(&a->sprites.keyframes, chart_end + 0.01);
    if (video < 0 && a->sprites.keyframes.video_count > 0) {
        int last = a->sprites.keyframes.video_count - 1;
        if (a->sprites.keyframes.video[last].timestamp <= chart_end + 2.0) {
            video = last;
        }
    }
    if (video >= 0) {
        char clip_path[PATH_MAX_LEN];
        const char *clip = a->sprites.keyframes.video[video].file;
        size_t dir_len = strlen(level_dir);
        size_t clip_len = strlen(clip);
        if (dir_len + 7 + clip_len >= sizeof(clip_path)) {
            clip_len = sizeof(clip_path) - dir_len - 8;
        }
        if (dir_len + 7 < sizeof(clip_path)) {
            memcpy(clip_path, level_dir, dir_len);
            memcpy(clip_path + dir_len, "/video/", 7);
            memcpy(clip_path + dir_len + 7, clip, clip_len);
            clip_path[dir_len + 7 + clip_len] = '\0';
            tail = media_ogg_duration(clip_path);
            snprintf(a->ending_clip, sizeof(a->ending_clip), "%s", clip_path);
            blog("ending clip: %s %.2fs", clip, tail);
        }
    }
    if (tail < ENDING_MIN) {
        if (a->audio_loaded && audio_length() > 0.0) {
            double song_end = audio_length() - level->song_offset;
            tail = song_end > chart_end ? song_end - chart_end + 0.2 : ENDING_MIN;
        } else {
            tail = ENDING_MIN;
        }
    }
    a->end_time = chart_end + tail;
    blog("start level=%s chart=%s notes=%d chart_end=%.1f dur=%.1f", level->id, chart->name, chart->note_count,
         chart_end, a->end_time);
    a->pending_skip = from_splash && a->skip_started >= 0.0;
    a->splash_loading = from_splash ? 1 : 0;
    a->load_ready = 0;
    a->load_progress = from_splash ? 0.0f : 1.0f;
    /* Read and open the climax clip now, while the chart plays, so the
     * handover at the last note does not pay for it. */
    if (a->ending_clip[0] && !a->streamer_mode) {
        if (video_open_async(a->ending_clip, a->renderer) == 0) {
            blog("ending: pre-opening %s in background", a->ending_clip);
        }
    }
    a->view = from_splash ? VIEW_SPLASH : VIEW_PLAY;
}

static void score_note(app *a, int index, double delta)
{
    bb_chart *chart = &a->chartset.charts[a->chart_index];
    if (!chart->notes || index < 0 || index >= chart->note_count || a->judged[index]) {
        return;
    }
    int judgement = bb_state_judge(&a->state, delta);
    if (judgement < 0) {
        return;
    }
    a->judged[index] = 1;
    a->last_judgement = judgement;
    a->last_judgement_at = now_seconds();
    a->hit_lane = chart->notes[index].lane & 3;
    a->hit_at = a->last_judgement_at;
    /* The sheet runs one full cycle per note, stretched across the gap to
     * the next one, so nothing plays while notes are being missed. */
    double hit_time = (double)chart->notes[index].t;
    double next_time = hit_time + 0.4;
    if (index + 1 < chart->note_count) {
        next_time = (double)chart->notes[index + 1].t;
    }
    double span = next_time - hit_time;
    if (span < 0.05) {
        span = 0.05;
    }
    if (span > 2.0) {
        span = 2.0;
    }
    bb_sprites_note_hit(&a->sprites, hit_time, span);
    if (a->frozen) {
        a->frozen = 0;
        a->sprites.frozen = 0;
        audio_set_muffled(0);
    }
    trigger_note_voice(a, &chart->notes[index]);
    audio_hit();
}

static void try_hit(app *a, int lane)
{
    bb_chart *chart = &a->chartset.charts[a->chart_index];
    if (!chart->notes || chart->note_count == 0) {
        return;
    }
    int best = -1;
    double best_distance = INPUT_WINDOW + 1.0;
    for (int i = a->cursor; i < chart->note_count; i++) {
        const bb_note *note = &chart->notes[i];
        if ((double)note->t > a->song_time + INPUT_WINDOW) {
            break;
        }
        if (a->judged[i] || note->lane != (uint8_t)lane) {
            continue;
        }
        double distance = fabs(a->song_time - (double)note->t);
        if (distance < best_distance) {
            best_distance = distance;
            best = i;
        }
    }
    if (best >= 0) {
        score_note(a, best, a->song_time - (double)chart->notes[best].t);
    }
}

/* BOTPLAY and the file-gated self test share this: score the chart's next
 * notes directly instead of searching for the nearest one, so a skipped
 * frame cannot make the two closest notes steal each other's hit. */
static void auto_play(app *a)
{
    bb_chart *chart = &a->chartset.charts[a->chart_index];
    while (a->cursor < chart->note_count &&
           (double)chart->notes[a->cursor].t <= a->song_time + 0.02) {
        if (!a->judged[a->cursor]) {
            /* Always perfect: BOTPLAY must not lose notes to a frame hitch. */
            score_note(a, a->cursor, 0.0);
        }
        a->cursor++;
    }
}

/* End of a run: award (S)EXP once, then show the results. */
static void finish_run(app *a)
{
    if (!a->result_counted) {
        a->result_counted = 1;
        progress_award(a, a->state.failed ? -10 : 50 + 50 * a->chart_index);
        if (!a->state.failed) {
            int reach = a->unlock_rank[a->level_index] + 2; /* open the next retail level */
            if (reach > a->install.level_count) {
                reach = a->install.level_count;
            }
            if (reach > a->unlocked_levels) {
                a->unlocked_levels = reach;
                settings_save(a);
                blog("unlock: cleared %s, %d level(s) open", current_level(a) ? current_level(a)->id : "?",
                     a->unlocked_levels);
            }
        }
    }
    achievement_check_run(a);
    audio_stop();
    voice_join(a);
    audio_voice_unload_all();
    if (a->state.failed) {
        audio_sfx_play(BB_SFX_GAME_OVER);
    }
    a->results_index = 0;
    a->view = VIEW_RESULTS;
}

/* Starts the level's pre or post photo cutscene. Returns 0 when the install
 * has no script for it, so the caller can fall back to its old flow. */
static int start_cutscene(app *a, int post)
{
    const bb_level *level = current_level(a);
    if (!level || a->skip_cutscenes) {
        return 0;
    }
    char dir[PATH_MAX_LEN];
    snprintf(dir, sizeof(dir), "%s/%s", level->root, level->dir);
    if (bb_cutscene_load(&a->cutscene, dir, post) != 0) {
        return 0;
    }
    audio_stop();
    a->cutscene_post = post != 0;
    bb_cutscene_show(&a->cutscene, a->renderer, 0);
    a->view = VIEW_CUTSCENE;
    return 1;
}

static void finish_cutscene(app *a)
{
    int post = a->cutscene_post;
    bb_cutscene_free(&a->cutscene);
    if (post) {
        /* The victory screen already awarded the run; the story beat hands
         * back to level select. */
        resume_menu_music(a);
        a->view = VIEW_MENU;
    } else {
        begin_splash(a);
    }
}

static void update_play(app *a)
{
    if (a->state.failed) {
        /* Keep the last WHAT! on screen for a beat before LEVEL FAILED, so
         * losing the fourth life does not swallow the word. */
        double now = now_seconds();
        if (a->fail_at <= 0.0) {
            a->fail_at = now;
        }
        if (now - a->fail_at < 0.55) {
            return;
        }
        finish_run(a);
        return;
    }
    if (a->song_time >= a->end_time) {
        finish_run(a);
        return;
    }
    bb_chart *chart = &a->chartset.charts[a->chart_index];
    while (a->cursor < chart->note_count) {
        if (a->judged[a->cursor]) {
            a->cursor++;
            continue;
        }
        if ((double)chart->notes[a->cursor].t + INPUT_WINDOW >= a->song_time) {
            break;
        }
        a->judged[a->cursor] = 1;
        bb_state_miss(&a->state);
        a->last_judgement = BB_JUDGE_MISS;
        a->last_judgement_at = now_seconds();
        a->miss_lane = chart->notes[a->cursor].lane & 3;
        a->miss_at = a->last_judgement_at;
        static const char *const miss_words[4] = { "WHAT!", "BOO!", "HUH!", "WHAT!" };
        int lost = a->state.counts[BB_JUDGE_MISS];
        a->miss_word = miss_words[(lost > 0 ? lost - 1 : 0) & 3];
        a->frozen = 1;
        a->freeze_time = a->song_time;
        a->sprites.frozen = 1;
        audio_set_muffled(1);
        a->cursor++;
    }

    if (!a->ending && chart->note_count > 0 && a->cursor >= chart->note_count) {
        /* The chart is done. Play the level's climax .ogv if one was staged;
         * otherwise fall back to cycling the last sprite sheet. */
        a->ending = 1;
        a->ending_at = now_seconds();
        a->ending_song = a->song_time;
        a->scene_flash_at = a->ending_at; /* blink into the climax clip */
        audio_sfx_play(BB_SFX_SHUTTER);
        if (a->frozen) {
            a->frozen = 0;
            a->sprites.frozen = 0;
            audio_set_muffled(0);
        }
        int video_ready = 0;
        if (a->ending_clip[0] && !a->streamer_mode) {
            video_ready = video_open_wait() == 0;
            if (!video_ready) {
                video_ready = video_open(a->ending_clip, a->renderer) == 0;
            }
        }
        if (video_ready) {
            a->ending_video = 1;
            blog("ending: chart over at %.2f, playing climax video %.2fs clip=%s",
                 a->song_time, video_duration(), a->ending_clip);
            if (a->ending_sfx) {
                audio_sfx_play(BB_SFX_CLIMAX);
                blog("ending: level climax audio started");
            } else if (video_audio_open() == 0) {
                video_audio_start();
                blog("ending: climax audio started");
            } else {
                blog("ending: climax audio unavailable (no audio stream or device)");
            }
        } else {
            if (a->ending_sfx) {
                audio_sfx_play(BB_SFX_CLIMAX);
            }
            if (a->streamer_mode) {
                blog("ending: streamer mode, skipping video for %s", a->ending_clip);
            } else {
                blog("ending: chart over at %.2f, video_open failed for %s (%s), falling back to sprite loop",
                     a->song_time, a->ending_clip, video_last_error());
            }
            /* Fallback: keep the last sheet cycling until the results show. */
            double cycle = 0.75;
            int loop = a->sprites.loop_index;
            if (loop >= 0 && loop < a->sprites.keyframes.loop_count) {
                int total = a->sprites.keyframes.loops[loop].total;
                if (total > 0) {
                    cycle = (double)total / ENDING_FPS;
                }
            }
            bb_sprites_end_start(&a->sprites, a->song_time, cycle);
            blog("ending: chart over at %.2f, auto loop %.2fs", a->song_time, cycle);
        }
    }
}

/* Short cut to black and back. Masks the sheet decode when the song moves to
 * a new act, and the climax handover. One dip only, no repeated flashing. */
static void draw_scene_flash(app *a)
{
    if (a->scene_flash_at <= 0.0) {
        return;
    }
    double age = now_seconds() - a->scene_flash_at;
    if (age < 0.0 || age > 0.18) {
        return;
    }
    int alpha;
    if (age < 0.05) {
        alpha = 235;
    } else {
        alpha = (int)(235.0 * (1.0 - (age - 0.05) / 0.13));
    }
    if (alpha < 0) {
        alpha = 0;
    }
    SDL_SetRenderDrawBlendMode(a->renderer, SDL_BLENDMODE_BLEND);
    fill(a->renderer, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 0, 0, 0, (Uint8)alpha });
    SDL_SetRenderDrawBlendMode(a->renderer, SDL_BLENDMODE_NONE);
}

static void draw_play(app *a)
{
    SDL_Renderer *r = a->renderer;
    fill(r, 0, 0, SCREEN_W, SCREEN_H, COL_BG);

    bb_chart *chart = &a->chartset.charts[a->chart_index];

    /* During the ending, play the climax .ogv synced to the chart clock.
     * video_set_time advances the decode pointer as song_time moves forward,
     * so each frame is decoded exactly once. When the clip runs out, move to
     * the results view. If no video is available, fall back to the sprite
     * sheet loop below. */
    if (a->ending && video_is_open()) {
        double video_time = a->song_time - a->ending_song;
        if (video_set_time(video_time) != 0) {
            blog("ending: video ended at t=%.2f, going to results", video_time);
            video_audio_stop();
            finish_run(a);
            return;
        }
        /* Decode a little ahead so the mixer never underruns between frames;
         * this only buffers the clip's PCM, playback itself stays in sync. */
        video_audio_decode_to(video_time + 0.1);
        video_draw(r, SCREEN_W, SCREEN_H);
        draw_text_centered(r, SCREEN_W / 2, 22, 1, "ENDING", COL_DIM);
        draw_scene_flash(a);
        return;
    }

    double sprite_time = a->frozen ? a->freeze_time : a->song_time;
    /* The lead-in is negative time. Show the first loop frame with its own
     * camera key here, so the picture matches when the song starts. */
    if (sprite_time < 0.0 && a->sprites.keyframes.loop_count > 0) {
        sprite_time = a->sprites.keyframes.loops[0].timestamp;
    }
    if (!a->streamer_mode) {
        bb_sprites_draw(&a->sprites, r, sprite_time, SCREEN_W, SCREEN_H);
    } else {
        /* Streamer mode: keep the note lanes and HUD, hide the level art. */
        fill(r, 0, 0, SCREEN_W, SCREEN_H, COL_BG);
        draw_text_centered(r, SCREEN_W / 2, 48, 1, "STREAMER MODE", COL_DIM);
    }
    if (a->sprites.transitions != a->seen_scene_transitions) {
        a->seen_scene_transitions = a->sprites.transitions;
        /* Mods skip the blink and its shutter: their sheets are much bigger
         * than retail, and the flash only makes the swap look like a hitch. */
        if (!level_is_mod(current_level(a))) {
            a->scene_flash_at = now_seconds();
            audio_sfx_play(BB_SFX_SHUTTER);
        }
    }
    if (strcmp(a->sprite_status, a->sprites.status) != 0) {
        snprintf(a->sprite_status, sizeof(a->sprite_status), "%s", a->sprites.status);
        blog("sheet: %s", a->sprite_status);
    }

    bb_playview view;
    memset(&view, 0, sizeof(view));
    view.chart = chart;
    view.judged = a->judged;
    view.chartset = &a->chartset;
    view.state = &a->state;
    view.song_time = a->song_time;
    view.theme = (a->owned & 2u) ? 1 : 0;
    view.note_speed = a->note_speed / 100.0;
    view.no_hud = a->no_hud;
    view.no_beatbar = a->no_beatbar;
    view.duration = a->end_time;
    view.scroll = a->scroll_side;
    view.last_judgement = a->last_judgement;
    view.judgement_age = now_seconds() - a->last_judgement_at;
    view.hit_lane = a->hit_lane;
    view.hit_age = now_seconds() - a->hit_at;
    view.miss_lane = a->miss_lane;
    view.miss_age = now_seconds() - a->miss_at;
    view.miss_word = a->miss_word;
    bb_playview_draw(r, &view, SCREEN_W, SCREEN_H);

    if (a->ending) {
        draw_text_centered(r, SCREEN_W / 2, 22, 1, "ENDING", COL_DIM);
    } else if (a->botplay) {
        draw_text_centered(r, SCREEN_W / 2, 22, 1, "BOTPLAY", COL_DIM);
    }
    if (a->song_time < 0.0) {
        char ready[32];
        snprintf(ready, sizeof(ready), "READY %.1f", -a->song_time);
        draw_text_centered(r, SCREEN_W / 2, 240, 3, ready, COL_DIM);
    }
    draw_scene_flash(a);
}

static const char *const PAUSE_ITEMS[] = { "RESUME", "RESTART", "SETTINGS", "LEVEL SELECT",
                                          "EXIT TO MENU" };
#define PAUSE_ITEM_COUNT ((int)(sizeof(PAUSE_ITEMS) / sizeof(PAUSE_ITEMS[0])))

static int split_chart_names(const bb_level *level, char names[][48], int max);

/* "Virgin Newbie - Virgin", the grey line under the pause title. */
static void pause_subtitle(app *a, char *out, size_t size)
{
    const bb_level *level = current_level(a);
    char names[4][48];
    int count = split_chart_names(level, names, 4);
    if (level && count > 0 && a->chart_index < count) {
        snprintf(out, size, "%s - %s", level->title, names[a->chart_index]);
    } else {
        snprintf(out, size, "%s", level ? level->title : "");
    }
}

/* Leave the run: everything the play loop was holding is released. The menu
 * loop only comes back for the menu targets; RESTART swaps straight to the
 * level song once it has been decoded. */
static void abandon_run(app *a, view_t target)
{
    /* Giving up a run costs EXP, the same as failing it. RESTART keeps the
     * run open (target VIEW_PLAY), so it is not penalised. */
    if (target != VIEW_PLAY && !a->result_counted) {
        a->result_counted = 1;
        progress_award(a, -10);
    }
    a->paused = 0;
    a->unpausing = 0;
    a->frozen = 0;
    a->sprites.frozen = 0;
    a->audio_loaded = 0;
    a->audio_pending = 0;
    a->audio_decoding = 0;
    audio_load_cancel();
    audio_set_muffled(0);
    voice_join(a);
    audio_stop();
    video_close();
    audio_voice_unload_all();
    if (target != VIEW_PLAY) {
        resume_menu_music(a);
    }
    a->view = target;
}

static void draw_pause(app *a)
{
    SDL_Renderer *r = a->renderer;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    fill(r, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 4, 4, 9, 186 });

    if (a->unpausing) {
        /* The countdown owns the screen: no title, no level line, no rows. */
        double elapsed = now_seconds() - a->unpause_started;
        int number = 3 - (int)elapsed;
        if (number > 0) {
            char buf[16];
            snprintf(buf, sizeof(buf), "%d", number);
            draw_text_centered(r, SCREEN_W / 2, 268, 12, buf, COL_TEXT);
        }
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
        return;
    }

    /* Left column as in the retail screen: the title, the level line, then the
     * list with the highlighted row on a translucent slab. */
    draw_text(r, 88, 92, 10, "PAUSED", COL_TEXT);

    char subtitle[128];
    pause_subtitle(a, subtitle, sizeof(subtitle));
    draw_text(r, 88, 208, 2, subtitle, (SDL_Color){ 172, 172, 184, 255 });
    fill(r, 88, 242, 372, 2, (SDL_Color){ 96, 96, 112, 255 });

    for (int i = 0; i < PAUSE_ITEM_COUNT; i++) {
        int y = 300 + i * 54;
        int selected = i == a->pause_index;
        if (selected) {
            fill(r, 76, y - 14, 404, 48, (SDL_Color){ 214, 214, 224, 46 });
        }
        draw_text(r, 88, y, 5, PAUSE_ITEMS[i],
                  selected ? COL_TEXT : (SDL_Color){ 150, 150, 164, 255 });
    }

    draw_text(r, 88, SCREEN_H - 44, 1, "D-PAD SELECT   A CONFIRM   + OR B RESUME", COL_DIM);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
}

static void fill_disc(SDL_Renderer *r, int cx, int cy, int radius, SDL_Color color);
static void draw_star_outline(SDL_Renderer *r, int cx, int cy, int radius, SDL_Color color);

/* Filled five-point star, used for the victory rating. */
static void draw_star_filled(SDL_Renderer *r, int cx, int cy, int radius, SDL_Color color)
{
    float x[10], y[10];
    for (int i = 0; i < 10; i++) {
        float reach = (i % 2 == 0) ? (float)radius : (float)radius * 0.45f;
        float angle = (float)(-M_PI / 2.0 + i * M_PI / 5.0);
        x[i] = (float)cx + cosf(angle) * reach;
        y[i] = (float)cy + sinf(angle) * reach;
    }
    SDL_SetRenderDrawColor(r, color.r, color.g, color.b, color.a);
    for (int row = -radius; row <= radius; row++) {
        float scan = (float)cy + (float)row + 0.5f;
        float hits[10];
        int count = 0;
        for (int i = 0; i < 10; i++) {
            int next = (i + 1) % 10;
            float y1 = y[i];
            float y2 = y[next];
            if ((scan >= y1 && scan < y2) || (scan >= y2 && scan < y1)) {
                float t = (scan - y1) / (y2 - y1);
                hits[count++] = x[i] + t * (x[next] - x[i]);
            }
        }
        for (int i = 1; i < count; i++) {
            float key = hits[i];
            int j = i - 1;
            while (j >= 0 && hits[j] > key) {
                hits[j + 1] = hits[j];
                j--;
            }
            hits[j + 1] = key;
        }
        for (int i = 0; i + 1 < count; i += 2) {
            int left = (int)hits[i];
            int right = (int)hits[i + 1];
            if (right > left) {
                SDL_Rect span = { left, (int)scan, right - left, 1 };
                SDL_RenderFillRect(r, &span);
            }
        }
    }
}

static int victory_stars(double accuracy)
{
    if (accuracy >= 0.90) {
        return 5;
    }
    if (accuracy >= 0.80) {
        return 4;
    }
    if (accuracy >= 0.70) {
        return 3;
    }
    if (accuracy >= 0.60) {
        return 2;
    }
    return 1;
}

/* Retail victory screen: the level art dimmed behind a score, five stars, and
 * the notes/combo/accuracy board. CONTINUE opens the post-song story, RETRY
 * LEVEL reloads the song. */
static void draw_victory(app *a, SDL_Renderer *r)
{
    /* Victory owns the frame: solid black, no level art or play HUD behind. */
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    fill(r, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 0, 0, 0, 255 });

    char score[32];
    snprintf(score, sizeof(score), "%06d", a->state.score);
    const char *label = "SCORE:";
    int label_w = text_width(label, 6);
    int score_w = text_width(score, 7);
    int score_x = (SCREEN_W - (label_w + 18 + score_w)) / 2;
    draw_text(r, score_x, 58, 6, label, (SDL_Color){ 205, 205, 214, 255 });
    draw_text(r, score_x + label_w + 18, 48, 7, score, (SDL_Color){ 247, 183, 50, 255 });

    int stars = victory_stars(bb_state_accuracy(&a->state));
    for (int i = 0; i < 5; i++) {
        int cx = SCREEN_W / 2 + (i - 2) * 104;
        if (i < stars) {
            draw_star_filled(r, cx, 212, 38, (SDL_Color){ 250, 190, 40, 255 });
        } else {
            draw_star_outline(r, cx, 212, 38, (SDL_Color){ 80, 70, 40, 255 });
        }
    }

    int notes = 0;
    for (int i = 0; i < BB_JUDGE_COUNT; i++) {
        if (i != BB_JUDGE_MISS) {
            notes += a->state.counts[i];
        }
    }
    char rows[3][32];
    snprintf(rows[0], sizeof(rows[0]), "%d", notes);
    snprintf(rows[1], sizeof(rows[1]), "%dx", a->state.max_combo);
    snprintf(rows[2], sizeof(rows[2]), "%.0f%%", bb_state_accuracy(&a->state) * 100.0);
    const char *labels[3] = { "NOTES HIT", "MAX COMBO", "ACCURACY" };

    int box_w = 450;
    int box_h = 46;
    int box_x = (SCREEN_W - box_w) / 2;
    for (int i = 0; i < 3; i++) {
        int y = 322 + i * (box_h + 10);
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        fill(r, box_x, y, box_w, 1, (SDL_Color){ 210, 210, 220, 180 });
        fill(r, box_x, y + box_h - 1, box_w, 1, (SDL_Color){ 210, 210, 220, 180 });
        fill(r, box_x, y, 1, box_h, (SDL_Color){ 210, 210, 220, 180 });
        fill(r, box_x + box_w - 1, y, 1, box_h, (SDL_Color){ 210, 210, 220, 180 });
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
        draw_text(r, box_x + 16, y + 11, 2, labels[i], COL_TEXT);
        draw_text(r, box_x + box_w - 16 - text_width(rows[i], 2), y + 11, 2, rows[i], COL_TEXT);
    }

    static const char *const buttons[2] = { "CONTINUE", "RETRY LEVEL" };
    int button_w[2] = { text_width(buttons[0], 4), text_width(buttons[1], 4) };
    int gap = 110;
    int buttons_x = (SCREEN_W - (button_w[0] + gap + button_w[1])) / 2;
    for (int i = 0; i < 2; i++) {
        int x = i == 0 ? buttons_x : buttons_x + button_w[0] + gap;
        int selected = i == a->results_index;
        draw_text(r, x, 640, 4, buttons[i],
                  selected ? COL_TEXT : (SDL_Color){ 112, 112, 126, 255 });
        if (selected) {
            fill(r, x, 682, button_w[i], 2, COL_TEXT);
        }
    }
    draw_text_centered(r, SCREEN_W / 2, 700, 1, "D-PAD SELECT   A CONFIRM", COL_DIM);
}

/* Retail game-over screen from screens/failed.PNG: black field, wide dark red
 * band, huge red LEVEL FAILED. No artwork, stats or grade. */
static void draw_failed(SDL_Renderer *r)
{
    fill(r, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 0, 0, 0, 255 });
    int band = 300;
    int band_h = 120;
    fill(r, 0, band, SCREEN_W, band_h, (SDL_Color){ 34, 7, 8, 255 });
    fill(r, 0, band + 28, SCREEN_W, band_h - 56, (SDL_Color){ 55, 11, 12, 255 });
    draw_text_centered(r, SCREEN_W / 2, band + 22, 8, "LEVEL FAILED", (SDL_Color){ 211, 38, 38, 255 });
    draw_text_centered(r, SCREEN_W / 2, SCREEN_H - 30, 1, "A RETRY    B LEVEL LIST",
                      (SDL_Color){ 95, 95, 108, 255 });
}

static void draw_results(app *a)
{
    SDL_Renderer *r = a->renderer;
    if (!a->state.failed) {
        draw_victory(a, r);
        return;
    }
    draw_failed(r);
}

/* ------------------------------------------------------------------- menu */

/* "Virgin/Normal/Expert" -> names[][], returns how many were found. */
static int split_chart_names(const bb_level *level, char names[][48], int max)
{
    if (!level || !level->chart_names || !level->chart_names[0] || max < 1) {
        return 0;
    }
    int count = 0;
    const char *cursor = level->chart_names;
    while (*cursor && count < max) {
        int len = 0;
        while (cursor[len] && cursor[len] != '/' && len < 47) {
            len++;
        }
        memcpy(names[count], cursor, (size_t)len);
        names[count][len] = '\0';
        count++;
        cursor += len;
        if (*cursor == '/') {
            cursor++;
        }
    }
    return count;
}

/* Circular portraits for the level carousel: the card's own thumb.png,
 * cover-cropped to a square and masked to a disc, cached per level. */
static SDL_Texture *portrait_for(app *a, int level_index)
{
    if (level_index < 0 || level_index >= a->install.level_count) {
        return NULL;
    }
    for (int i = 0; i < 3; i++) {
        if (a->portrait_index[i] == level_index) {
            return a->portraits[i];
        }
    }

    const bb_level *level = &a->install.levels[level_index];
    char path[PATH_MAX_LEN];
    snprintf(path, sizeof(path), "%s/%s/thumb.png", level->root, level->dir);
    SDL_Surface *raw = IMG_Load(path);
    if (!raw) {
        return NULL;
    }

    enum { PORTRAIT_SIZE = 256 };
    SDL_Surface *square = SDL_CreateRGBSurfaceWithFormat(0, PORTRAIT_SIZE, PORTRAIT_SIZE, 32,
                                                         SDL_PIXELFORMAT_ARGB8888);
    if (!square) {
        SDL_FreeSurface(raw);
        return NULL;
    }
    int side = raw->w < raw->h ? raw->w : raw->h;
    SDL_Rect crop = { (raw->w - side) / 2, (raw->h - side) / 2, side, side };
    SDL_BlitScaled(raw, &crop, square, NULL);
    SDL_FreeSurface(raw);

    SDL_LockSurface(square);
    Uint32 *pixels = (Uint32 *)square->pixels;
    int pitch = square->pitch / 4;
    float centre = PORTRAIT_SIZE / 2.0f;
    float radius = centre - 2.0f;
    for (int y = 0; y < PORTRAIT_SIZE; y++) {
        for (int x = 0; x < PORTRAIT_SIZE; x++) {
            float dx = (float)x + 0.5f - centre;
            float dy = (float)y + 0.5f - centre;
            float distance = sqrtf(dx * dx + dy * dy);
            Uint8 red, green, blue, alpha;
            SDL_GetRGBA(pixels[y * pitch + x], square->format, &red, &green, &blue, &alpha);
            if (distance > radius) {
                alpha = 0;
            } else if (distance > radius - 1.5f) {
                alpha = (Uint8)((float)alpha * (radius - distance) / 1.5f);
            }
            pixels[y * pitch + x] = SDL_MapRGBA(square->format, red, green, blue, alpha);
        }
    }
    SDL_UnlockSurface(square);

    SDL_Texture *texture = SDL_CreateTextureFromSurface(a->renderer, square);
    SDL_FreeSurface(square);
    if (texture) {
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    }
    int slot = level_index % 3;
    if (a->portraits[slot]) {
        SDL_DestroyTexture(a->portraits[slot]);
    }
    a->portraits[slot] = texture;
    a->portrait_index[slot] = level_index;
    return texture;
}

/* The chart's own icon from the level's images folder (cathy_virgin_icon.png
 * and friends), cached per chart for the difficulty cards. */
static SDL_Texture *chart_icon_for(app *a, int chart_index, const char *icon)
{
    if (!icon || !icon[0]) {
        return NULL;
    }
    for (int i = 0; i < 4; i++) {
        if (a->chart_icon_level[i] == a->level_index && a->chart_icon_chart[i] == chart_index) {
            return a->chart_icons[i];
        }
    }
    const bb_level *level = current_level(a);
    if (!level) {
        return NULL;
    }
    char path[PATH_MAX_LEN];
    snprintf(path, sizeof(path), "%s/%s/images/%s", level->root, level->dir, icon);
    SDL_Texture *texture = IMG_LoadTexture(a->renderer, path);
    if (!texture) {
        return NULL;
    }
    int slot = chart_index % 4;
    if (a->chart_icons[slot]) {
        SDL_DestroyTexture(a->chart_icons[slot]);
    }
    a->chart_icons[slot] = texture;
    a->chart_icon_level[slot] = a->level_index;
    a->chart_icon_chart[slot] = chart_index;
    return texture;
}

static void draw_star_outline(SDL_Renderer *r, int cx, int cy, int radius, SDL_Color color)
{
    SDL_SetRenderDrawColor(r, color.r, color.g, color.b, color.a);
    int px[10], py[10];
    for (int i = 0; i < 10; i++) {
        float reach = (i % 2 == 0) ? (float)radius : (float)radius * 0.45f;
        float angle = (float)(-M_PI / 2.0 + i * M_PI / 5.0);
        px[i] = cx + (int)(cosf(angle) * reach);
        py[i] = cy + (int)(sinf(angle) * reach);
    }
    for (int i = 0; i < 10; i++) {
        SDL_RenderDrawLine(r, px[i], py[i], px[(i + 1) % 10], py[(i + 1) % 10]);
    }
}

static void fill_disc(SDL_Renderer *r, int cx, int cy, int radius, SDL_Color color)
{
    for (int y = -radius; y <= radius; y++) {
        int half = (int)(sqrtf((float)(radius * radius - y * y)) + 0.5f);
        fill(r, cx - half, cy + y, half * 2 + 1, 1, color);
    }
}

static void draw_disc_ring(SDL_Renderer *r, int cx, int cy, int radius, int thickness, SDL_Color color)
{
    int inner_radius = radius - thickness;
    for (int y = -radius; y <= radius; y++) {
        int outer = (int)(sqrtf((float)(radius * radius - y * y)) + 0.5f);
        if (y > -inner_radius && y < inner_radius) {
            int inner = (int)(sqrtf((float)(inner_radius * inner_radius - y * y)) + 0.5f);
            fill(r, cx - outer, cy + y, outer - inner, 1, color);
            fill(r, cx + inner + 1, cy + y, outer - inner, 1, color);
        } else {
            fill(r, cx - outer, cy + y, outer * 2 + 1, 1, color);
        }
    }
}

static void draw_chevron(SDL_Renderer *r, int x, int y, int direction, SDL_Color color)
{
    SDL_SetRenderDrawColor(r, color.r, color.g, color.b, color.a);
    for (int i = 0; i < 3; i++) {
        if (direction < 0) {
            SDL_RenderDrawLine(r, x + 10 + i, y, x + i, y + 10);
            SDL_RenderDrawLine(r, x + i, y + 10, x + 10 + i, y + 20);
        } else {
            SDL_RenderDrawLine(r, x + i, y, x + 10 + i, y + 10);
            SDL_RenderDrawLine(r, x + 10 + i, y + 10, x + i, y + 20);
        }
    }
}

static void draw_lock(SDL_Renderer *r, int cx, int cy, SDL_Color color)
{
    draw_disc_ring(r, cx, cy - 6, 13, 4, color);
    fill(r, cx - 17, cy - 2, 34, 26, color);
    fill(r, cx - 4, cy + 6, 8, 10, (SDL_Color){ 18, 18, 22, 255 });
}

/* Beat impact at 110 BPM, shared by the carousel, logo and selected row. */
static float menu_pulse(void)
{
    double phase = now_seconds() * (MENU_PULSE_BPM / 60.0);
    phase -= floor(phase);
    return (float)exp(-phase * 6.5);
}

static void draw_menu(app *a)
{
    SDL_Renderer *r = a->renderer;

    /* Diagonal argyle backdrop from the retail level select. */
    fill(r, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 10, 10, 13, 255 });
    SDL_SetRenderDrawColor(r, 19, 19, 24, 255);
    for (int x = -SCREEN_H; x < SCREEN_W + SCREEN_H; x += 30) {
        SDL_RenderDrawLine(r, x, 0, x + SCREEN_H, SCREEN_H);
        SDL_RenderDrawLine(r, x, 0, x - SCREEN_H, SCREEN_H);
    }

    int vol_start = a->volume_start[a->volume_index];
    int vol_end = vol_start + a->volume_levels[a->volume_index];
    if (vol_end <= vol_start) {
        return;
    }
    if (a->level_index < vol_start) {
        a->level_index = vol_start;
    }
    if (a->level_index >= vol_end) {
        a->level_index = vol_end - 1;
    }
    const bb_level *level = &a->install.levels[a->level_index];
    const char *pack = a->volume_names[a->volume_index];

    /* Volume header, top left. */
    draw_text(r, 58, 46, 3, volume_header(pack), COL_TEXT);
    draw_text(r, 60, 98, 1, volume_subtitle(pack), COL_ORANGE);

    /* Volume tabs on a rail, top middle. */
    int rail_x0 = 500, rail_x1 = 780, rail_y = 92;
    fill(r, rail_x0, rail_y, rail_x1 - rail_x0, 2, (SDL_Color){ 120, 120, 132, 255 });
    int step = rail_x1 - rail_x0;
    if (a->volume_count > 1) {
        step /= a->volume_count - 1;
    }
    for (int i = 0; i < a->volume_count && i < 6; i++) {
        int x = rail_x0 + step * i;
        SDL_Color color = i == a->volume_index ? COL_TEXT : (SDL_Color){ 110, 110, 122, 255 };
        for (int dy = -8; dy <= 8; dy++) {
            int half = 8 - (dy < 0 ? -dy : dy);
            fill(r, x - half, rail_y + 1 + dy, half * 2, 1, color);
        }
    }
    char tab[32];
    snprintf(tab, sizeof(tab), "%s", volume_tab(pack));
    draw_text(r, rail_x0 + step * a->volume_index, 112, 1, tab, (SDL_Color){ 205, 205, 215, 255 });

    /* Rank from the global (S)EXP, top right, with the capsule under it. */
    int rank = rank_index();
    const char *rank_name = RANK_NAMES[rank];
    const char *next_name = rank + 1 < RANK_COUNT ? RANK_NAMES[rank + 1] : "MAX";
    int right = SCREEN_W - 58;
    int value_w = text_width(rank_name, 2);
    draw_text(r, right - value_w - text_width("RANK: ", 2), 52, 2, "RANK:", COL_ORANGE);
    draw_text(r, right - value_w, 52, 2, rank_name, COL_TEXT);

    int bar_w = 244, bar_h = 16, bar_y = 96;
    int bar_x = right - bar_w;
    SDL_Color track = { 38, 38, 46, 255 };
    fill(r, bar_x, bar_y, bar_w, bar_h, track);
    fill_disc(r, bar_x, bar_y + bar_h / 2, bar_h / 2, track);
    fill_disc(r, bar_x + bar_w, bar_y + bar_h / 2, bar_h / 2, track);
    float rank_progress = 1.0f;
    if (rank + 1 < RANK_COUNT) {
        int span = RANK_EXP[rank + 1] - RANK_EXP[rank];
        rank_progress = span > 0 ? (float)(g_exp - RANK_EXP[rank]) / (float)span : 1.0f;
    }
    if (rank_progress < 0.0f) {
        rank_progress = 0.0f;
    }
    if (rank_progress > 1.0f) {
        rank_progress = 1.0f;
    }
    int filled = (int)((float)bar_w * rank_progress);
    if (filled > bar_h) {
        fill(r, bar_x, bar_y, filled, bar_h, COL_TEXT);
        fill_disc(r, bar_x, bar_y + bar_h / 2, bar_h / 2, COL_TEXT);
        fill_disc(r, bar_x + filled, bar_y + bar_h / 2, bar_h / 2, COL_TEXT);
    }

    char next_line[80];
    snprintf(next_line, sizeof(next_line), "NEXT RANK: %s", next_name);
    draw_text(r, right - text_width(next_line, 1), 120, 1, next_line, COL_TEXT);

    /* Carousel: the selected level in the middle with the previous and next
     * levels either side. The pulse is a beat impact, not a sine: full size on
     * the 110 BPM beat, then a quick decay until the next thump. */
    float pulse = menu_pulse();
    int centre_x = SCREEN_W / 2, centre_y = 326;
    int radius = 116 + (int)(pulse * 9.0f);

    for (int side = -1; side <= 1; side += 2) {
        int index = a->level_index + side;
        if (index < vol_start || index >= vol_end) {
            continue;
        }
        int cx = centre_x + side * 320;
        int small = 92 + (int)(pulse * 7.0f);
        const bb_level *other = &a->install.levels[index];
        int other_locked = a->unlock_rank[index] >= a->unlocked_levels;
        fill_disc(r, cx, centre_y + 20, small, (SDL_Color){ 26, 26, 32, 255 });
        draw_disc_ring(r, cx, centre_y + 20, small, 4, (SDL_Color){ 60, 60, 70, 255 });
        if (other->coming_soon || other_locked) {
            draw_lock(r, cx, centre_y + 16, (SDL_Color){ 120, 120, 132, 255 });
            draw_text_centered(r, cx, centre_y + 66, 1, "LOCKED", (SDL_Color){ 120, 120, 132, 255 });
        } else {
            SDL_Texture *art = portrait_for(a, index);
            if (art) {
                int inner = small - 8;
                SDL_SetTextureColorMod(art, 96, 96, 106);
                SDL_Rect dst = { cx - inner, centre_y + 20 - inner, inner * 2, inner * 2 };
                SDL_RenderCopy(r, art, NULL, &dst);
                SDL_SetTextureColorMod(art, 255, 255, 255);
            }
        }
    }

    fill_disc(r, centre_x, centre_y, radius, (SDL_Color){ 24, 24, 30, 255 });
    int ring_thickness = 6 + (int)(pulse * 3.0f + 0.5f);
    draw_disc_ring(r, centre_x, centre_y, radius, ring_thickness, COL_TEXT);
    if (level->coming_soon) {
        draw_lock(r, centre_x, centre_y - 12, COL_ORANGE);
        draw_text_centered(r, centre_x, centre_y + 44, 2, "COMING SOON", COL_ORANGE);
    } else if (a->unlock_rank[a->level_index] >= a->unlocked_levels) {
        draw_lock(r, centre_x, centre_y - 12, (SDL_Color){ 150, 150, 165, 255 });
        draw_text_centered(r, centre_x, centre_y + 44, 2, "LOCKED", (SDL_Color){ 150, 150, 165, 255 });
    } else {
        SDL_Texture *art = portrait_for(a, a->level_index);
        if (art) {
            int inner = radius - 8;
            SDL_Rect dst = { centre_x - inner, centre_y - inner, inner * 2, inner * 2 };
            SDL_RenderCopy(r, art, NULL, &dst);
        }
    }

    /* Title block under the carousel, with the page chevrons. The character
     * owns the big line and its meta.cfg colour; the level name sits below. */
    char character[64];
    snprintf(character, sizeof(character), "%s", level->character);
    for (char *p = character; *p; p++) {
        if (*p >= 'a' && *p <= 'z') {
            *p = (char)(*p - 'a' + 'A');
        }
    }
    SDL_Color character_color = { level->color[0], level->color[1], level->color[2], 255 };
    draw_text_centered(r, centre_x, 500, 6, character, character_color);
    draw_text_centered(r, centre_x, 600, 3, level->title, COL_TEXT);
    draw_chevron(r, centre_x - 250, 604, -1, (SDL_Color){ 130, 130, 142, 255 });
    draw_chevron(r, centre_x + 236, 604, 1, (SDL_Color){ 130, 130, 142, 255 });

    /* Round back button, bottom left. */
    fill_disc(r, 78, 668, 26, (SDL_Color){ 58, 58, 70, 255 });
    draw_chevron(r, 64, 656, -1, COL_TEXT);

    const char *hint = "A PLAY   B BACK   L/R VOLUME   X RESCAN";
    draw_text(r, SCREEN_W - 58 - text_width(hint, 1), SCREEN_H - 34, 1, hint,
              (SDL_Color){ 110, 110, 122, 255 });
}

/* The difficulty screen needs the chart list before a run exists. Parsing it
 * on entry fixes the first visit, which used to show a single DEFAULT card
 * because the chartset was still the empty one from boot. */
static void ensure_chartset(app *a)
{
    const bb_level *level = current_level(a);
    if (!level) {
        return;
    }
    if (a->chartset_level == a->level_index && a->chartset.chart_count > 0) {
        return;
    }
    bb_arena_reset(&a->play_arena);
    char path[PATH_MAX_LEN];
    snprintf(path, sizeof(path), "%s/%s/config/notes.cfg", level->root, level->dir);
    int charts = bb_chartset_load(&a->play_arena, path, level->bpm, &a->chartset);
    if (charts > 0) {
        default_palette(&a->chartset);
        a->chartset_level = a->level_index;
        blog("difficulty: loaded %d charts for %s", charts, level->id);
    } else {
        a->chartset.chart_count = 0;
        blog("difficulty: chart load failed for %s", level->id);
    }
}

/* Pre-song wait: the level's splash while the jobs load, then the first
 * animation frame until the song is ready (A skips the rest of the hold). */
static void begin_splash(app *a)
{
    if (a->splash_art) {
        SDL_DestroyTexture(a->splash_art);
        a->splash_art = NULL;
    }
    const bb_level *level = current_level(a);
    if (level) {
        char path[PATH_MAX_LEN];
        snprintf(path, sizeof(path), "%s/%s/splash.png", level->root, level->dir);
        a->splash_art = IMG_LoadTexture(a->renderer, path);
    }
    a->load_ready = 0;
    a->splash_started = now_seconds();
    a->load_progress = 0.0f;
    a->splash_loading = 0;
    a->view = VIEW_SPLASH;
    /* Load now, not after the hold: the bar can then show real work. */
    start_level(a, 1);
}

static void draw_splash(app *a)
{
    SDL_Renderer *r = a->renderer;
    fill(r, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 0, 0, 0, 255 });
    const bb_level *level = current_level(a);

    double preview = 0.0;
    if (a->sprites.keyframes.loop_count > 0) {
        preview = a->sprites.keyframes.loops[0].timestamp;
    }
    /* Pump the sheet decode and upload even under the splash. The black fill
     * after it hides the frame, so a transparent splash cannot show the level
     * behind it. */
    bb_sprites_draw(&a->sprites, r, preview, SCREEN_W, SCREEN_H);
    if (!a->load_ready && a->splash_art) {
        fill(r, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 0, 0, 0, 255 });
        SDL_RenderCopy(r, a->splash_art, NULL, NULL);
    }

    if (level) {
        draw_text(r, 40, SCREEN_H - 94, 2, level->title, COL_TEXT);
    }
    draw_loading_bar(a, 40, SCREEN_H - 52, 280, 8);
    draw_text(r, SCREEN_W - 40 - text_width("LOADING", 1), SCREEN_H - 40, 1, "LOADING",
              (SDL_Color){ 110, 110, 122, 255 });
}

static void draw_difficulty(app *a)
{
    SDL_Renderer *r = a->renderer;
    fill(r, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 6, 6, 8, 255 });

    ensure_chartset(a);
    const bb_chartset *set = &a->chartset;
    if (set->chart_count < 1) {
        draw_text_centered(r, SCREEN_W / 2, 240, 2, "CHART COULD NOT BE READ", COL_BAD);
        draw_text_centered(r, SCREEN_W / 2, SCREEN_H - 60, 2, "B BACK", COL_DIM);
        return;
    }
    int count = set->chart_count;
    if (a->chart_index >= count) {
        a->chart_index = count - 1;
    }
    if (a->chart_index < 0) {
        a->chart_index = 0;
    }

    /* Title block. */
    draw_text_centered(r, SCREEN_W / 2, 62, 6, "SELECT DIFFICULTY", COL_TEXT);
    fill(r, SCREEN_W / 2 - 320, 146, 640, 2, (SDL_Color){ 90, 90, 100, 255 });
    draw_text_centered(r, SCREEN_W / 2, 222, 1, "BEAT THE LEVEL WITH AT LEAST 4",
                      (SDL_Color){ 130, 130, 140, 255 });
    draw_text_centered(r, SCREEN_W / 2, 240, 1, "STARS TO UNLOCK AUTOPLAY",
                      (SDL_Color){ 130, 130, 140, 255 });

    /* Cards: the selected one is wider and outlined, as in the retail screen. */
    int cards = count > 3 ? 3 : count;
    int widths[3];
    int xs[3];
    int total = 0;
    for (int i = 0; i < cards; i++) {
        widths[i] = i == a->chart_index ? 336 : 252;
        total += widths[i];
    }
    total += 54 * (cards - 1);
    int cursor_x = (SCREEN_W - total) / 2;
    for (int i = 0; i < cards; i++) {
        xs[i] = cursor_x;
        cursor_x += widths[i] + 54;
    }

    int card_y = 320, card_h = 106;
    for (int i = 0; i < cards; i++) {
        int x = xs[i];
        int w = widths[i];
        int selected = i == a->chart_index;
        int y = selected ? card_y - 6 : card_y;
        int h = selected ? card_h + 12 : card_h;

        fill(r, x, y, w, h, (SDL_Color){ 22, 22, 27, 235 });
        SDL_Color border = selected ? COL_TEXT : (SDL_Color){ 55, 55, 65, 255 };
        fill(r, x, y, w, 2, border);
        fill(r, x, y + h - 2, w, 2, border);
        fill(r, x, y, 2, h, border);
        fill(r, x + w - 2, y, 2, h, border);

        const char *name = set->charts[i].name ? set->charts[i].name : "DEFAULT";
        draw_text(r, x + 20, y + 18, 2, name, selected ? COL_TEXT : (SDL_Color){ 200, 200, 210, 255 });

        /* Five empty rank stars. */
        for (int star = 0; star < 5; star++) {
            draw_star_outline(r, x + 32 + star * 26, y + 68, 10, (SDL_Color){ 150, 140, 118, 255 });
        }

        /* Difficulty bars in the card corner, and the character's own icon. */
        static const SDL_Color bars[4] = {
            { 70, 120, 220, 255 }, { 70, 120, 220, 255 }, { 224, 150, 40, 255 }, { 210, 70, 60, 255 },
        };
        for (int b = 0; b < 4; b++) {
            fill(r, x + w - 52 + b * 9, y + 12, 5, 10 + b * 5, bars[b]);
        }
        SDL_Texture *icon = chart_icon_for(a, i, set->charts[i].icon);
        if (icon) {
            if (!selected) {
                SDL_SetTextureColorMod(icon, 150, 150, 160);
            }
            SDL_Rect dst = { x + w - 82, y + 40, 56, 56 };
            SDL_RenderCopy(r, icon, NULL, &dst);
            SDL_SetTextureColorMod(icon, 255, 255, 255);
        }

        /* High score and max combo bars under the card. */
        SDL_Color score_bg = selected ? (SDL_Color){ 186, 126, 34, 255 } : (SDL_Color){ 84, 62, 30, 255 };
        SDL_Color combo_bg = selected ? (SDL_Color){ 128, 84, 26, 255 } : (SDL_Color){ 70, 54, 28, 255 };
        SDL_Color label_color = selected ? COL_TEXT : (SDL_Color){ 170, 150, 120, 255 };
        SDL_Color value_color = selected ? COL_TEXT : (SDL_Color){ 150, 132, 106, 255 };

        int stat_y = y + h + 8;
        fill(r, x, stat_y, w, 30, score_bg);
        draw_text(r, x + 16, stat_y + 6, 2, "HIGH SCORE", label_color);
        draw_text(r, x + w - 16 - text_width("000000", 2), stat_y + 6, 2, "000000", value_color);

        fill(r, x, stat_y + 34, w, 30, combo_bg);
        draw_text(r, x + 16, stat_y + 40, 2, "MAX COMBO", label_color);
        draw_text(r, x + w - 16 - text_width("x0", 2), stat_y + 40, 2, "x0", value_color);
    }

    /* Round back button and the (still disabled) modifiers tab. */
    fill_disc(r, 78, 668, 26, (SDL_Color){ 58, 58, 70, 255 });
    draw_chevron(r, 64, 656, -1, COL_TEXT);

    char modifiers[48];
    snprintf(modifiers, sizeof(modifiers), "MODIFIERS  %.1fx", a->note_speed / 100.0);
    draw_text(r, SCREEN_W - 92 - text_width(modifiers, 3), 638, 3, modifiers,
              (SDL_Color){ 130, 130, 140, 255 });
    draw_chevron(r, 1206, 646, 1, COL_TEXT);
    draw_text(r, 64, SCREEN_H - 58, 1, "L/R MODIFIERS   A PLAY   B BACK", COL_DIM);
}

/* Note speed, no HUD and no beat bar. Opened with a shoulder button on the
 * difficulty screen, so the choices apply to the run that follows. */
static void draw_modifiers(app *a)
{
    SDL_Renderer *r = a->renderer;
    draw_difficulty(a);

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    fill(r, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 0, 0, 0, 190 });
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);

    const int px = 380, py = 120, pw = 520, ph = 430;
    fill_rounded(r, px - 3, py - 3, pw + 6, ph + 6, 18, (SDL_Color){ 118, 118, 132, 235 });
    fill_rounded(r, px, py, pw, ph, 16, (SDL_Color){ 12, 12, 16, 252 });
    draw_text_centered(r, px + pw / 2, py + 26, 5, "MODIFIERS", COL_TEXT);

    static const char *const labels[3] = { "NOTE SPEED", "NO HUD", "NO BEAT BAR" };
    for (int i = 0; i < 3; i++) {
        int y = py + 120 + i * 78;
        int selected = i == a->settings_row;
        if (selected) {
            fill(r, px + 16, y - 12, pw - 32, 54, (SDL_Color){ 34, 34, 42, 255 });
        }
        draw_text(r, px + 34, y, 2, labels[i], selected ? COL_TEXT : COL_DIM);
        char value[24];
        if (i == 0) {
            snprintf(value, sizeof(value), "%.1fx", a->note_speed / 100.0);
        } else if (i == 1) {
            snprintf(value, sizeof(value), "%s", a->no_hud ? "ON" : "OFF");
        } else {
            snprintf(value, sizeof(value), "%s", a->no_beatbar ? "ON" : "OFF");
        }
        draw_text(r, px + pw - 34 - text_width(value, 2), y, 2, value, COL_TEXT);
    }

    draw_text_centered(r, px + pw / 2, py + ph - 34, 1,
                      "LEFT/RIGHT CHANGE   A TOGGLE   B BACK", COL_DIM);
}

typedef struct {
    const char *label;
    int enabled;
} menu_row;

static const menu_row MENU_ITEMS[] = {
    { "PLAY", 1 },   { "OPTIONS", 1 },   { "MODS", 1 },   { "SHOP", 0 },
    { "EXTRAS", 0 }, { "ACHIEVEMENTS", 1 }, { "QUIT", 1 },
};
#define MENU_ITEM_COUNT ((int)(sizeof(MENU_ITEMS) / sizeof(MENU_ITEMS[0])))

/* Soft stage light and blocky scenery behind the right half, the way the
 * original's menu sits in its voxel room. Shared by the title and options
 * screens so the menu keeps one look. */
static void draw_stage_backdrop(SDL_Renderer *r)
{
    fill(r, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 9, 9, 13, 255 });
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    for (int i = 0; i < 14; i++) {
        int band = 320 - i * 20;
        fill(r, 930 + (320 - band) / 2, 0, band, SCREEN_H, (SDL_Color){ 66, 62, 78, 7 });
    }
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    static const SDL_Rect blocks[] = {
        { 660, 470, 130, 250 }, { 800, 530, 150, 190 }, { 960, 430, 96, 290 },
        { 1070, 570, 170, 150 }, { 580, 610, 90, 110 },
    };
    for (unsigned i = 0; i < sizeof(blocks) / sizeof(blocks[0]); i++) {
        fill(r, blocks[i].x, blocks[i].y, blocks[i].w, blocks[i].h, (SDL_Color){ 25, 25, 33, 255 });
    }
}

static void draw_title(app *a)
{
    SDL_Renderer *r = a->renderer;
    draw_stage_backdrop(r);

    /* Wordmark: white letters throwing a red shadow, framed by the pink and
     * orange stripes of the logo badge. The whole badge pulses on the same
     * 110 BPM beat as the level carousel. */
    float logo_scale = 1.0f + menu_pulse() * 0.05f;
    float old_scale_x = 1.0f, old_scale_y = 1.0f;
    SDL_RenderGetScale(r, &old_scale_x, &old_scale_y);
    SDL_RenderSetScale(r, logo_scale, logo_scale);
    const float logo_cx = 192.0f, logo_cy = 106.0f;
#define LOGO_X(v) ((int)((float)(v) + logo_cx * (1.0f / logo_scale - 1.0f)))
#define LOGO_Y(v) ((int)((float)(v) + logo_cy * (1.0f / logo_scale - 1.0f)))
#define LOGO_W(v) (v)
    fill(r, LOGO_X(58), LOGO_Y(40), LOGO_W(268), LOGO_W(9), (SDL_Color){ 226, 48, 74, 255 });
    fill(r, LOGO_X(58), LOGO_Y(49), LOGO_W(196), LOGO_W(5), (SDL_Color){ 255, 47, 138, 255 });
    fill(r, LOGO_X(58), LOGO_Y(168), LOGO_W(268), LOGO_W(6), (SDL_Color){ 255, 122, 48, 255 });
    draw_text(r, LOGO_X(66), LOGO_Y(60), 7, "BEAT", (SDL_Color){ 226, 48, 74, 255 });
    draw_text(r, LOGO_X(60), LOGO_Y(54), 7, "BEAT", COL_TEXT);
    draw_text(r, LOGO_X(66), LOGO_Y(118), 7, "BANGER", (SDL_Color){ 226, 48, 74, 255 });
    draw_text(r, LOGO_X(60), LOGO_Y(112), 7, "BANGER", COL_TEXT);
#undef LOGO_X
#undef LOGO_Y
#undef LOGO_W
    SDL_RenderSetScale(r, old_scale_x, old_scale_y);

    for (int i = 0; i < MENU_ITEM_COUNT; i++) {
        int y = 210 + i * 50;
        int selected = i == a->menu_index;
        SDL_Color color = MENU_ITEMS[i].enabled ? (selected ? COL_TEXT : COL_DIM)
                                                : (selected ? (SDL_Color){ 150, 150, 170, 255 }
                                                            : (SDL_Color){ 82, 82, 96, 255 });
        /* Selection is a small right shift, not an arrow marker. */
        draw_text(r, selected ? 82 : 64, y, 4, MENU_ITEMS[i].label, color);
        if (!MENU_ITEMS[i].enabled) {
            draw_text(r, 64 + text_width(MENU_ITEMS[i].label, 4) + 22, y + 12, 1, "COMING SOON",
                      selected ? (SDL_Color){ 190, 130, 90, 255 } : (SDL_Color){ 92, 74, 60, 255 });
        }
    }

    /* Icon row and build string along the bottom, as in the reference menu. */
    for (int i = 0; i < 6; i++) {
        int x = 64 + i * 44;
        fill(r, x, 640, 26, 26, (SDL_Color){ 92, 92, 108, 255 });
        fill(r, x + 4, 644, 18, 18, (SDL_Color){ 14, 14, 18, 255 });
        fill(r, x + 8, 648, 10, 10, (SDL_Color){ 92, 92, 108, 255 });
    }

    const char *hint = "D-PAD SELECT   A CONFIRM   + QUIT";
    draw_text(r, SCREEN_W - 40 - text_width(hint, 1), SCREEN_H - 58, 1, hint, COL_DIM);

    char footer[200];
    snprintf(footer, sizeof(footer), "beatbanger-nx %s  %d LEVELS  %s", BB_VERSION, a->install.level_count,
             a->install.root);
    draw_text(r, SCREEN_W - 40 - text_width(footer, 1), SCREEN_H - 34, 1, footer, (SDL_Color){ 105, 105, 120, 255 });
}

/* Main-menu MODS browser: one row per installed 2.x mod level. */
static void draw_mods(app *a)
{
    SDL_Renderer *r = a->renderer;
    draw_stage_backdrop(r);
    draw_text(r, 64, 54, 7, "MODS", COL_TEXT);
    draw_text(r, 66, 132, 2, "COMMUNITY CHARTS", COL_DIM);

    int count = mod_level_count(a);
    if (count <= 0) {
        draw_text(r, 66, 230, 3, "NO MODS INSTALLED", (SDL_Color){ 170, 170, 184, 255 });
        draw_text(r, 66, 292, 1, "PUT 2.X MOD PACKS IN sdmc:/switch/beatbanger/mods", COL_DIM);
        draw_text(r, 66, 318, 1, "EACH NEEDS default/config/notes.cfg", COL_DIM);
        draw_text(r, 64, SCREEN_H - 58, 1, "B BACK", COL_DIM);
        return;
    }

    enum { VISIBLE = 4, ROW_H = 116 };
    int start = 0;
    if (a->mod_index >= VISIBLE) {
        start = a->mod_index - VISIBLE + 1;
    }
    if (start + VISIBLE > count) {
        start = count > VISIBLE ? count - VISIBLE : 0;
    }

    for (int row = 0; row < VISIBLE && start + row < count; row++) {
        int ordinal = start + row;
        int index = mod_level_at(a, ordinal);
        if (index < 0) {
            continue;
        }
        const bb_level *level = &a->install.levels[index];
        int y = 186 + row * ROW_H;
        int selected = ordinal == a->mod_index;
        if (selected) {
            fill(r, 52, y - 12, SCREEN_W - 104, ROW_H - 18, (SDL_Color){ 36, 36, 46, 255 });
            fill(r, 52, y - 12, 4, ROW_H - 18, COL_TEXT);
        }

        int art_size = 78;
        SDL_Texture *art = portrait_for(a, index);
        if (art) {
            SDL_Rect dst = { 74, y, art_size, art_size };
            SDL_RenderCopy(r, art, NULL, &dst);
        } else {
            fill(r, 74, y, art_size, art_size, (SDL_Color){ 58, 58, 70, 255 });
        }

        SDL_Color title_color = selected ? COL_TEXT : (SDL_Color){ 178, 178, 192, 255 };
        draw_text(r, 178, y + 4, 4, level->title, title_color);
        const char *character = level->character && level->character[0] ? level->character : "MOD LEVEL";
        draw_text(r, 180, y + 48, 1, character, COL_DIM);

        char stats[80];
        snprintf(stats, sizeof(stats), "%d CHARTS   %d NOTES", level->chart_count, level->note_count);
        draw_text(r, SCREEN_W - 84 - text_width(stats, 1), y + 48, 1, stats, COL_DIM);
        if (selected) {
            draw_text(r, SCREEN_W - 84 - text_width("A PLAY", 1), y + 4, 1, "A PLAY", COL_TEXT);
        }
    }

    draw_text(r, 64, SCREEN_H - 58, 1, "D-PAD SELECT   A PLAY   B BACK", COL_DIM);
    char footer[120];
    snprintf(footer, sizeof(footer), "beatbanger-nx %s  %d MODS", BB_VERSION, count);
    draw_text(r, SCREEN_W - 40 - text_width(footer, 1), SCREEN_H - 34, 1, footer,
              (SDL_Color){ 105, 105, 120, 255 });
}

/* --------------------------------------------------------- extras and shop */

typedef struct {
    const char *name;
    const char *desc;
    int price;
    unsigned bit;
} shop_entry;

static const shop_entry SHOP[] = {
    { "JASMINE TOY", "SQUEAKY TOY FOR THE TOYS TAB", 500, 1u },
    { "NEON LANES", "BRIGHT NOTE COLOURS IN PLAY", 800, 2u },
};
#define SHOP_COUNT ((int)(sizeof(SHOP) / sizeof(SHOP[0])))

static void gallery_mark(app *a)
{
    a->gallery_views++;
    settings_save(a);
    if (a->gallery_views >= 3) {
        achievement_unlock(a, 3);
    }
}

static void draw_extras(app *a)
{
    SDL_Renderer *r = a->renderer;
    draw_stage_backdrop(r);
    draw_text(r, 64, 54, 7, "EXTRAS", COL_TEXT);
    draw_text(r, 66, 132, 2, "SPECIAL FEATURES", COL_DIM);

    static const char *const rows[2] = { "GALLERY", "TOYS" };
    static const char *const notes[2] = { "LEVEL ART FROM YOUR INSTALL",
                                          "JASMINE, IF YOU BOUGHT THE TOY" };
    for (int i = 0; i < 2; i++) {
        int y = 230 + i * 110;
        int selected = i == a->extras_index;
        if (selected) {
            fill(r, 52, y - 14, SCREEN_W - 104, 88, (SDL_Color){ 36, 36, 46, 255 });
            fill(r, 52, y - 14, 4, 88, COL_TEXT);
        }
        draw_text(r, 76, y, 4, rows[i], selected ? COL_TEXT : COL_DIM);
        draw_text(r, 76, y + 46, 1, notes[i], COL_DIM);
    }

    char footer[120];
    snprintf(footer, sizeof(footer), "%d/%d ACHIEVEMENTS   %d HONKS",
             (int)__builtin_popcount(a->achievements), ACHIEVEMENT_COUNT, a->honks);
    draw_text(r, 64, SCREEN_H - 34, 1, footer, (SDL_Color){ 105, 105, 120, 255 });
    draw_text(r, SCREEN_W - 40 - text_width("D-PAD SELECT   A CONFIRM   B BACK", 1), SCREEN_H - 34, 1,
              "D-PAD SELECT   A CONFIRM   B BACK", COL_DIM);
}

static void draw_gallery(app *a)
{
    SDL_Renderer *r = a->renderer;
    draw_stage_backdrop(r);
    draw_text(r, 64, 44, 7, "GALLERY", COL_TEXT);

    int count = a->install.level_count;
    if (count <= 0) {
        draw_text_centered(r, SCREEN_W / 2, 340, 3, "NO ART FOUND", COL_DIM);
        draw_text(r, 64, SCREEN_H - 58, 1, "B BACK", COL_DIM);
        return;
    }
    if (a->gallery_index < 0) {
        a->gallery_index = 0;
    }
    if (a->gallery_index >= count) {
        a->gallery_index = count - 1;
    }
    const bb_level *level = &a->install.levels[a->gallery_index];

    int cx = SCREEN_W / 2;
    int cy = 330;
    fill_disc(r, cx, cy, 214, (SDL_Color){ 22, 22, 28, 255 });
    draw_disc_ring(r, cx, cy, 214, 6, (SDL_Color){ 70, 70, 84, 255 });
    SDL_Texture *art = portrait_for(a, a->gallery_index);
    if (art) {
        SDL_Rect dst = { cx - 204, cy - 204, 408, 408 };
        SDL_RenderCopy(r, art, NULL, &dst);
    } else {
        draw_text_centered(r, cx, cy - 12, 3, "NO ART", COL_DIM);
    }

    draw_text_centered(r, cx, 570, 4, level->title, COL_TEXT);
    char meta[120];
    snprintf(meta, sizeof(meta), "%d / %d", a->gallery_index + 1, count);
    draw_text_centered(r, cx, 612, 2, meta, COL_DIM);
    draw_chevron(r, cx - 300, 330, -1, (SDL_Color){ 150, 150, 165, 255 });
    draw_chevron(r, cx + 288, 330, 1, (SDL_Color){ 150, 150, 165, 255 });
    draw_text(r, 64, SCREEN_H - 58, 1, "LEFT/RIGHT BROWSE   B BACK", COL_DIM);
}

static void draw_shop(app *a)
{
    SDL_Renderer *r = a->renderer;
    draw_stage_backdrop(r);
    draw_text(r, 64, 54, 7, "SHOP", COL_TEXT);
    draw_text(r, 66, 132, 2, "SPEND YOUR EXP", COL_DIM);

    char exp[64];
    snprintf(exp, sizeof(exp), "%d EXP", g_exp);
    draw_text(r, SCREEN_W - 58 - text_width(exp, 3), 62, 3, exp, COL_ORANGE);

    for (int i = 0; i < SHOP_COUNT; i++) {
        const shop_entry *item = &SHOP[i];
        int y = 210 + i * 130;
        int selected = i == a->shop_index;
        int owned = (a->owned & item->bit) != 0;
        if (selected) {
            fill(r, 52, y - 16, SCREEN_W - 104, 104, (SDL_Color){ 36, 36, 46, 255 });
            fill(r, 52, y - 16, 4, 104, COL_TEXT);
        }
        draw_text(r, 76, y, 4, item->name, selected ? COL_TEXT : COL_DIM);
        draw_text(r, 76, y + 46, 1, item->desc, COL_DIM);
        char price[48];
        if (owned) {
            snprintf(price, sizeof(price), "OWNED");
        } else {
            snprintf(price, sizeof(price), "%d EXP", item->price);
        }
        SDL_Color color = owned ? (SDL_Color){ 120, 220, 140, 255 }
                                : (g_exp >= item->price ? COL_TEXT : (SDL_Color){ 150, 90, 90, 255 });
        draw_text(r, SCREEN_W - 84 - text_width(price, 3), y + 24, 3, price, color);
        if (selected && !owned && g_exp >= item->price) {
            draw_text(r, SCREEN_W - 84 - text_width("A BUY", 1), y + 66, 1, "A BUY", COL_TEXT);
        }
    }

    draw_text(r, 64, SCREEN_H - 58, 1, "D-PAD SELECT   A BUY   B BACK", COL_DIM);
}

/* Text-only achievements browser: no icon assets are exposed by the game. */
static void draw_achievements(app *a)
{
    SDL_Renderer *r = a->renderer;
    draw_stage_backdrop(r);
    draw_text(r, 64, 44, 7, "ACHIEVEMENTS", COL_TEXT);

    int earned = 0;
    for (int i = 0; i < ACHIEVEMENT_COUNT; i++) {
        if (achievement_unlocked(a, i)) {
            earned++;
        }
    }
    char count[64];
    snprintf(count, sizeof(count), "%d / %d", earned, ACHIEVEMENT_COUNT);
    draw_text(r, 66, 118, 2, count, (SDL_Color){ 247, 183, 50, 255 });
    draw_text(r, 260, 124, 1, "TEXT LIST", COL_DIM);

    enum { VISIBLE = 10, ROW_H = 49 };
    int start = 0;
    if (a->ach_index >= VISIBLE) {
        start = a->ach_index - VISIBLE + 1;
    }
    if (start + VISIBLE > ACHIEVEMENT_COUNT) {
        start = ACHIEVEMENT_COUNT > VISIBLE ? ACHIEVEMENT_COUNT - VISIBLE : 0;
    }

    for (int row = 0; row < VISIBLE && start + row < ACHIEVEMENT_COUNT; row++) {
        int i = start + row;
        int y = 166 + row * ROW_H;
        int selected = i == a->ach_index;
        int unlocked = achievement_unlocked(a, i);
        if (selected) {
            fill(r, 52, y - 6, SCREEN_W - 104, ROW_H - 4, (SDL_Color){ 52, 52, 66, 220 });
        }
        draw_text(r, 70, y, 2, ACHIEVEMENTS[i].name,
                  unlocked ? COL_TEXT : (SDL_Color){ 120, 120, 134, 255 });
        draw_text(r, 72, y + 24, 1, ACHIEVEMENTS[i].desc, COL_DIM);
        const char *status = unlocked ? "UNLOCKED" : "LOCKED";
        draw_text(r, SCREEN_W - 70 - text_width(status, 1), y + 8, 1, status,
                  unlocked ? (SDL_Color){ 247, 183, 50, 255 } : (SDL_Color){ 88, 88, 102, 255 });
    }

    draw_text(r, 64, SCREEN_H - 58, 1, "D-PAD SELECT   B BACK", COL_DIM);
    char footer[80];
    snprintf(footer, sizeof(footer), "beatbanger-nx %s", BB_VERSION);
    draw_text(r, SCREEN_W - 40 - text_width(footer, 1), SCREEN_H - 34, 1, footer,
              (SDL_Color){ 105, 105, 120, 255 });
}

/* Short top-center unlock card, queued so a multi-unlock run shows each one. */
static void draw_achievement_toast(app *a)
{
    double now = now_seconds();
    if (a->ach_toast_index < 0 || now - a->ach_toast_at > 3.4) {
        a->ach_toast_index = -1;
        for (int i = 0; i < ACHIEVEMENT_COUNT; i++) {
            if (a->ach_toast_queue & (1u << i)) {
                a->ach_toast_queue &= ~(1u << i);
                a->ach_toast_index = i;
                a->ach_toast_at = now;
                break;
            }
        }
        if (a->ach_toast_index < 0) {
            return;
        }
    }

    int w = 620;
    int h = 96;
    int x = (SCREEN_W - w) / 2;
    int y = 34;
    SDL_Renderer *r = a->renderer;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    fill(r, x + 5, y + 6, w, h, (SDL_Color){ 0, 0, 0, 150 });
    fill(r, x, y, w, h, (SDL_Color){ 24, 24, 32, 238 });
    fill(r, x, y, 7, h, (SDL_Color){ 247, 183, 50, 255 });
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);

    draw_text(r, x + 24, y + 13, 1, "ACHIEVEMENT UNLOCKED",
              (SDL_Color){ 247, 183, 50, 255 });
    draw_text(r, x + 24, y + 31, 2, ACHIEVEMENTS[a->ach_toast_index].name, COL_TEXT);
    draw_text(r, x + 24, y + 67, 1, ACHIEVEMENTS[a->ach_toast_index].desc, COL_DIM);
}

static const char *const SETTINGS_TABS[] = { "AUDIO", "GAMEPLAY", "CONTROLS", "DEV", "TOYS" };
#define SETTINGS_SECTION_COUNT ((int)(sizeof(SETTINGS_TABS) / sizeof(SETTINGS_TABS[0])))

static int settings_rows(int section)
{
    switch (section) {
    case 0:
        return 4; /* master, music, sfx, voice */
    case 1:
        return 3; /* note scroll, audio offset, skip cutscenes */
    case 3:
        return 5; /* skip ending, botplay, streamer, logging, unlock all */
    case 2:
        return 5; /* four lanes + pause */
    case 4:
        return 1; /* honk */
    default:
        return 0;
    }
}

static const char *button_name(int button)
{
    switch (button) {
    case SDL_CONTROLLER_BUTTON_A:
        return "A";
    case SDL_CONTROLLER_BUTTON_B:
        return "B";
    case SDL_CONTROLLER_BUTTON_X:
        return "X";
    case SDL_CONTROLLER_BUTTON_Y:
        return "Y";
    case SDL_CONTROLLER_BUTTON_BACK:
        return "MINUS";
    case SDL_CONTROLLER_BUTTON_START:
        return "PLUS";
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
        return "L";
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
        return "R";
    case SDL_CONTROLLER_BUTTON_DPAD_UP:
        return "D-UP";
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
        return "D-DOWN";
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
        return "D-LEFT";
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
        return "D-RIGHT";
    case SDL_CONTROLLER_BUTTON_LEFTSTICK:
        return "L-STICK";
    case SDL_CONTROLLER_BUTTON_RIGHTSTICK:
        return "R-STICK";
    default:
        return "BUTTON";
    }
}

/* Rounded panel: draw a slightly larger rounded slab in the border colour,
 * then the inner slab on top. Rows are scanlines; good enough at 520 px. */
static void fill_rounded(SDL_Renderer *r, int x, int y, int w, int h, int radius, SDL_Color color)
{
    for (int row = 0; row < h; row++) {
        int inset = 0;
        if (row < radius) {
            int dy = radius - row;
            inset = radius - (int)sqrtf((float)(radius * radius - dy * dy));
        } else if (row >= h - radius) {
            int dy = row - (h - radius) + 1;
            inset = radius - (int)sqrtf((float)(radius * radius - dy * dy));
        }
        if (inset < 0) {
            inset = 0;
        }
        if (inset > w / 2) {
            inset = w / 2;
        }
        fill(r, x + inset, y + row, w - inset * 2, 1, color);
    }
}

static void settings_adjust_volume(app *a, int delta)
{
    int *value = NULL;
    int channel = AUDIO_VOL_MASTER;
    switch (a->settings_row) {
    case 0:
        value = &a->master_volume;
        channel = AUDIO_VOL_MASTER;
        break;
    case 1:
        value = &a->music_volume;
        channel = AUDIO_VOL_MUSIC;
        break;
    case 2:
        value = &a->sfx_volume;
        channel = AUDIO_VOL_SFX;
        break;
    default:
        value = &a->voice_volume;
        channel = AUDIO_VOL_VOICE;
        break;
    }
    *value += delta;
    if (*value < 0) {
        *value = 0;
    }
    if (*value > 100) {
        *value = 100;
    }
    audio_set_volume(channel, *value);
    settings_save(a);
}

/* Floating settings panel over the dimmed title (or pause) screen, as in
 * screens/settings.PNG. The boombox artwork is intentionally not redrawn. */
static void draw_options(app *a)
{
    SDL_Renderer *r = a->renderer;
    if (a->options_from_pause == 1) {
        draw_play(a);
    } else if (a->options_from_pause == 2) {
        draw_extras(a);
    } else {
        draw_title(a);
    }
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    fill(r, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 0, 0, 0, 190 });
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);

    const int px = 380, py = 58, pw = 520, ph = 604;
    fill_rounded(r, px - 3, py - 3, pw + 6, ph + 6, 18, (SDL_Color){ 118, 118, 132, 235 });
    fill_rounded(r, px, py, pw, ph, 16, (SDL_Color){ 12, 12, 16, 252 });
    fill_rounded(r, px + 3, py + 3, pw - 6, ph - 6, 14, (SDL_Color){ 17, 17, 22, 252 });

    draw_text_centered(r, px + pw / 2, 82, 5, "SETTINGS", COL_TEXT);

    for (int i = 0; i < SETTINGS_SECTION_COUNT; i++) {
        int column = i % 2;
        int row = i / 2;
        int cx = column == 0 ? px + 150 : px + pw - 150;
        int y = 148 + row * 38;
        int selected = i == a->settings_section;
        SDL_Color color = selected ? COL_TEXT : (SDL_Color){ 135, 135, 150, 255 };
        draw_text_centered(r, cx, y, 2, SETTINGS_TABS[i], color);
        if (selected) {
            int half = text_width(SETTINGS_TABS[i], 2) / 2;
            fill(r, cx - half, y + 26, half * 2, 2, COL_TEXT);
        }
    }

    fill(r, px + 34, 264, pw - 68, 1, (SDL_Color){ 90, 90, 104, 255 });

    const int cx = px + 28;
    const int right = px + pw - 28;
    SDL_Color dim = (SDL_Color){ 130, 130, 145, 255 };
    SDL_Color value_color = (SDL_Color){ 245, 245, 250, 255 };

    if (a->settings_section == 0) {
        static const char *const labels[4] = { "MASTER VOLUME", "MUSIC", "SFX", "VOICE" };
        static const int channels[4] = { AUDIO_VOL_MASTER, AUDIO_VOL_MUSIC, AUDIO_VOL_SFX,
                                         AUDIO_VOL_VOICE };
        for (int i = 0; i < 4; i++) {
            int y = 300 + i * 62;
            if (i == a->settings_row) {
                fill(r, px + 14, y - 10, pw - 28, 46, (SDL_Color){ 34, 34, 42, 255 });
            }
            draw_text(r, cx, y, 2, labels[i], i == a->settings_row ? COL_TEXT : dim);
            int percent = audio_volume(channels[i]);
            int bar_x = px + 230;
            int bar_w = 170;
            fill(r, bar_x, y + 4, bar_w, 14, (SDL_Color){ 44, 44, 54, 255 });
            fill(r, bar_x, y + 4, bar_w * percent / 100, 14, (SDL_Color){ 235, 235, 245, 255 });
            char text[16];
            snprintf(text, sizeof(text), "%d%%", percent);
            draw_text(r, right - text_width(text, 2), y, 2, text, value_color);
        }
    } else if (a->settings_section == 1) {
        static const char *const labels[3] = { "NOTE SCROLL", "AUDIO OFFSET", "SKIP CUTSCENES" };
        for (int i = 0; i < 3; i++) {
            int y = 300 + i * 62;
            if (i == a->settings_row) {
                fill(r, px + 14, y - 10, pw - 28, 46, (SDL_Color){ 34, 34, 42, 255 });
            }
            draw_text(r, cx, y, 2, labels[i], i == a->settings_row ? COL_TEXT : dim);
            char text[24];
            if (i == 0) {
                snprintf(text, sizeof(text), "%s", a->scroll_side ? "SIDEWAYS" : "DOWN");
            } else if (i == 1) {
                snprintf(text, sizeof(text), "%+d MS", a->audio_offset);
            } else {
                snprintf(text, sizeof(text), "%s", a->skip_cutscenes ? "ON" : "OFF");
            }
            draw_text(r, right - text_width(text, 2), y, 2, text, value_color);
        }
        draw_text(r, cx, 520, 1, "RAISE THE OFFSET IF THE SOUND COMES AFTER THE NOTES.", dim);
    } else if (a->settings_section == 2) {
        static const char *const labels[5] = { "LANE 1", "LANE 2", "LANE 3", "LANE 4", "PAUSE" };
        for (int i = 0; i < 5; i++) {
            int y = 292 + i * 58;
            if (i == a->settings_row) {
                fill(r, px + 14, y - 10, pw - 28, 44, (SDL_Color){ 34, 34, 42, 255 });
            }
            draw_text(r, cx, y, 2, labels[i], i == a->settings_row ? COL_TEXT : dim);
            const char *text;
            value_color = (SDL_Color){ 245, 245, 250, 255 };
            if (a->binding == i) {
                text = "PRESS A BUTTON";
                value_color = COL_ORANGE;
            } else {
                text = button_name(i < 4 ? a->bind_lane[i] : a->bind_pause);
                value_color = (SDL_Color){ 245, 245, 250, 255 };
            }
            draw_text(r, right - text_width(text, 2), y, 2, text, value_color);
        }
        draw_text(r, cx, 590, 1, "A STARTS A REBIND. IT SAVES IMMEDIATELY.", dim);
    } else if (a->settings_section == 3) {
        static const char *const labels[5] = { "SKIP TO ENDING", "BOTPLAY", "STREAMER MODE",
                                               "LOGGING", "UNLOCK ALL" };
        static const char *const levels[3] = { "OFF", "ON", "DEBUG" };
        for (int i = 0; i < 5; i++) {
            int y = 292 + i * 56;
            if (i == a->settings_row) {
                fill(r, px + 14, y - 10, pw - 28, 44, (SDL_Color){ 34, 34, 42, 255 });
            }
            draw_text(r, cx, y, 2, labels[i], i == a->settings_row ? COL_TEXT : dim);
            char text[64];
            if (i == 0) {
                snprintf(text, sizeof(text), "%s", a->skip_ending ? "ON" : "OFF");
            } else if (i == 1) {
                snprintf(text, sizeof(text), "%s", a->botplay ? "ON" : "OFF");
            } else if (i == 2) {
                snprintf(text, sizeof(text), "%s", a->streamer_mode ? "ON" : "OFF");
            } else if (i == 3) {
                snprintf(text, sizeof(text), "%s", levels[a->log_level < 0 ? 0 : (a->log_level > 2 ? 2 : a->log_level)]);
            } else {
                snprintf(text, sizeof(text), "%d LEVELS", a->install.level_count);
            }
            draw_text(r, right - text_width(text, 2), y, 2, text, value_color);
        }
        draw_text(r, cx, 590, 1, "DEV CHANGES SAVE IMMEDIATELY. DEBUG LOGS EVERY FRAME.", dim);
    } else {
        draw_text_centered(r, px + pw / 2, 390, 3, "COMING SOON :3", (SDL_Color){ 170, 170, 185, 255 });
    }

    draw_text_centered(r, px + pw / 2, py + ph - 46, 1,
                      "L/R SECTION   D-PAD ROW   LEFT/RIGHT CHANGE   A CONFIRM   B BACK", dim);
    draw_text_centered(r, px + pw / 2, py + ph - 26, 1, "SAVED TO sdmc:/switch/beatbanger-nx.txt", dim);

    char footer[80];
    snprintf(footer, sizeof(footer), "beatbanger-nx %s", BB_VERSION);
    draw_text(r, SCREEN_W - 40 - text_width(footer, 1), SCREEN_H - 34, 1, footer,
              (SDL_Color){ 105, 105, 120, 255 });
}

static void draw_error(app *a)
{
    SDL_Renderer *r = a->renderer;
    fill(r, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 18, 8, 10, 255 });
    draw_text(r, 60, 50, 4, "BEAT BANGER NX", COL_TEXT);
    draw_text(r, 60, 100, 2, "STARTUP CHECK FAILED", COL_BAD);

    int y = 150;
    char line[160];
    const char *cursor = a->error;
    while (*cursor && y < SCREEN_H - 60) {
        size_t len = 0;
        while (cursor[len] && cursor[len] != '\n' && len + 1 < sizeof(line)) {
            len++;
        }
        memcpy(line, cursor, len);
        line[len] = '\0';
        draw_text(r, 60, y, 1, line, (SDL_Color){ 220, 220, 230, 255 });
        y += 16;
        cursor += len;
        if (*cursor == '\n') {
            y += 4;
            cursor++;
        }
    }
    draw_text(r, 60, SCREEN_H - 40, 2, "X RESCAN    + QUIT", COL_DIM);
}

/* ------------------------------------------------------------------ input */

static void poll_pad(app *a)
{
    SDL_GameControllerUpdate();
    a->pad_prev = a->pad_now;
    memset(&a->pad_now, 0, sizeof(a->pad_now));

    static int enumerated = 0;
    if (!enumerated) {
        enumerated = 1;
        int joysticks = SDL_NumJoysticks();
        blog("joysticks=%d", joysticks);
        for (int i = 0; i < joysticks; i++) {
            blog("  joy %d: '%s' controller=%d", i, SDL_JoystickNameForIndex(i),
                 SDL_IsGameController(i));
        }
    }

    if (!a->pad) {
        for (int i = 0; i < SDL_NumJoysticks(); i++) {
            if (SDL_IsGameController(i)) {
                a->pad = SDL_GameControllerOpen(i);
                if (a->pad) {
                    blog("controller opened: %s", SDL_GameControllerName(a->pad));
                }
                break;
            }
        }
    }
    if (a->pad) {
        for (int i = 0; i < SDL_CONTROLLER_BUTTON_MAX; i++) {
            a->pad_now.raw[i] = SDL_GameControllerGetButton(a->pad, (SDL_GameControllerButton)i);
        }
        a->pad_now.up |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_UP);
        a->pad_now.down |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        a->pad_now.left |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
        a->pad_now.right |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        a->pad_now.a |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_A);
        a->pad_now.b |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_B);
        a->pad_now.x |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_X);
        a->pad_now.y |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_Y);
        a->pad_now.l |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
        a->pad_now.r |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);

        /* Play lanes use the saved bindings (B, A, Y, X by default), left to
         * right. The D-pad always mirrors the physical face-button positions:
         * down, right, left, up. */
        a->pad_now.lane[0] |= SDL_GameControllerGetButton(a->pad, (SDL_GameControllerButton)a->bind_lane[0]) |
                              SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        a->pad_now.lane[1] |= SDL_GameControllerGetButton(a->pad, (SDL_GameControllerButton)a->bind_lane[1]) |
                              SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        a->pad_now.lane[2] |= SDL_GameControllerGetButton(a->pad, (SDL_GameControllerButton)a->bind_lane[2]) |
                              SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
        a->pad_now.lane[3] |= SDL_GameControllerGetButton(a->pad, (SDL_GameControllerButton)a->bind_lane[3]) |
                              SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_UP);
        a->pad_now.plus |= SDL_GameControllerGetButton(a->pad, (SDL_GameControllerButton)a->bind_pause);
    }

    if ((a->pad_now.up | a->pad_now.down | a->pad_now.left | a->pad_now.right | a->pad_now.a | a->pad_now.b |
         a->pad_now.x | a->pad_now.y | a->pad_now.plus | a->pad_now.l | a->pad_now.r) &&
        memcmp(&a->pad_now, &a->pad_prev, sizeof(a->pad_now)) != 0) {
        blog("pad: up=%d down=%d left=%d right=%d a=%d b=%d x=%d y=%d plus=%d l=%d r=%d", a->pad_now.up,
             a->pad_now.down, a->pad_now.left, a->pad_now.right, a->pad_now.a, a->pad_now.b, a->pad_now.x,
             a->pad_now.y, a->pad_now.plus, a->pad_now.l, a->pad_now.r);
    }

    const Uint8 *keys = SDL_GetKeyboardState(NULL);
    if (keys) {
        a->pad_now.up |= keys[SDL_SCANCODE_UP];
        a->pad_now.down |= keys[SDL_SCANCODE_DOWN];
        a->pad_now.left |= keys[SDL_SCANCODE_LEFT];
        a->pad_now.right |= keys[SDL_SCANCODE_RIGHT];
        a->pad_now.a |= keys[SDL_SCANCODE_RETURN] || keys[SDL_SCANCODE_SPACE];
        a->pad_now.b |= keys[SDL_SCANCODE_ESCAPE];
        a->pad_now.x |= keys[SDL_SCANCODE_TAB];
        a->pad_now.y |= keys[SDL_SCANCODE_Y];
        a->pad_now.plus |= keys[SDL_SCANCODE_Q];
        a->pad_now.lane[0] |= keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_Z];
        a->pad_now.lane[1] |= keys[SDL_SCANCODE_UP] || keys[SDL_SCANCODE_X];
        a->pad_now.lane[2] |= keys[SDL_SCANCODE_DOWN] || keys[SDL_SCANCODE_D];
        a->pad_now.lane[3] |= keys[SDL_SCANCODE_RIGHT] || keys[SDL_SCANCODE_C];
    }
}

static int pressed(int now, int before)
{
    return now && !before;
}

/* ------------------------------------------------------------------- main */

int main(int argc, char **argv)
{
    app a;
    memset(&a, 0, sizeof(a));
    for (int i = 0; i < 3; i++) {
        a.portrait_index[i] = -1;
    }
    for (int i = 0; i < 4; i++) {
        a.chart_icon_level[i] = -1;
    }
    a.chartset_level = -1;
    a.miss_lane = -1;
    a.hit_lane = -1;
    a.binding = -1;
    a.ach_toast_index = -1;
    a.master_volume = 100;
    a.music_volume = 100;
    a.sfx_volume = 100;
    a.voice_volume = 100;
    a.bind_lane[0] = SDL_CONTROLLER_BUTTON_B;
    a.bind_lane[1] = SDL_CONTROLLER_BUTTON_A;
    a.bind_lane[2] = SDL_CONTROLLER_BUTTON_Y;
    a.bind_lane[3] = SDL_CONTROLLER_BUTTON_X;
    a.bind_pause = SDL_CONTROLLER_BUTTON_START;
    a.unlocked_levels = 1; /* only the first Cathy is open on a fresh save */
    a.note_speed = 100;
    a.log_level = 1;

    log_open();
    settings_load(&a);
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0) {
        blog("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }
    a.window = SDL_CreateWindow("Beat Banger NX", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, SCREEN_W,
                                SCREEN_H, SDL_WINDOW_SHOWN);
    if (!a.window) {
        blog("SDL_CreateWindow failed: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    a.renderer = SDL_CreateRenderer(a.window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!a.renderer) {
        blog("accelerated renderer failed: %s", SDL_GetError());
        a.renderer = SDL_CreateRenderer(a.window, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!a.renderer) {
        blog("SDL_CreateRenderer failed: %s", SDL_GetError());
        SDL_DestroyWindow(a.window);
        SDL_Quit();
        return 1;
    }
    blog("video ok: %s", SDL_GetCurrentVideoDriver());
    if (bb_text_init(a.renderer) != 0) {
        blog("text: font failed to load, bitmap fallback in use");
    } else {
        blog("text: Roboto Bold ready");
    }
    if ((IMG_Init(IMG_INIT_PNG) & IMG_INIT_PNG) == 0) {
        blog("SDL_image png init failed: %s", IMG_GetError());
    }
    SDL_RenderSetLogicalSize(a.renderer, SCREEN_W, SCREEN_H);

    bb_arena_init(&a.arena, 16u << 20);
    bb_arena_init(&a.play_arena, 32u << 20);
    if (!a.arena.base || !a.play_arena.base) {
        set_error(&a, "OUT OF MEMORY");
    } else {
        Result rc = mount_sd();
        blog("mount result=0x%08x", rc);
        scan_install(&a, 1);
        blog("after scan: view=%d err='%s' levels=%d", (int)a.view, a.error, a.install.level_count);
        if (a.view == VIEW_ERROR && R_FAILED(rc)) {
            snprintf(a.error, sizeof(a.error),
                     "SD CARD NOT READABLE\n"
                     "sdmc:/ COULD NOT BE MOUNTED (0x%08X)\n\n"
                     "THIS BUILD NEEDS A REAL SD CARD MOUNT.\n"
                     "SEE sdmc:/switch/beatbanger-nx.log",
                     rc);
            a.view = VIEW_ERROR;
        }
    }

    if (a.view == VIEW_MENU) {
        FILE *probe = fopen("sdmc:/switch/beatbanger-nx.selftest", "rb");
        if (probe) {
            char wanted[64] = { 0 };
            if (fgets(wanted, sizeof(wanted), probe)) {
                size_t len = strlen(wanted);
                while (len > 0 && (wanted[len - 1] == '\n' || wanted[len - 1] == '\r')) {
                    wanted[--len] = '\0';
                }
            }
            fclose(probe);
            a.selftest = 1;
            blog("selftest on%s%s", wanted[0] ? " level=" : "", wanted);
            if (wanted[0]) {
                for (int i = 0; i < a.install.level_count; i++) {
                    if (strcmp(a.install.levels[i].id, wanted) == 0) {
                        a.level_index = i;
                        break;
                    }
                }
            }
            if (a.install.level_count > 0) {
                start_level(&a, 0);
            }
        }
    }

    if (a.view == VIEW_MENU && !a.selftest) {
        load_menu_music(&a);
    }

    if (a.view == VIEW_MENU) {
        a.view = VIEW_TITLE;
        resume_menu_music(&a);
    }

    int running = 1;
    while (running) {
        double frame_started = now_seconds();
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) {
                running = 0;
            }
        }
        poll_pad(&a);

        /* In play, + is pause/resume; everywhere else it is the quit button. */
        if (pressed(a.pad_now.plus, a.pad_prev.plus) && a.view != VIEW_PLAY && a.view != VIEW_OPTIONS) {
            running = 0;
        }

        switch (a.view) {
        case VIEW_ERROR:
            if (pressed(a.pad_now.x, a.pad_prev.x)) {
                scan_install(&a, 1);
            }
            if (a.view == VIEW_ERROR) {
                draw_error(&a);
            }
            break;

        case VIEW_TITLE:
            if (pressed(a.pad_now.up, a.pad_prev.up) && a.menu_index > 0) {
                a.menu_index--;
                audio_sfx_play(BB_SFX_MOVE);
            }
            if (pressed(a.pad_now.down, a.pad_prev.down) && a.menu_index + 1 < MENU_ITEM_COUNT) {
                a.menu_index++;
                audio_sfx_play(BB_SFX_MOVE);
            }
            if (pressed(a.pad_now.a, a.pad_prev.a) && MENU_ITEMS[a.menu_index].enabled) {
                audio_sfx_play(BB_SFX_CONFIRM);
                if (a.menu_index == 0) {
                    a.chart_index = 0;
                    a.view = VIEW_MENU;
                } else if (a.menu_index == 1) {
                    a.settings_section = 0;
                    a.settings_row = 0;
                    a.binding = -1;
                    a.options_from_pause = 0;
                    a.view = VIEW_OPTIONS;
                } else if (a.menu_index == 2) {
                    a.mod_index = 0;
                    a.view = VIEW_MODS;
                } else if (a.menu_index == 5) {
                    a.ach_index = 0;
                    a.view = VIEW_ACHIEVEMENTS;
                } else if (a.menu_index == MENU_ITEM_COUNT - 1) {
                    running = 0;
                }
            }
            if (a.view == VIEW_TITLE) {
                draw_title(&a);
            }
            break;

        case VIEW_MODS: {
            int count = mod_level_count(&a);
            if (count > 0) {
                if (pressed(a.pad_now.up, a.pad_prev.up) && a.mod_index > 0) {
                    a.mod_index--;
                    audio_sfx_play(BB_SFX_MOVE);
                }
                if (pressed(a.pad_now.down, a.pad_prev.down) && a.mod_index + 1 < count) {
                    a.mod_index++;
                    audio_sfx_play(BB_SFX_MOVE);
                }
                if (pressed(a.pad_now.a, a.pad_prev.a)) {
                    int index = mod_level_at(&a, a.mod_index);
                    if (index >= 0) {
                        audio_sfx_play(BB_SFX_CONFIRM);
                        a.level_index = index;
                        a.chart_index = 0;
                        a.view = VIEW_DIFFICULTY;
                    }
                }
            }
            if (pressed(a.pad_now.b, a.pad_prev.b)) {
                a.view = VIEW_TITLE;
                audio_sfx_play(BB_SFX_MOVE);
            }
            if (a.view == VIEW_MODS) {
                draw_mods(&a);
            }
            break;
        }

        case VIEW_EXTRAS:
            if (pressed(a.pad_now.up, a.pad_prev.up) && a.extras_index > 0) {
                a.extras_index--;
                audio_sfx_play(BB_SFX_MOVE);
            }
            if (pressed(a.pad_now.down, a.pad_prev.down) && a.extras_index + 1 < 2) {
                a.extras_index++;
                audio_sfx_play(BB_SFX_MOVE);
            }
            if (pressed(a.pad_now.a, a.pad_prev.a)) {
                audio_sfx_play(BB_SFX_CONFIRM);
                if (a.extras_index == 0) {
                    a.gallery_index = 0;
                    a.view = VIEW_GALLERY;
                    gallery_mark(&a);
                } else {
                    a.settings_section = 4;
                    a.settings_row = 0;
                    a.binding = -1;
                    a.options_from_pause = 2;
                    a.view = VIEW_OPTIONS;
                }
            }
            if (pressed(a.pad_now.b, a.pad_prev.b)) {
                audio_sfx_play(BB_SFX_MOVE);
                a.view = VIEW_TITLE;
            }
            if (a.view == VIEW_EXTRAS) {
                draw_extras(&a);
            }
            break;

        case VIEW_GALLERY:
            if (pressed(a.pad_now.left, a.pad_prev.left) && a.gallery_index > 0) {
                a.gallery_index--;
                gallery_mark(&a);
                audio_sfx_play(BB_SFX_MOVE);
            }
            if (pressed(a.pad_now.right, a.pad_prev.right) &&
                a.gallery_index + 1 < a.install.level_count) {
                a.gallery_index++;
                gallery_mark(&a);
                audio_sfx_play(BB_SFX_MOVE);
            }
            if (pressed(a.pad_now.b, a.pad_prev.b)) {
                audio_sfx_play(BB_SFX_MOVE);
                a.view = VIEW_EXTRAS;
            }
            if (a.view == VIEW_GALLERY) {
                draw_gallery(&a);
            }
            break;

        case VIEW_SHOP: {
            if (pressed(a.pad_now.up, a.pad_prev.up) && a.shop_index > 0) {
                a.shop_index--;
                audio_sfx_play(BB_SFX_MOVE);
            }
            if (pressed(a.pad_now.down, a.pad_prev.down) && a.shop_index + 1 < SHOP_COUNT) {
                a.shop_index++;
                audio_sfx_play(BB_SFX_MOVE);
            }
            if (pressed(a.pad_now.a, a.pad_prev.a)) {
                const shop_entry *item = &SHOP[a.shop_index];
                if (!(a.owned & item->bit) && g_exp >= item->price) {
                    g_exp -= item->price;
                    a.owned |= item->bit;
                    if (item->bit == 1u) {
                        a.toys |= 1;
                    }
                    settings_save(&a);
                    audio_sfx_play(BB_SFX_CONFIRM);
                    blog("shop: bought %s for %d exp", item->name, item->price);
                }
            }
            if (pressed(a.pad_now.b, a.pad_prev.b)) {
                audio_sfx_play(BB_SFX_MOVE);
                a.view = VIEW_TITLE;
            }
            if (a.view == VIEW_SHOP) {
                draw_shop(&a);
            }
            break;
        }

        case VIEW_ACHIEVEMENTS:
            if (pressed(a.pad_now.up, a.pad_prev.up) && a.ach_index > 0) {
                a.ach_index--;
                audio_sfx_play(BB_SFX_MOVE);
            }
            if (pressed(a.pad_now.down, a.pad_prev.down) && a.ach_index + 1 < ACHIEVEMENT_COUNT) {
                a.ach_index++;
                audio_sfx_play(BB_SFX_MOVE);
            }
            if (pressed(a.pad_now.b, a.pad_prev.b)) {
                audio_sfx_play(BB_SFX_MOVE);
                a.view = VIEW_TITLE;
            }
            if (a.view == VIEW_ACHIEVEMENTS) {
                draw_achievements(&a);
            }
            break;

        case VIEW_OPTIONS: {
            if (a.binding >= 0) {
                /* Rebinding: the next newly pressed controller button wins and
                 * is written to the settings file. */
                int chosen = -1;
                for (int i = 0; i < SDL_CONTROLLER_BUTTON_MAX; i++) {
                    if (a.pad_now.raw[i] && !a.pad_prev.raw[i]) {
                        chosen = i;
                        break;
                    }
                }
                if (chosen >= 0) {
                    if (a.binding < 4) {
                        a.bind_lane[a.binding] = chosen;
                    } else {
                        a.bind_pause = chosen;
                    }
                    blog("settings: bound row %d to button %d (%s)", a.binding, chosen, button_name(chosen));
                    a.binding = -1;
                    settings_save(&a);
                }
            } else {
                int changed = 0;
                if (pressed(a.pad_now.l, a.pad_prev.l)) {
                    a.settings_section = (a.settings_section + SETTINGS_SECTION_COUNT - 1) %
                                         SETTINGS_SECTION_COUNT;
                    a.settings_row = 0;
                }
                if (pressed(a.pad_now.r, a.pad_prev.r)) {
                    a.settings_section = (a.settings_section + 1) % SETTINGS_SECTION_COUNT;
                    a.settings_row = 0;
                }
                int rows = settings_rows(a.settings_section);
                if (rows > 0) {
                    if (pressed(a.pad_now.up, a.pad_prev.up)) {
                        a.settings_row = (a.settings_row + rows - 1) % rows;
                    }
                    if (pressed(a.pad_now.down, a.pad_prev.down)) {
                        a.settings_row = (a.settings_row + 1) % rows;
                    }
                }
                if (a.settings_section == 0) {
                    if (pressed(a.pad_now.left, a.pad_prev.left)) {
                        settings_adjust_volume(&a, -5);
                    }
                    if (pressed(a.pad_now.right, a.pad_prev.right)) {
                        settings_adjust_volume(&a, 5);
                    }
                    if (pressed(a.pad_now.a, a.pad_prev.a)) {
                        settings_adjust_volume(&a, 5);
                    }
                } else if (a.settings_section == 1) {
                    int left = pressed(a.pad_now.left, a.pad_prev.left);
                    int right = pressed(a.pad_now.right, a.pad_prev.right);
                    int toggle = left || right || pressed(a.pad_now.a, a.pad_prev.a);
                    if (a.settings_row == 1) {
                        /* Calibration: 10 ms per press, A resets. */
                        if (left) {
                            a.audio_offset -= 10;
                        } else if (right) {
                            a.audio_offset += 10;
                        } else if (pressed(a.pad_now.a, a.pad_prev.a)) {
                            a.audio_offset = 0;
                        }
                        if (a.audio_offset < -300) {
                            a.audio_offset = -300;
                        }
                        if (a.audio_offset > 300) {
                            a.audio_offset = 300;
                        }
                        changed = 1;
                    } else if (toggle) {
                        if (a.settings_row == 0) {
                            a.scroll_side = !a.scroll_side;
                        } else {
                            a.skip_cutscenes = !a.skip_cutscenes;
                        }
                        changed = 1;
                    }
                } else if (a.settings_section == 3) {
                    int left = pressed(a.pad_now.left, a.pad_prev.left);
                    int right = pressed(a.pad_now.right, a.pad_prev.right);
                    int confirm = pressed(a.pad_now.a, a.pad_prev.a);
                    if (a.settings_row == 0) {
                        if (left || right || confirm) {
                            a.skip_ending = !a.skip_ending;
                            changed = 1;
                        }
                    } else if (a.settings_row == 1) {
                        if (left || right || confirm) {
                            a.botplay = !a.botplay;
                            changed = 1;
                        }
                    } else if (a.settings_row == 2) {
                        if (left || right || confirm) {
                            a.streamer_mode = !a.streamer_mode;
                            changed = 1;
                        }
                    } else if (a.settings_row == 3) {
                        if (left) {
                            a.log_level = (a.log_level + 2) % 3;
                        } else if (right || confirm) {
                            a.log_level = (a.log_level + 1) % 3;
                        }
                        g_log_level = a.log_level;
                        changed = 1;
                        blog("logging level set to %d", a.log_level);
                    } else if (confirm && a.unlocked_levels < a.install.level_count) {
                        a.unlocked_levels = a.install.level_count;
                        changed = 1;
                        blog("unlock: dev opened all %d levels", a.unlocked_levels);
                    }
                } else if (a.settings_section == 2) {
                    if (pressed(a.pad_now.a, a.pad_prev.a)) {
                        a.binding = a.settings_row;
                    }
                }
                if (changed) {
                    settings_save(&a);
                    blog("settings: saved from overlay");
                }
                if (pressed(a.pad_now.b, a.pad_prev.b)) {
                    a.binding = -1;
                    if (a.options_from_pause == 2) {
                        a.view = VIEW_EXTRAS;
                    } else if (a.options_from_pause == 1) {
                        a.view = VIEW_PLAY;
                    } else {
                        a.view = VIEW_TITLE;
                    }
                    a.options_from_pause = 0;
                }
            }
            if (a.view == VIEW_OPTIONS) {
                draw_options(&a);
            }
            break;
        }

        case VIEW_MENU: {
            int vol_start = a.volume_start[a.volume_index];
            int vol_end = vol_start + a.volume_levels[a.volume_index];
            if (pressed(a.pad_now.up, a.pad_prev.up) && a.level_index > vol_start) {
                a.level_index--;
            }
            if (pressed(a.pad_now.down, a.pad_prev.down) && a.level_index + 1 < vol_end) {
                a.level_index++;
            }
            /* Left/right step through the section and then hand over to the
             * next/previous section, so Vol 1's last card leads into Vol 2. */
            if (pressed(a.pad_now.left, a.pad_prev.left)) {
                if (a.level_index > vol_start) {
                    a.level_index--;
                } else if (a.volume_index > 0) {
                    a.volume_index--;
                    a.level_index = a.volume_start[a.volume_index] + a.volume_levels[a.volume_index] - 1;
                    a.menu_offset = a.volume_start[a.volume_index];
                }
            }
            if (pressed(a.pad_now.right, a.pad_prev.right)) {
                if (a.level_index + 1 < vol_end) {
                    a.level_index++;
                } else if (a.volume_index + 1 < a.volume_count) {
                    a.volume_index++;
                    a.level_index = a.volume_start[a.volume_index];
                    a.menu_offset = a.level_index;
                }
            }
            if (pressed(a.pad_now.l, a.pad_prev.l) && a.volume_index > 0) {
                a.volume_index--;
                a.level_index = a.volume_start[a.volume_index];
                a.menu_offset = a.level_index;
            }
            if (pressed(a.pad_now.r, a.pad_prev.r) && a.volume_index + 1 < a.volume_count) {
                a.volume_index++;
                a.level_index = a.volume_start[a.volume_index];
                a.menu_offset = a.level_index;
            }
            if (pressed(a.pad_now.x, a.pad_prev.x)) {
                scan_install(&a, 1);
            }
            if (pressed(a.pad_now.b, a.pad_prev.b)) {
                a.view = VIEW_TITLE;
            }
            if (pressed(a.pad_now.up, a.pad_prev.up) || pressed(a.pad_now.down, a.pad_prev.down) ||
                pressed(a.pad_now.left, a.pad_prev.left) || pressed(a.pad_now.right, a.pad_prev.right) ||
                pressed(a.pad_now.l, a.pad_prev.l) || pressed(a.pad_now.r, a.pad_prev.r)) {
                audio_sfx_play(BB_SFX_MOVE);
            }
            if (pressed(a.pad_now.a, a.pad_prev.a) && a.volume_levels[a.volume_index] > 0) {
                const bb_level *level = &a.install.levels[a.level_index];
                if (!level->coming_soon && a.unlock_rank[a.level_index] < a.unlocked_levels) {
                    audio_sfx_play(BB_SFX_CONFIRM);
                    a.chart_index = 0;
                    a.view = VIEW_DIFFICULTY;
                }
            }
            if (a.view == VIEW_MENU) {
                draw_menu(&a);
            }
            break;
        }

        case VIEW_DIFFICULTY: {
            const bb_level *level = current_level(&a);
            char names[4][48];
            int charts = split_chart_names(level, names, 4);
            if (charts < 1) {
                charts = 1;
            }
            if (pressed(a.pad_now.up, a.pad_prev.up) && a.chart_index > 0) {
                a.chart_index--;
            }
            if (pressed(a.pad_now.down, a.pad_prev.down) && a.chart_index + 1 < charts) {
                a.chart_index++;
            }
            if (pressed(a.pad_now.left, a.pad_prev.left) && a.chart_index > 0) {
                a.chart_index--;
            }
            if (pressed(a.pad_now.right, a.pad_prev.right) && a.chart_index + 1 < charts) {
                a.chart_index++;
            }
            if (pressed(a.pad_now.up, a.pad_prev.up) || pressed(a.pad_now.down, a.pad_prev.down) ||
                pressed(a.pad_now.left, a.pad_prev.left) || pressed(a.pad_now.right, a.pad_prev.right)) {
                audio_sfx_play(BB_SFX_MOVE);
            }
            if (pressed(a.pad_now.l, a.pad_prev.l) || pressed(a.pad_now.r, a.pad_prev.r)) {
                audio_sfx_play(BB_SFX_MOVE);
                a.settings_row = 0;
                a.view = VIEW_MODIFIERS;
            }
            if (pressed(a.pad_now.b, a.pad_prev.b)) {
                a.view = level_is_mod(level) ? VIEW_MODS : VIEW_MENU;
            }
            if (pressed(a.pad_now.a, a.pad_prev.a)) {
                audio_sfx_play(BB_SFX_CONFIRM);
                if (!start_cutscene(&a, 0)) {
                    begin_splash(&a);
                }
            }
            if (a.view == VIEW_DIFFICULTY) {
                draw_difficulty(&a);
            }
            break;
        }

        case VIEW_MODIFIERS: {
            if (pressed(a.pad_now.up, a.pad_prev.up) && a.settings_row > 0) {
                a.settings_row--;
                audio_sfx_play(BB_SFX_MOVE);
            }
            if (pressed(a.pad_now.down, a.pad_prev.down) && a.settings_row < 2) {
                a.settings_row++;
                audio_sfx_play(BB_SFX_MOVE);
            }
            int changed = 0;
            if (a.settings_row == 0) {
                if (pressed(a.pad_now.left, a.pad_prev.left)) {
                    a.note_speed -= 10;
                    changed = 1;
                }
                if (pressed(a.pad_now.right, a.pad_prev.right)) {
                    a.note_speed += 10;
                    changed = 1;
                }
                if (a.note_speed < 50) {
                    a.note_speed = 50;
                }
                if (a.note_speed > 200) {
                    a.note_speed = 200;
                }
            } else if (pressed(a.pad_now.left, a.pad_prev.left) ||
                       pressed(a.pad_now.right, a.pad_prev.right) ||
                       pressed(a.pad_now.a, a.pad_prev.a)) {
                if (a.settings_row == 1) {
                    a.no_hud = !a.no_hud;
                } else {
                    a.no_beatbar = !a.no_beatbar;
                }
                changed = 1;
            }
            if (changed) {
                settings_save(&a);
                audio_sfx_play(BB_SFX_MOVE);
            }
            if (pressed(a.pad_now.b, a.pad_prev.b)) {
                audio_sfx_play(BB_SFX_MOVE);
                a.view = VIEW_DIFFICULTY;
            }
            if (a.view == VIEW_MODIFIERS) {
                draw_modifiers(&a);
            }
            break;
        }

        case VIEW_SPLASH: {
            double waited = now_seconds() - a.splash_started;
            if (a.splash_loading) {
                if (a.audio_decoding) {
                    int loaded = audio_load_poll();
                    if (loaded != 0) {
                        a.audio_decoding = 0;
                        a.audio_loaded = loaded > 0;
                        a.audio_pending = loaded > 0;
                        blog(loaded > 0 ? "audio: decoded during the splash"
                                        : "audio: background decode failed");
                    }
                }
                double song = a.audio_decoding ? 0.0 : 1.0;
                double sheet = 1.0;
                if (a.sprites.loaded) {
                    sheet = a.sprites.job.ready ? 1.0 : 0.0;
                }
                double voice = (a.voice_ready || a.voice_clip_count == 0) ? 1.0 : 0.0;
                a.load_progress = (float)(0.5 * song + 0.25 * sheet + 0.25 * voice);

                /* Do not wait on a bad sheet forever: after 2.5 s the splash
                 * can hand over to the animation anyway. */
                int ready = !a.audio_decoding && (sheet >= 1.0 || waited > 2.5) && voice >= 1.0;
                if (ready) {
                    a.load_ready = 1;
                    a.load_progress = 1.0f;
                }
                if ((ready && (waited >= 1.2 || pressed(a.pad_now.a, a.pad_prev.a))) ||
                    waited > 8.0) {
                    const bb_level *level = current_level(&a);
                    double audio_off = (double)a.audio_offset / 1000.0;
                    a.song_started = now_seconds();
                    a.lead_in = a.pending_skip ? 0.0 : LEAD_IN_SEC;
                    a.lead_in_at = a.song_started + a.lead_in;
                    if (a.pending_skip) {
                        a.skip_started = a.song_started;
                        a.song_time = a.skip_start_time -
                                      (level ? level->song_offset : 0.0) - audio_off;
                    } else {
                        a.skip_started = -1.0;
                        a.song_time = -(level ? level->song_offset : 0.0) - a.lead_in - audio_off;
                    }
                    a.load_progress = 1.0f;
                    a.splash_loading = 0;
                    a.seen_scene_transitions = a.sprites.transitions;
                    a.view = VIEW_PLAY;
                    blog("splash: level ready in %.1fs", waited);
                }
            } else if (pressed(a.pad_now.a, a.pad_prev.a) || waited > 1.2) {
                /* No load was queued (missing level): use the old path. */
                start_level(&a, 0);
            }
            if (a.view == VIEW_SPLASH) {
                draw_splash(&a);
            }
            break;
        }

        case VIEW_CUTSCENE: {
            if (pressed(a.pad_now.b, a.pad_prev.b)) {
                finish_cutscene(&a);
                break;
            }
            /* Panels never time out: A is the only way forward, as in the
             * retail cutscene player. */
            if (pressed(a.pad_now.a, a.pad_prev.a)) {
                if (a.cutscene.index + 1 < a.cutscene.count) {
                    blog("cutscene: A advance %d/%d -> %d", a.cutscene.index + 1, a.cutscene.count,
                         a.cutscene.index + 2);
                    bb_cutscene_show(&a.cutscene, a.renderer, a.cutscene.index + 1);
                } else {
                    blog("cutscene: A on last panel, leaving");
                    finish_cutscene(&a);
                }
            }
            if (a.view == VIEW_CUTSCENE) {
                bb_cutscene_draw(&a.cutscene, a.renderer, SCREEN_W, SCREEN_H);
            }
            break;
        }

        case VIEW_PLAY: {
            const bb_level *level = current_level(&a);
            if (pressed(a.pad_now.plus, a.pad_prev.plus)) {
                if (!a.paused) {
                    a.paused = 1;
                    a.unpausing = 0;
                    a.pause_index = 0;
                    a.pause_started = now_seconds();
                    audio_pause();
                    blog("paused at %.2f", a.song_time);
                } else if (!a.unpausing) {
                    /* Start the 3-2-1 resume countdown. */
                    a.unpausing = 1;
                    a.unpause_started = now_seconds();
                    blog("resume countdown started at t=%.2f", a.song_time);
                }
            }
            if (a.paused) {
                if (a.unpausing) {
                    double elapsed = now_seconds() - a.unpause_started;
                    int number = 3 - (int)elapsed;
                    if (number <= 0) {
                        /* Countdown done: actually resume. */
                        a.paused = 0;
                        a.unpausing = 0;
                        double paused_for = now_seconds() - a.pause_started;
                        a.song_started += paused_for;
                        a.lead_in_at += paused_for;
                        if (a.ending) {
                            a.ending_at += paused_for;
                        }
                        audio_resume();
                        blog("resumed at %.2f", a.song_time);
                    } else if (pressed(a.pad_now.b, a.pad_prev.b)) {
                        /* Cancel the countdown, back to normal paused state. */
                        a.unpausing = 0;
                        blog("resume countdown cancelled");
                    }
                } else {
                    if (pressed(a.pad_now.up, a.pad_prev.up) && a.pause_index > 0) {
                        a.pause_index--;
                    }
                    if (pressed(a.pad_now.down, a.pad_prev.down) &&
                        a.pause_index + 1 < PAUSE_ITEM_COUNT) {
                        a.pause_index++;
                    }
                    if (pressed(a.pad_now.up, a.pad_prev.up) || pressed(a.pad_now.down, a.pad_prev.down)) {
                        audio_sfx_play(BB_SFX_MOVE);
                    }
                    /* B backs out the same way RESUME does; the list owns the
                     * navigation now that LEVEL SELECT is a row. */
                    int confirm = pressed(a.pad_now.a, a.pad_prev.a);
                    if (pressed(a.pad_now.b, a.pad_prev.b)) {
                        a.pause_index = 0;
                        confirm = 1;
                    }
                    if (confirm) {
                        switch (a.pause_index) {
                        case 0:
                            a.unpausing = 1;
                            a.unpause_started = now_seconds();
                            blog("resume countdown started at t=%.2f", a.song_time);
                            break;
                        case 1:
                            blog("restart %s at t=%.2f", level ? level->id : "?", a.song_time);
                            abandon_run(&a, VIEW_PLAY);
                            start_level(&a, 0);
                            break;
                        case 2:
                            a.options_from_pause = 1;
                            a.settings_section = 0;
                            a.settings_row = 0;
                            a.binding = -1;
                            a.view = VIEW_OPTIONS;
                            blog("options from pause");
                            break;
                        case 3:
                            blog("level select from pause");
                            abandon_run(&a, VIEW_MENU);
                            break;
                        default:
                            blog("exit to main menu from pause");
                            abandon_run(&a, VIEW_TITLE);
                            break;
                        }
                    }
                }
            } else {
                if (a.ending) {
                    /* The chart is finished, so the clock no longer follows
                     * the chart audio: it follows wall time while the final
                     * artwork plays out, and the song is stopped at its own
                     * end so it cannot loop under the ending. */
                    a.song_time = a.ending_song + (now_seconds() - a.ending_at);
                    if (a.audio_loaded && audio_length() > 0.0 &&
                        audio_position() >= audio_length() - 0.05) {
                        audio_stop();
                        a.audio_loaded = 0;
                        blog("ending: song ended at %.2f", a.song_time);
                    }
                } else {
                    if (a.audio_decoding) {
                        int loaded = audio_load_poll();
                        if (loaded != 0) {
                            a.audio_decoding = 0;
                            a.audio_loaded = loaded > 0;
                            a.audio_pending = loaded > 0;
                            blog(loaded > 0 ? "audio: decoded in background, lead-in starts"
                                            : "audio: background decode failed");
                        }
                        /* Hold the countdown until the song is ready. */
                        a.song_started = now_seconds();
                        a.lead_in_at = a.song_started + a.lead_in;
                    }
                    double audio_off = (double)a.audio_offset / 1000.0;
                    if (a.skip_started >= 0.0) {
                        a.song_time = a.skip_start_time + (now_seconds() - a.skip_started) -
                                      (level ? level->song_offset : 0.0) - audio_off;
                    } else {
                        double elapsed = now_seconds() - a.song_started;
                        if (a.audio_pending && now_seconds() >= a.lead_in_at) {
                            /* Padding is over: start the song and hand the
                             * chart clock over to the audio. */
                            audio_play();
                            a.audio_pending = 0;
                            blog("audio: started after %.1fs lead-in", a.lead_in);
                        }
                        if (a.audio_loaded && !a.audio_pending && elapsed > a.lead_in + 1.5 &&
                            audio_position() <= 0.01) {
                            a.audio_loaded = 0;
                            blog("audio stalled, falling back to the clock");
                        }
                        double clock = (a.audio_loaded && !a.audio_pending) ? audio_position()
                                                                           : elapsed - a.lead_in;
                        a.song_time = clock - (level ? level->song_offset : 0.0) - audio_off;
                    }
                }
                if (a.botplay || a.selftest) {
                    auto_play(&a);
                }
                if (a.selftest && a.song_time >= a.selftest_log) {
                    blog("selftest t=%.1f cursor=%d score=%d combo=%d acc=%.1f", a.song_time, a.cursor,
                         a.state.score, a.state.combo, bb_state_accuracy(&a.state) * 100.0);
                    a.selftest_log = a.song_time + 2.0;
                }
                if (!a.botplay && !a.selftest && a.song_time >= -INPUT_WINDOW) {
                    for (int lane = 0; lane < 4; lane++) {
                        if (pressed(a.pad_now.lane[lane], a.pad_prev.lane[lane])) {
                            try_hit(&a, lane);
                        }
                    }
                }
                update_play(&a);
            }
            if (a.view == VIEW_PLAY) {
                draw_play(&a);
                if (a.paused) {
                    draw_pause(&a);
                }
            }
            break;
        }

        case VIEW_RESULTS:
            if (a.selftest && a.selftest_quit == 0.0) {
                a.selftest_quit = now_seconds() + 6.0;
                blog("selftest results score=%d combo=%d acc=%.1f quit_in=6s", a.state.score, a.state.combo,
                     bb_state_accuracy(&a.state) * 100.0);
            }
            if (a.selftest && a.selftest_quit > 0.0 && now_seconds() > a.selftest_quit) {
                running = 0;
            }
            if (a.state.failed) {
                if (pressed(a.pad_now.a, a.pad_prev.a)) {
                    begin_splash(&a);
                }
                if (pressed(a.pad_now.b, a.pad_prev.b)) {
                    resume_menu_music(&a);
                    a.view = VIEW_MENU;
                }
            } else {
                /* Victory buttons: D-pad picks, A confirms. */
                int move = pressed(a.pad_now.left, a.pad_prev.left) ||
                           pressed(a.pad_now.right, a.pad_prev.right) ||
                           pressed(a.pad_now.up, a.pad_prev.up) ||
                           pressed(a.pad_now.down, a.pad_prev.down);
                if (move) {
                    a.results_index = 1 - a.results_index;
                    audio_sfx_play(BB_SFX_MOVE);
                }
                if (pressed(a.pad_now.a, a.pad_prev.a)) {
                    audio_sfx_play(BB_SFX_CONFIRM);
                    if (a.results_index == 1) {
                        begin_splash(&a);
                    } else if (!start_cutscene(&a, 1)) {
                        /* Cutscenes are off or the level has no post script:
                         * CONTINUE goes straight back to level select. */
                        resume_menu_music(&a);
                        a.view = VIEW_MENU;
                    }
                }
            }
            if (a.view == VIEW_RESULTS) {
                draw_results(&a);
            }
            break;
        }

        draw_achievement_toast(&a);
        SDL_RenderPresent(a.renderer);
        if (a.view == VIEW_PLAY && a.ending && a.ending_video) {
            video_prefetch();
        }
        /* Diagnostic: a frame over 30 ms is a dropped frame at 60 Hz. */
        double frame_ms = (now_seconds() - frame_started) * 1000.0;
        if (frame_ms > 30.0 && a.slow_frames < 200) {
            a.slow_frames++;
            bb_log_debug("slow frame %.1fms view=%d act=%d upload=%d ready=%d", frame_ms, a.view,
                 a.sprites.loop_index, a.sprites.upload.texture != NULL, a.sprites.ready.texture != NULL);
        }
    }

    blog("exit");
    bb_cutscene_free(&a.cutscene);
    bb_sprites_unload(&a.sprites);
    video_close();
    for (int i = 0; i < 3; i++) {
        if (a.portraits[i]) {
            SDL_DestroyTexture(a.portraits[i]);
        }
    }
    for (int i = 0; i < 4; i++) {
        if (a.chart_icons[i]) {
            SDL_DestroyTexture(a.chart_icons[i]);
        }
    }
    if (a.splash_art) {
        SDL_DestroyTexture(a.splash_art);
    }
    voice_join(&a);
    audio_unload();
    if (a.pad) {
        SDL_GameControllerClose(a.pad);
    }
    bb_text_shutdown();
    SDL_DestroyRenderer(a.renderer);
    SDL_DestroyWindow(a.window);
    SDL_Quit();
    bb_arena_destroy(&a.arena);
    bb_arena_destroy(&a.play_arena);
    return 0;
}
