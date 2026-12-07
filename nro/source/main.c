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
#include "sprites.h"

#include <SDL2/SDL_image.h>

#define SCREEN_W     1280
#define SCREEN_H     720
#define VISIBLE_SEC  2.2
#define INPUT_WINDOW 0.180
#define PATH_MAX_LEN 768

typedef enum { VIEW_ERROR = 0, VIEW_MENU, VIEW_PLAY, VIEW_RESULTS, VIEW_TITLE, VIEW_DIFFICULTY } view_t;

typedef struct {
    int up, down, left, right, a, b, plus, x, y;
    int lane[4]; /* play lanes: B, A, D-pad down, D-pad right */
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
    SDL_Texture *thumb; /* thumb.png of the highlighted level, menu only */
    int thumb_level;
    int miss_lane;
    double miss_at;

    double song_time;
    double song_started;
    double end_time;
    int cursor;
    int last_judgement;
    double last_judgement_at;
    int audio_loaded;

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
    blog("beatbanger-nx 0.1.10");
}

/* ------------------------------------------------------------------ util */

static const SDL_Color COL_BG = { 10, 10, 16, 255 };
static const SDL_Color COL_TEXT = { 245, 245, 250, 255 };
static const SDL_Color COL_DIM = { 150, 150, 170, 255 };
static const SDL_Color COL_GOOD = { 90, 220, 140, 255 };
static const SDL_Color COL_BAD = { 230, 90, 90, 255 };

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
    if (!text || scale <= 0) {
        return;
    }
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    SDL_Rect batch[512];
    int count = 0;
    for (const char *cursor = text; *cursor; cursor++) {
        for (int gy = 0; gy < BB_FONT_H; gy++) {
            for (int gx = 0; gx < BB_FONT_W; gx++) {
                if (!bb_font_pixel(*cursor, gx, gy)) {
                    continue;
                }
                batch[count].x = x + gx * scale;
                batch[count].y = y + gy * scale;
                batch[count].w = scale;
                batch[count].h = scale;
                count++;
                if (count == 512) {
                    SDL_RenderFillRects(renderer, batch, count);
                    count = 0;
                }
            }
        }
        x += (BB_FONT_W + 1) * scale;
    }
    if (count > 0) {
        SDL_RenderFillRects(renderer, batch, count);
    }
}

static int text_width(const char *text, int scale)
{
    return (int)(text ? strlen(text) : 0) * (BB_FONT_W + 1) * scale;
}

