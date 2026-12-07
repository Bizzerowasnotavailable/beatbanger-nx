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
#include "media.h"
#include "playview.h"
#include "sprites.h"
#include "text.h"
#include "video.h"

#include <SDL2/SDL_image.h>

#define SCREEN_W     1280
#define SCREEN_H     720
#define BB_VERSION   "5.8"
#define VISIBLE_SEC  2.2
#define INPUT_WINDOW 0.180
#define ENDING_FPS   8.0
#define ENDING_MIN   2.0
#define PATH_MAX_LEN 768

typedef enum {
    VIEW_ERROR = 0,
    VIEW_MENU,
    VIEW_PLAY,
    VIEW_RESULTS,
    VIEW_TITLE,
    VIEW_DIFFICULTY,
    VIEW_OPTIONS,
    VIEW_SPLASH,
} view_t;

typedef struct {
    int up, down, left, right, a, b, plus, x, y, l, r;
    int lane[4]; /* play lanes: B, A, Y, X (the glyphs on the receptors) */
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
    int miss_lane;
    double miss_at;
    int hit_lane;
    double hit_at;
    int frozen; /* miss state: the loop stops, the art greys, the song muffles */
    double freeze_time;
    int scroll_side; /* bb_scroll_mode for the play view */
    int botplay;     /* OPTIONS: the game scores every note itself */
    int skip_ending; /* OPTIONS: start at the last 4 notes, straight to the climax */
    int menu_index;
    int options_index;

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
    int cursor;
    int result_counted; /* the run's EXP has already been awarded */
    int last_judgement;
    double last_judgement_at;
    int audio_loaded;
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
} app;

/* ------------------------------------------------------------------ log */

/* Boot log on the SD card, so a failed scan can be diagnosed without a
 * debugger: sdmc:/switch/beatbanger-nx.log */
static const char *g_log_path = "sdmc:/switch/beatbanger-nx.log";
static int g_log_ready = 0;

void bb_scan_trace(const char *message);

/* Opened and closed per line on purpose: if the guest dies mid-boot, the last
 * line on the card is the last statement that ran. */
static void blog(const char *fmt, ...)
{
    if (!g_log_ready) {
        return;
    }
    FILE *handle = fopen(g_log_path, "a");
    if (!handle) {
        return;
    }
    fprintf(handle, "[%6u] ", (unsigned)SDL_GetTicks());
    va_list args;
    va_start(args, fmt);
    vfprintf(handle, fmt, args);
    va_end(args);
    fputc('\n', handle);
    fclose(handle);
}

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
 *
 * It is read once at boot and rewritten whenever something changes, so the
 * settings survive a reboot the way the retail options do. */
static void settings_save(const app *a)
{
    FILE *handle = fopen(g_settings_path, "wb");
    if (!handle) {
        blog("settings: cannot write %s", g_settings_path);
        return;
    }
    fprintf(handle, "exp=%d\n", g_exp);
    fprintf(handle, "note_scroll=%d\n", a->scroll_side ? 1 : 0);
    fprintf(handle, "botplay=%d\n", a->botplay ? 1 : 0);
    fprintf(handle, "skip_ending=%d\n", a->skip_ending ? 1 : 0);
    fclose(handle);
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
        if (sscanf(line, "exp=%d", &value) == 1) {
            g_exp = value;
        } else if (sscanf(line, "note_scroll=%d", &value) == 1) {
            a->scroll_side = value != 0;
        } else if (sscanf(line, "botplay=%d", &value) == 1) {
            a->botplay = value != 0;
        } else if (sscanf(line, "skip_ending=%d", &value) == 1) {
            a->skip_ending = value != 0;
        }
    }
    fclose(handle);
    if (g_exp < 0) {
        g_exp = 0;
    }
    blog("settings: exp=%d scroll=%d botplay=%d skip=%d", g_exp, a->scroll_side, a->botplay,
         a->skip_ending);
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
static const SDL_Color COL_GOOD = { 90, 220, 140, 255 };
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
    draw_text_centered(a->renderer, SCREEN_W / 2, SCREEN_H - 100, 2, "LOADING", COL_TEXT);
    draw_text_centered(a->renderer, SCREEN_W / 2, SCREEN_H - 60, 1, level->title, COL_DIM);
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