static void draw_text_centered(SDL_Renderer *renderer, int center_x, int y, int scale, const char *text, SDL_Color color)
{
    draw_text(renderer, center_x - text_width(text, scale) / 2, y, scale, text, color);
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

static SDL_Color lane_color(const bb_chartset *set, int lane)
{
    SDL_Color color = { 200, 200, 200, 255 };
    if (lane >= 0 && lane < set->color_count && lane < 8) {
        color.r = (Uint8)set->colors[lane][0];
        color.g = (Uint8)set->colors[lane][1];
        color.b = (Uint8)set->colors[lane][2];
    }
    return color;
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
    a->view = VIEW_MENU;
    return 0;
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
    if (level->song && level->song[0]) {
        splash(a, "LOADING MUSIC", level->title);
        double load_started = now_seconds();
        if (audio_load(level->song) == 0) {
            audio_play();
            a->audio_loaded = 1;
            blog("audio: %s len=%.1fs rate=%d ch=%d load=%.2fs", level->song, audio_length(), audio_rate(),
                 audio_channels(), now_seconds() - load_started);
        } else {
            blog("audio failed: %s", audio_error());
        }
    }

    bb_state_init(&a->state, chart->note_count);
    a->cursor = 0;
    a->last_judgement = BB_JUDGE_COUNT;
    a->last_judgement_at = -10.0;
    a->song_started = now_seconds();
    a->song_time = -level->song_offset;
    a->end_time = bb_chart_duration(chart) + 2.0;
    blog("start level=%s chart=%s notes=%d dur=%.1f", level->id, chart->name, chart->note_count, a->end_time);
    a->view = VIEW_PLAY;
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
    if (best < 0) {
        return;
    }
    a->judged[best] = 1;
    int judgement = bb_state_judge(&a->state, a->song_time - (double)chart->notes[best].t);
    if (judgement >= 0) {
        a->last_judgement = judgement;
        a->last_judgement_at = now_seconds();
        audio_hit();
    }
}

static void update_play(app *a)
{
    if (a->song_time >= a->end_time || a->state.failed) {
        audio_stop();
        a->view = VIEW_RESULTS;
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
        a->cursor++;
    }
}

static void draw_play(app *a)
{
    SDL_Renderer *r = a->renderer;
    fill(r, 0, 0, SCREEN_W, SCREEN_H, COL_BG);

    const bb_level *level = current_level(a);
    bb_chart *chart = &a->chartset.charts[a->chart_index];

    bb_sprites_draw(&a->sprites, r, a->song_time, level ? level->bpm : 0.0, SCREEN_W, SCREEN_H);
    if (strcmp(a->sprite_status, a->sprites.status) != 0) {
        snprintf(a->sprite_status, sizeof(a->sprite_status), "%s", a->sprites.status);
        blog("sheet: %s", a->sprite_status);
    }

    const int lane_w = 118;
    const int lane_gap = 18;
    const int total = 4 * lane_w + 3 * lane_gap;
    const int start_x = (SCREEN_W - total) / 2;
    const int receptor_y = 566;
    int lane_x[4];
    for (int lane = 0; lane < 4; lane++) {
        lane_x[lane] = start_x + lane * (lane_w + lane_gap);
        fill(r, lane_x[lane], 90, lane_w, receptor_y - 90, (SDL_Color){ 46, 46, 62, 255 });
        fill(r, lane_x[lane] + 2, 92, lane_w - 4, receptor_y - 94, (SDL_Color){ 18, 18, 26, 255 });
    }

    for (int lane = 0; lane < 4; lane++) {
        SDL_Color color = lane_color(&a->chartset, lane);
        fill(r, lane_x[lane], receptor_y, lane_w, 14, color);
        fill(r, lane_x[lane] + 3, receptor_y + 3, lane_w - 6, 8, (SDL_Color){ 8, 8, 14, 255 });
    }

    for (int i = 0; i < chart->note_count; i++) {
        const bb_note *note = &chart->notes[i];
        if (a->judged[i]) {
            continue;
        }
        double delta = (double)note->t - a->song_time;
        if (delta > VISIBLE_SEC || delta < -0.25) {
            continue;
        }
        int lane = note->lane & 3;
        int y = receptor_y - (int)(delta / VISIBLE_SEC * (receptor_y - 100));
        SDL_Color color = lane_color(&a->chartset, lane);
        if (note->kind != 0) {
            color.r = (Uint8)(color.r / 2 + 110);
            color.g = (Uint8)(color.g / 2 + 110);
            color.b = (Uint8)(color.b / 2 + 110);
        }
        fill(r, lane_x[lane] + 10, y - 9, lane_w - 20, 18, color);
        fill(r, lane_x[lane] + 13, y - 6, lane_w - 26, 12, (SDL_Color){ 10, 10, 16, 200 });
        fill(r, lane_x[lane] + 19, y - 2, lane_w - 38, 4, color);
        if (note->hold_end > note->t) {
            int hold_y = receptor_y - (int)(((double)note->hold_end - a->song_time) / VISIBLE_SEC * (receptor_y - 100));
            if (hold_y < y) {
                fill(r, lane_x[lane] + lane_w / 2 - 5, hold_y, 10, y - hold_y, color);
            }
        }
    }

    char buffer[160];
    draw_text(r, 40, 30, 3, level ? level->title : "UNKNOWN", COL_TEXT);
    snprintf(buffer, sizeof(buffer), "%s  %d/%d", chart->name, a->chart_index + 1, a->chartset.chart_count);
    draw_text(r, 40, 62, 2, buffer, COL_DIM);

    snprintf(buffer, sizeof(buffer), "SCORE %d", a->state.score);
    draw_text(r, SCREEN_W - text_width(buffer, 3) - 40, 30, 3, buffer, COL_TEXT);
    snprintf(buffer, sizeof(buffer), "COMBO %d", a->state.combo);
    draw_text(r, SCREEN_W - text_width(buffer, 2) - 40, 62, 2, buffer, COL_DIM);
    snprintf(buffer, sizeof(buffer), "ACC %.1f%%", bb_state_accuracy(&a->state) * 100.0);
    draw_text(r, 40, SCREEN_H - 46, 2, buffer, COL_DIM);

    snprintf(buffer, sizeof(buffer), "PERFECT %d  GREAT %d  GOOD %d  BAD %d  MISS %d",
             a->state.counts[BB_JUDGE_PERFECT], a->state.counts[BB_JUDGE_GREAT],
             a->state.counts[BB_JUDGE_GOOD], a->state.counts[BB_JUDGE_BAD], a->state.counts[BB_JUDGE_MISS]);
    draw_text(r, SCREEN_W - text_width(buffer, 1) - 40, SCREEN_H - 30, 1, buffer, COL_DIM);

    int health_w = (int)(a->state.health * (SCREEN_W - 80));
    fill(r, 40, SCREEN_H - 20, SCREEN_W - 80, 8, (SDL_Color){ 40, 40, 54, 255 });
    fill(r, 40, SCREEN_H - 20, health_w, 8, a->state.health < 0.3 ? COL_BAD : COL_GOOD);

    /* Miss feedback: the lane flashes red and the word comes up in red, so a
     * dropped note reads as a miss instead of vanishing silently. */
    double miss_age = now_seconds() - a->miss_at;
    if (a->miss_lane >= 0 && a->miss_lane < 4 && miss_age >= 0.0 && miss_age < 0.30) {
        int alpha = (int)(110.0 * (1.0 - miss_age / 0.30));
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        fill(r, lane_x[a->miss_lane], 90, lane_w, receptor_y - 90, (SDL_Color){ 230, 60, 70, (Uint8)alpha });
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    }

    if (a->last_judgement < BB_JUDGE_COUNT && now_seconds() - a->last_judgement_at < 0.45) {
        draw_text_centered(r, SCREEN_W / 2, 300, 4, bb_judge_name(a->last_judgement),
                           a->last_judgement == BB_JUDGE_MISS ? COL_BAD : COL_TEXT);
    }

    if (a->song_time < 0.0) {
        snprintf(buffer, sizeof(buffer), "READY %.1f", -a->song_time);
        draw_text_centered(r, SCREEN_W / 2, 250, 3, buffer, COL_DIM);
    }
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

/* The level list shows the pack's own thumbnail; it is loaded once per row. */
static void ensure_thumb(app *a)
{
    if (a->thumb_level == a->level_index) {
        return;
    }
    if (a->thumb) {
        SDL_DestroyTexture(a->thumb);
        a->thumb = NULL;
    }
    a->thumb_level = a->level_index;
    const bb_level *level = current_level(a);
    if (!level) {
        return;
    }
    char path[PATH_MAX_LEN];
    snprintf(path, sizeof(path), "%s/%s/thumb.png", level->root, level->dir);
    a->thumb = IMG_LoadTexture(a->renderer, path);
}

static void draw_menu(app *a)
{
    SDL_Renderer *r = a->renderer;
    fill(r, 0, 0, SCREEN_W, SCREEN_H, COL_BG);

    draw_text(r, 60, 42, 4, "BEAT BANGER NX", COL_TEXT);
    draw_text(r, 60, 92, 2, "SELECT A LEVEL", COL_DIM);

    if (a->install.source == BB_SOURCE_VERIFIED) {
        char status[160];
        snprintf(status, sizeof(status), "VERIFIED - %d FILES", a->install.verified_files);
        draw_text(r, 60, 120, 1, status, COL_GOOD);
    } else {
        draw_text(r, 60, 120, 1, "UNVERIFIED - YOUR FILES", COL_DIM);
    }
    draw_text(r, 60, 134, 1, a->install.root, COL_DIM);
    if (a->install.engine && a->install.engine[0]) {
        draw_text(r, 60, 148, 1, a->install.engine, COL_DIM);
    }

    const int rows = 7;
    if (a->level_index < a->menu_offset) {
        a->menu_offset = a->level_index;
    }
    if (a->level_index >= a->menu_offset + rows) {
        a->menu_offset = a->level_index - rows + 1;
    }

    for (int row = 0; row < rows; row++) {
        int index = a->menu_offset + row;
        if (index >= a->install.level_count) {
            break;
        }
        const bb_level *level = &a->install.levels[index];
        int y = 186 + row * 62;
        if (index == a->level_index) {
            fill(r, 40, y - 10, SCREEN_W - 80, 54, (SDL_Color){ 22, 46, 34, 255 });
            draw_text(r, 56, y, 2, ">", COL_GOOD);
        }
        draw_text(r, 92, y, 2, level->title, index == a->level_index ? COL_TEXT : COL_DIM);

        char buffer[160];
        snprintf(buffer, sizeof(buffer), "%s  %d CHARTS  %d NOTES%s", level->character, level->chart_count,
                 level->note_count, level->song_ok ? "" : "  [NO AUDIO]");
        draw_text(r, 92, y + 24, 1, buffer, COL_DIM);
    }

    ensure_thumb(a);
    if (a->thumb) {
        SDL_Rect dst = { SCREEN_W - 340, 186, 300, 168 };
        SDL_RenderCopy(r, a->thumb, NULL, &dst);
    }

    char footer[160];
    snprintf(footer, sizeof(footer), "%d LEVELS", a->install.level_count);
    draw_text(r, 60, SCREEN_H - 70, 2, footer, COL_DIM);
    draw_text(r, 60, SCREEN_H - 40, 2, "D-PAD SELECT  A DIFFICULTY  B BACK  X RESCAN  + QUIT", COL_TEXT);
}

static void draw_difficulty(app *a)
{
    SDL_Renderer *r = a->renderer;
    fill(r, 0, 0, SCREEN_W, SCREEN_H, COL_BG);
    const bb_level *level = current_level(a);

    char names[4][48];
    int count = split_chart_names(level, names, 4);
    if (count < 1) {
        count = 1;
        snprintf(names[0], sizeof(names[0]), "DEFAULT");
    }

    draw_text(r, 60, 56, 3, level ? level->title : "", COL_TEXT);
    char buffer[160];
    snprintf(buffer, sizeof(buffer), "%s   %d BPM   %d NOTES", level ? level->character : "",
             level ? (int)(level->bpm + 0.5) : 0, level ? level->note_count : 0);
    draw_text(r, 60, 100, 1, buffer, COL_DIM);
    if (level && level->song && level->song[0]) {
        draw_text(r, 60, 116, 1, level->song, COL_DIM);
    }
    draw_text(r, 60, 170, 2, "SELECT DIFFICULTY", COL_DIM);

    for (int i = 0; i < count && i < 6; i++) {
        int y = 220 + i * 56;
        if (i == a->chart_index) {
            fill(r, 40, y - 12, SCREEN_W - 80, 50, (SDL_Color){ 22, 46, 34, 255 });
            draw_text(r, 60, y, 2, ">", COL_GOOD);
        }
        draw_text(r, 100, y, 2, names[i], i == a->chart_index ? COL_TEXT : COL_DIM);
    }

    draw_text(r, 60, SCREEN_H - 40, 2, "D-PAD SELECT   A PLAY   B BACK", COL_TEXT);
}

static void draw_title(app *a)
{
    SDL_Renderer *r = a->renderer;
    fill(r, 0, 0, SCREEN_W, SCREEN_H, COL_BG);
    draw_text_centered(r, SCREEN_W / 2, 200, 8, "BEAT", COL_TEXT);
    draw_text_centered(r, SCREEN_W / 2, 270, 8, "BANGER", COL_TEXT);
    draw_text_centered(r, SCREEN_W / 2, 350, 2, "NINTENDO SWITCH EDITION", COL_DIM);
    draw_text_centered(r, SCREEN_W / 2, 470, 3, "PRESS A", COL_TEXT);

    char footer[160];
    snprintf(footer, sizeof(footer), "%d LEVELS   + QUIT", a->install.level_count);
    draw_text_centered(r, SCREEN_W / 2, SCREEN_H - 70, 2, footer, COL_DIM);
    draw_text_centered(r, SCREEN_W / 2, SCREEN_H - 40, 1, a->install.root, COL_DIM);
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

        /* Play lanes: the two face buttons the game uses on this layout, then
         * the two D-pad directions the old build already mapped. */
        a->pad_now.lane[0] |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_B);
        a->pad_now.lane[1] |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_A);
        a->pad_now.lane[2] |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        a->pad_now.lane[3] |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    }

    if ((a->pad_now.up | a->pad_now.down | a->pad_now.left | a->pad_now.right | a->pad_now.a | a->pad_now.b |
         a->pad_now.x | a->pad_now.y | a->pad_now.plus) &&
        memcmp(&a->pad_now, &a->pad_prev, sizeof(a->pad_now)) != 0) {
        blog("pad: up=%d down=%d left=%d right=%d a=%d b=%d x=%d y=%d plus=%d", a->pad_now.up, a->pad_now.down,
             a->pad_now.left, a->pad_now.right, a->pad_now.a, a->pad_now.b, a->pad_now.x, a->pad_now.y,
             a->pad_now.plus);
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
    a.thumb_level = -1;
    a.miss_lane = -1;

    log_open();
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

    if (a.view == VIEW_MENU) {
        a.view = VIEW_TITLE;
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

        if (pressed(a.pad_now.plus, a.pad_prev.plus)) {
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
            if (pressed(a.pad_now.a, a.pad_prev.a)) {
                a.view = VIEW_MENU;
            }
            if (a.view == VIEW_TITLE) {
                draw_title(&a);
            }
            break;

        case VIEW_MENU:
            if (pressed(a.pad_now.up, a.pad_prev.up) && a.level_index > 0) {
                a.level_index--;
            }
            if (pressed(a.pad_now.down, a.pad_prev.down) && a.level_index + 1 < a.install.level_count) {
                a.level_index++;
            }
            if (pressed(a.pad_now.x, a.pad_prev.x)) {
                scan_install(&a, 1);
            }
            if (pressed(a.pad_now.b, a.pad_prev.b)) {
                a.view = VIEW_TITLE;
            }
            if (pressed(a.pad_now.a, a.pad_prev.a) && a.install.level_count > 0) {
                a.chart_index = 0;
                a.view = VIEW_DIFFICULTY;
            }
            if (a.view == VIEW_MENU) {
                draw_menu(&a);
            }
            break;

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
            if (pressed(a.pad_now.b, a.pad_prev.b)) {
                a.view = VIEW_MENU;
            }
            if (pressed(a.pad_now.a, a.pad_prev.a)) {
                start_level(&a);
            }
            if (a.view == VIEW_DIFFICULTY) {
                draw_difficulty(&a);
            }
            break;
        }

        case VIEW_PLAY: {
            const bb_level *level = current_level(&a);
            {
                double elapsed = now_seconds() - a.song_started;
                if (a.audio_loaded && elapsed > 1.5 && audio_position() <= 0.01) {
                    a.audio_loaded = 0;
                    blog("audio stalled, falling back to the clock");
                }
                a.song_time = (a.audio_loaded ? audio_position() : elapsed) - (level ? level->song_offset : 0.0);
            }
            if (a.selftest && a.song_time >= 0.0) {
                bb_chart *chart = &a.chartset.charts[a.chart_index];
                while (a.cursor < chart->note_count && (double)chart->notes[a.cursor].t <= a.song_time) {
                    int lane = chart->notes[a.cursor].lane & 3;
                    try_hit(&a, lane);
                    if (!a.judged[a.cursor]) {
                        a.judged[a.cursor] = 1;
                        bb_state_miss(&a.state);
                        a.last_judgement = BB_JUDGE_MISS;
                        a.last_judgement_at = now_seconds();
                        a.miss_lane = lane;
                        a.miss_at = a.last_judgement_at;
                    }
                    a.cursor++;
                }
                if (a.song_time >= a.selftest_log) {
                    blog("selftest t=%.1f cursor=%d score=%d combo=%d acc=%.1f", a.song_time, a.cursor,
                         a.state.score, a.state.combo, bb_state_accuracy(&a.state) * 100.0);
                    a.selftest_log = a.song_time + 2.0;
                }
            }
            if (a.song_time >= 0.0) {
                for (int lane = 0; lane < 4; lane++) {
                    if (pressed(a.pad_now.lane[lane], a.pad_prev.lane[lane])) {
                        try_hit(&a, lane);
                    }
                }
            }
            update_play(&a);
            if (a.view == VIEW_PLAY) {
                draw_play(&a);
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
                start_level(&a);
            }
            if (pressed(a.pad_now.b, a.pad_prev.b)) {
                a.view = VIEW_MENU;
            }
            if (a.view == VIEW_RESULTS) {
                draw_results(&a);
            }
            break;
        }

        SDL_RenderPresent(a.renderer);
    }

    if (a.pad) {
        SDL_GameControllerClose(a.pad);
    }
    if (a.thumb) {
        SDL_DestroyTexture(a.thumb);
    }
    SDL_DestroyRenderer(a.renderer);
    SDL_DestroyWindow(a.window);
    SDL_Quit();
    blog("exit");
    bb_sprites_unload(&a.sprites);
    audio_unload();
    bb_arena_destroy(&a.arena);
    bb_arena_destroy(&a.play_arena);
    return 0;
}