static void load_menu_music(app *a)
{
    if (a->menu_music_ready) {
        return;
    }
    if (find_menu_music(a) != 0) {
        blog("menu music: none");
        return;
    }
    splash(a, "LOADING MUSIC", "MENU LOOP");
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

static void start_level(app *a)
{
    const bb_level *level = current_level(a);
    if (!level) {
        return;
    }
    bb_arena_reset(&a->play_arena);

    char notes_path[PATH_MAX_LEN];
    snprintf(notes_path, sizeof(notes_path), "%s/%s/config/notes.cfg", level->root, level->dir);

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
    int loops = bb_sprites_load(&a->sprites, &a->play_arena, a->renderer, level_dir);
    blog("sprites: loops=%d camera=%d bg=%d dir=%s", loops, a->sprites.keyframes.camera_count,
         a->sprites.keyframes.background_count, level_dir);
    a->sprite_status[0] = '\0';

    bb_chart *chart = &a->chartset.charts[a->chart_index];
    a->judged = (uint8_t *)bb_alloc(&a->play_arena, (size_t)chart->note_count + 1);
    if (!a->judged) {
        set_error(a, "OUT OF MEMORY WHILE LOADING THE CHART");
        return;
    }

    a->audio_loaded = 0;
    a->paused = 0;
    a->result_counted = 0;
    if (level->song && level->song[0]) {
        double load_started = now_seconds();
        if (audio_load(level->song) == 0) {
            audio_play();
            a->audio_loaded = 1;
            blog("audio: %s len=%.1fs rate=%d ch=%d load=%.2fs", level->song, audio_length(), audio_rate(),
                 audio_channels(), now_seconds() - load_started);
        } else {
            audio_stop();
            blog("audio failed: %s", audio_error());
        }
    } else {
        audio_stop();
    }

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
    if (a->skip_started >= 0.0) {
        a->song_time = a->skip_start_time - level->song_offset;
    } else {
        a->song_time = -level->song_offset;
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
    a->view = VIEW_PLAY;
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
    }
    audio_stop();
    a->view = VIEW_RESULTS;
}

static void update_play(app *a)
{
    if (a->song_time >= a->end_time || a->state.failed) {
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
        if (a->frozen) {
            a->frozen = 0;
            a->sprites.frozen = 0;
            audio_set_muffled(0);
        }
        if (a->ending_clip[0] && video_open(a->ending_clip, a->renderer) == 0) {
            a->ending_video = 1;
            blog("ending: chart over at %.2f, playing climax video %.2fs clip=%s",
                 a->song_time, video_duration(), a->ending_clip);
            if (video_audio_open() == 0) {
                video_audio_start();
                blog("ending: climax audio started");
            } else {
                blog("ending: climax audio unavailable (no audio stream or device)");
            }
        } else {
            blog("ending: chart over at %.2f, video_open failed for %s (%s), falling back to sprite loop",
                 a->song_time, a->ending_clip, video_last_error());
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
        video_audio_decode_to(video_time);
        blog("ending draw: video_time=%.3f", video_time);
        video_draw(r, SCREEN_W, SCREEN_H);
        draw_text_centered(r, SCREEN_W / 2, 22, 1, "ENDING", COL_DIM);
        return;
    }

    double sprite_time = a->frozen ? a->freeze_time : a->song_time;
    bb_sprites_draw(&a->sprites, r, sprite_time, SCREEN_W, SCREEN_H);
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
    view.duration = a->end_time;
    view.scroll = a->scroll_side;
    view.last_judgement = a->last_judgement;
    view.judgement_age = now_seconds() - a->last_judgement_at;
    view.hit_lane = a->hit_lane;
    view.hit_age = now_seconds() - a->hit_at;
    view.miss_lane = a->miss_lane;
    view.miss_age = now_seconds() - a->miss_at;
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
    audio_set_muffled(0);
    audio_stop();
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

static const char *grade_for(double accuracy)
{
    if (accuracy >= 0.99) {
        return "S";
    }
    if (accuracy >= 0.95) {
        return "A";
    }
    if (accuracy >= 0.90) {
        return "B";
    }
    if (accuracy >= 0.80) {
        return "C";
    }
    if (accuracy >= 0.70) {
        return "D";
    }
    return "F";
}

static void draw_results(app *a)
{
    SDL_Renderer *r = a->renderer;
    fill(r, 0, 0, SCREEN_W, SCREEN_H, COL_BG);
    const bb_level *level = current_level(a);

    draw_text_centered(r, SCREEN_W / 2, 120, 4, a->state.failed ? "FAILED" : "CLEARED", COL_TEXT);
    draw_text_centered(r, SCREEN_W / 2, 190, 2, level ? level->title : "", COL_DIM);
    draw_text(r, SCREEN_W - 220, 240, 7, grade_for(bb_state_accuracy(&a->state)), COL_GOOD);
    draw_text(r, SCREEN_W - 220, 300, 1, "GRADE", COL_DIM);

    char buffer[160];
    snprintf(buffer, sizeof(buffer), "SCORE %d", a->state.score);
    draw_text_centered(r, SCREEN_W / 2, 260, 3, buffer, COL_TEXT);
    snprintf(buffer, sizeof(buffer), "ACCURACY %.1f%%", bb_state_accuracy(&a->state) * 100.0);
    draw_text_centered(r, SCREEN_W / 2, 310, 2, buffer, COL_DIM);
    snprintf(buffer, sizeof(buffer), "MAX COMBO %d", a->state.max_combo);
    draw_text_centered(r, SCREEN_W / 2, 344, 2, buffer, COL_DIM);
    snprintf(buffer, sizeof(buffer), "P %d  G %d  GD %d  B %d  M %d",
             a->state.counts[BB_JUDGE_PERFECT], a->state.counts[BB_JUDGE_GREAT],
             a->state.counts[BB_JUDGE_GOOD], a->state.counts[BB_JUDGE_BAD], a->state.counts[BB_JUDGE_MISS]);
    draw_text_centered(r, SCREEN_W / 2, 390, 2, buffer, COL_DIM);

    draw_text_centered(r, SCREEN_W / 2, 520, 2, "A RETRY    B LEVEL LIST    + QUIT", COL_TEXT);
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
     * levels either side, all breathing gently in time with each other. */
    float beat = (float)now_seconds() * 3.2f;
    int centre_x = SCREEN_W / 2, centre_y = 326;
    int radius = 116 + (int)(sinf(beat) * 4.0f);

    for (int side = -1; side <= 1; side += 2) {
        int index = a->level_index + side;
        if (index < vol_start || index >= vol_end) {
            continue;
        }
        int cx = centre_x + side * 320;
        int small = 92 + (int)(sinf(beat + side * 0.9f) * 3.0f);
        const bb_level *other = &a->install.levels[index];
        fill_disc(r, cx, centre_y + 20, small, (SDL_Color){ 26, 26, 32, 255 });
        draw_disc_ring(r, cx, centre_y + 20, small, 4, (SDL_Color){ 60, 60, 70, 255 });
        if (other->coming_soon) {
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
    draw_disc_ring(r, centre_x, centre_y, radius, 6, COL_TEXT);
    if (level->coming_soon) {
        draw_lock(r, centre_x, centre_y - 12, COL_ORANGE);
        draw_text_centered(r, centre_x, centre_y + 44, 2, "COMING SOON", COL_ORANGE);
    } else {
        SDL_Texture *art = portrait_for(a, a->level_index);
        if (art) {
            int inner = radius - 8;
            SDL_Rect dst = { centre_x - inner, centre_y - inner, inner * 2, inner * 2 };
            SDL_RenderCopy(r, art, NULL, &dst);
        }
    }

    /* Title block under the carousel, with the page chevrons. */
    draw_text_centered(r, centre_x, 500, 4, level->character, COL_TEXT);
    draw_text_centered(r, centre_x, 574, 2, level->title, COL_TEXT);
    draw_chevron(r, centre_x - 210, 570, -1, (SDL_Color){ 130, 130, 142, 255 });
    draw_chevron(r, centre_x + 196, 570, 1, (SDL_Color){ 130, 130, 142, 255 });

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

/* Pre-song splash screen: the level's own art, held for a moment (or skipped
 * with A) before the chart and song start loading. */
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
        if (!a->splash_art) {
            blog("splash: no art for %s", level->id);
        }
    }
    a->splash_started = now_seconds();
    a->view = VIEW_SPLASH;
}

static void draw_splash(app *a)
{
    SDL_Renderer *r = a->renderer;
    fill(r, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 0, 0, 0, 255 });
    if (a->splash_art) {
        SDL_RenderCopy(r, a->splash_art, NULL, NULL);
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        fill(r, 0, SCREEN_H - 130, SCREEN_W, 130, (SDL_Color){ 0, 0, 0, 150 });
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    }
    const bb_level *level = current_level(a);
    draw_text_centered(r, SCREEN_W / 2, SCREEN_H - 96, 2, "LOADING", COL_TEXT);
    if (level) {
        draw_text_centered(r, SCREEN_W / 2, SCREEN_H - 56, 1, level->title, COL_DIM);
    }
    draw_text_centered(r, SCREEN_W / 2, SCREEN_H - 28, 1, "A START", (SDL_Color){ 110, 110, 122, 255 });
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

    draw_text(r, SCREEN_W - 92 - text_width("MODIFIERS", 3), 638, 3, "MODIFIERS",
              (SDL_Color){ 130, 130, 140, 255 });
    draw_chevron(r, 1206, 646, 1, COL_TEXT);
}

typedef struct {
    const char *label;
    int enabled;
} menu_row;

static const menu_row MENU_ITEMS[] = {
    { "PLAY", 1 },   { "OPTIONS", 1 },   { "MODS", 0 },   { "SHOP", 0 },
    { "EXTRAS", 0 }, { "ACHIEVEMENTS", 0 }, { "QUIT", 1 },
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
     * orange stripes of the logo badge. */
    fill(r, 58, 40, 268, 9, (SDL_Color){ 226, 48, 74, 255 });
    fill(r, 58, 49, 196, 5, (SDL_Color){ 255, 47, 138, 255 });
    fill(r, 58, 168, 268, 6, (SDL_Color){ 255, 122, 48, 255 });
    draw_text(r, 66, 60, 7, "BEAT", (SDL_Color){ 226, 48, 74, 255 });
    draw_text(r, 60, 54, 7, "BEAT", COL_TEXT);
    draw_text(r, 66, 118, 7, "BANGER", (SDL_Color){ 226, 48, 74, 255 });
    draw_text(r, 60, 112, 7, "BANGER", COL_TEXT);

    for (int i = 0; i < MENU_ITEM_COUNT; i++) {
        int y = 210 + i * 50;
        int selected = i == a->menu_index;
        SDL_Color color = MENU_ITEMS[i].enabled ? (selected ? COL_TEXT : COL_DIM)
                                                : (selected ? (SDL_Color){ 150, 150, 170, 255 }
                                                            : (SDL_Color){ 82, 82, 96, 255 });
        if (selected) {
            draw_text(r, 40, y, 4, ">", MENU_ITEMS[i].enabled ? COL_GOOD : (SDL_Color){ 120, 120, 138, 255 });
        }
        draw_text(r, 64, y, 4, MENU_ITEMS[i].label, color);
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

static void draw_options(app *a)
{
    SDL_Renderer *r = a->renderer;
    draw_stage_backdrop(r);

    fill(r, 58, 40, 220, 9, (SDL_Color){ 226, 48, 74, 255 });
    fill(r, 58, 49, 150, 5, (SDL_Color){ 255, 47, 138, 255 });
    draw_text(r, 60, 70, 5, "OPTIONS", COL_TEXT);
    draw_text(r, 60, 128, 1, "SAVED TO sdmc:/switch/beatbanger-nx.txt", COL_DIM);

    int y = 230;
    if (a->options_index == 0) {
        fill(r, 40, y - 12, SCREEN_W - 80, 50, (SDL_Color){ 22, 46, 34, 255 });
        draw_text(r, 60, y, 3, ">", COL_GOOD);
    }
    draw_text(r, 100, y, 3, "NOTE SCROLL", a->options_index == 0 ? COL_TEXT : COL_DIM);
    draw_text(r, 620, y, 3, a->scroll_side ? "SIDEWAYS" : "DOWN", COL_GOOD);

    draw_text(r, 100, y + 34, 1,
              a->scroll_side ? "ONE LINE WITH A SINGLE TARGET IN THE MIDDLE"
                             : "FOUR LANES AT THE BOTTOM, NOTES FALLING DOWN",
              COL_DIM);

    y = 350;
    if (a->options_index == 1) {
        fill(r, 40, y - 12, SCREEN_W - 80, 50, (SDL_Color){ 22, 46, 34, 255 });
        draw_text(r, 60, y, 3, ">", COL_GOOD);
    }
    draw_text(r, 100, y, 3, "BOTPLAY", a->options_index == 1 ? COL_TEXT : COL_DIM);
    draw_text(r, 620, y, 3, a->botplay ? "ON" : "OFF", COL_GOOD);
    draw_text(r, 100, y + 34, 1, "THE GAME HITS EVERY NOTE FOR YOU", COL_DIM);

    y = 470;
    if (a->options_index == 2) {
        fill(r, 40, y - 12, SCREEN_W - 80, 50, (SDL_Color){ 22, 46, 34, 255 });
        draw_text(r, 60, y, 3, ">", COL_GOOD);
    }
    draw_text(r, 100, y, 3, "SKIP TO ENDING", a->options_index == 2 ? COL_TEXT : COL_DIM);
    draw_text(r, 620, y, 3, a->skip_ending ? "ON" : "OFF", COL_GOOD);
    draw_text(r, 100, y + 34, 1, "START AT THE LAST 4 NOTES OF THE SONG", COL_DIM);

    y = 590;
    if (a->options_index == 3) {
        fill(r, 40, y - 12, SCREEN_W - 80, 50, (SDL_Color){ 22, 46, 34, 255 });
        draw_text(r, 60, y, 3, ">", COL_GOOD);
    }
    draw_text(r, 100, y, 3, "BACK", a->options_index == 3 ? COL_TEXT : COL_DIM);

    draw_text(r, 60, SCREEN_H - 72, 1, "SKIP IS FOR JUMPING STRAIGHT TO THE CLIMAX", COL_DIM);
    draw_text(r, 60, SCREEN_H - 40, 2, "D-PAD SELECT   A CHANGE   B BACK   + QUIT", COL_TEXT);

    char footer[120];
    snprintf(footer, sizeof(footer), "beatbanger-nx %s", BB_VERSION);
    draw_text(r, SCREEN_W - 40 - text_width(footer, 1), SCREEN_H - 34, 1, footer, (SDL_Color){ 105, 105, 120, 255 });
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
        a->pad_now.up |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_UP);
        a->pad_now.down |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        a->pad_now.left |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
        a->pad_now.right |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        a->pad_now.a |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_A);
        a->pad_now.b |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_B);
        a->pad_now.x |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_X);
        a->pad_now.y |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_Y);
        a->pad_now.plus |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_START);
        a->pad_now.l |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
        a->pad_now.r |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);

        /* Play lanes: B, A, Y, X left to right, matching the receptor glyphs.
         * The D-pad mirrors the physical face-button positions: B down,
         * A right, Y left, X up. */
        a->pad_now.lane[0] |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_B) |
                              SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        a->pad_now.lane[1] |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_A) |
                              SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        a->pad_now.lane[2] |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_Y) |
                              SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
        a->pad_now.lane[3] |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_X) |
                              SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_UP);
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
                start_level(&a);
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
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) {
                running = 0;
            }
        }
        poll_pad(&a);

        /* In play, + is pause/resume; everywhere else it is the quit button. */
        if (pressed(a.pad_now.plus, a.pad_prev.plus) && a.view != VIEW_PLAY) {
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
            }
            if (pressed(a.pad_now.down, a.pad_prev.down) && a.menu_index + 1 < MENU_ITEM_COUNT) {
                a.menu_index++;
            }
            if (pressed(a.pad_now.a, a.pad_prev.a)) {
                if (a.menu_index == 0) {
                    a.chart_index = 0;
                    a.view = VIEW_MENU;
                } else if (a.menu_index == 1) {
                    a.options_index = 0;
                    a.options_from_pause = 0;
                    a.view = VIEW_OPTIONS;
                } else if (a.menu_index == MENU_ITEM_COUNT - 1) {
                    running = 0;
                }
            }
            if (a.view == VIEW_TITLE) {
                draw_title(&a);
            }
            break;

        case VIEW_OPTIONS: {
            int changed = 0;
            if (pressed(a.pad_now.up, a.pad_prev.up)) {
                a.options_index = (a.options_index + 3) % 4;
            }
            if (pressed(a.pad_now.down, a.pad_prev.down)) {
                a.options_index = (a.options_index + 1) % 4;
            }
            if (pressed(a.pad_now.left, a.pad_prev.left) || pressed(a.pad_now.right, a.pad_prev.right)) {
                if (a.options_index == 0) {
                    a.scroll_side = !a.scroll_side;
                    changed = 1;
                } else if (a.options_index == 1) {
                    a.botplay = !a.botplay;
                    changed = 1;
                } else if (a.options_index == 2) {
                    a.skip_ending = !a.skip_ending;
                    changed = 1;
                }
            }
            if (pressed(a.pad_now.a, a.pad_prev.a)) {
                if (a.options_index == 0) {
                    a.scroll_side = !a.scroll_side;
                    changed = 1;
                } else if (a.options_index == 1) {
                    a.botplay = !a.botplay;
                    changed = 1;
                } else if (a.options_index == 2) {
                    a.skip_ending = !a.skip_ending;
                    changed = 1;
                } else {
                    a.view = a.options_from_pause ? VIEW_PLAY : VIEW_TITLE;
                    a.options_from_pause = 0;
                }
            }
            if (changed) {
                settings_save(&a);
                blog("settings: saved from options");
            }
            if (pressed(a.pad_now.b, a.pad_prev.b)) {
                a.view = a.options_from_pause ? VIEW_PLAY : VIEW_TITLE;
                a.options_from_pause = 0;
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
            if (pressed(a.pad_now.left, a.pad_prev.left) && a.level_index > vol_start) {
                a.level_index--;
            }
            if (pressed(a.pad_now.right, a.pad_prev.right) && a.level_index + 1 < vol_end) {
                a.level_index++;
            }
            if (pressed(a.pad_now.l, a.pad_prev.l) && a.volume_index > 0) {
                a.volume_index--;
                a.level_index = vol_start;
                a.menu_offset = vol_start;
            }
            if (pressed(a.pad_now.r, a.pad_prev.r) && a.volume_index + 1 < a.volume_count) {
                a.volume_index++;
                a.level_index = vol_start;
                a.menu_offset = vol_start;
            }
            if (pressed(a.pad_now.x, a.pad_prev.x)) {
                scan_install(&a, 1);
            }
            if (pressed(a.pad_now.b, a.pad_prev.b)) {
                a.view = VIEW_TITLE;
            }
            if (pressed(a.pad_now.a, a.pad_prev.a) && a.volume_levels[a.volume_index] > 0) {
                const bb_level *level = &a.install.levels[a.level_index];
                if (!level->coming_soon) {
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
            if (pressed(a.pad_now.b, a.pad_prev.b)) {
                a.view = VIEW_MENU;
            }
            if (pressed(a.pad_now.a, a.pad_prev.a)) {
                begin_splash(&a);
            }
            if (a.view == VIEW_DIFFICULTY) {
                draw_difficulty(&a);
            }
            break;
        }

        case VIEW_SPLASH:
            if (pressed(a.pad_now.a, a.pad_prev.a) ||
                now_seconds() - a.splash_started > 1.2) {
                start_level(&a);
            }
            if (a.view == VIEW_SPLASH) {
                draw_splash(&a);
            }
            break;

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
                            start_level(&a);
                            break;
                        case 2:
                            a.options_from_pause = 1;
                            a.options_index = 0;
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
                    if (a.skip_started >= 0.0) {
                        a.song_time = a.skip_start_time + (now_seconds() - a.skip_started) -
                                      (level ? level->song_offset : 0.0);
                    } else {
                        double elapsed = now_seconds() - a.song_started;
                        if (a.audio_loaded && elapsed > 1.5 && audio_position() <= 0.01) {
                            a.audio_loaded = 0;
                            blog("audio stalled, falling back to the clock");
                        }
                        a.song_time = (a.audio_loaded ? audio_position() : elapsed) -
                                      (level ? level->song_offset : 0.0);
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
            if (pressed(a.pad_now.a, a.pad_prev.a)) {
                begin_splash(&a);
            }
            if (pressed(a.pad_now.b, a.pad_prev.b)) {
                resume_menu_music(&a);
                a.view = VIEW_MENU;
            }
            if (a.view == VIEW_RESULTS) {
                draw_results(&a);
            }
            break;
        }

        SDL_RenderPresent(a.renderer);
    }

    blog("exit");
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
