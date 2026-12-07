/* Beat Banger NX - Nintendo Switch front end.
 *
 * Boot order: mount the SD card, read the staged manifest, verify that the
 * data on the card is the data bbforge copied from your own installation,
 * then show the level list. Nothing runs without a valid manifest.
 *
 * Rendering and input are SDL2; all game logic is the portable engine in
 * ../engine.
 */
#include <switch.h>
#include <SDL2/SDL.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "bb.h"

#define ROOT        "sdmc:/switch/beatbanger"
#define SCREEN_W    1280
#define SCREEN_H    720
#define VISIBLE_SEC 2.2
#define INPUT_WINDOW 0.180

typedef enum { VIEW_ERROR = 0, VIEW_MENU, VIEW_PLAY, VIEW_RESULTS } view_t;

typedef struct {
    int up, down, left, right, a, b, plus, x;
} pad_state;

typedef struct {
    SDL_Window *window;
    SDL_Renderer *renderer;
    SDL_GameController *pad;

    bb_arena arena;      /* manifest + level metadata */
    bb_arena play_arena; /* one run: chart json + notes */
    bb_manifest manifest;
    bb_chartset chartset;
    bb_state state;
    uint8_t *judged;

    view_t view;
    char error[768];

    int level_index;
    int chart_index;
    int menu_offset;
    int verified;
    int verify_failures;

    double song_time;
    double song_started;
    double end_time;
    int cursor;
    int last_judgement;
    double last_judgement_at;

    pad_state pad_now;
    pad_state pad_prev;
} app;

/* ------------------------------------------------------------------ util */

static double now_seconds(void)
{
    return (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency();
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

static void fill(SDL_Renderer *renderer, int x, int y, int w, int h, SDL_Color color)
{
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    SDL_Rect rect = { x, y, w, h };
    SDL_RenderFillRect(renderer, &rect);
}

/* ------------------------------------------------------------------ state */

static void set_error(app *a, const char *message)
{
    snprintf(a->error, sizeof(a->error), "%s", message);
    a->view = VIEW_ERROR;
}

static const bb_manifest_level *current_level(const app *a)
{
    if (a->level_index < 0 || a->level_index >= a->manifest.level_count) {
        return NULL;
    }
    return &a->manifest.levels[a->level_index];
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
        color.a = 255;
    }
    return color;
}

static void refresh_paths(app *a, char *notes_path, size_t notes_len, char *settings_path, size_t settings_len)
{
    const bb_manifest_level *level = current_level(a);
    notes_path[0] = '\0';
    settings_path[0] = '\0';
    if (!level) {
        return;
    }
    snprintf(notes_path, notes_len, "%s/%s/config/notes.cfg", ROOT, level->dir);
    snprintf(settings_path, settings_len, "%s/%s/config/settings.cfg", ROOT, level->dir);
}

/* ------------------------------------------------------------------ boot */

static int boot(app *a)
{
    bb_arena_init(&a->arena, 16u << 20);
    bb_arena_init(&a->play_arena, 32u << 20);
    if (!a->arena.base || !a->play_arena.base) {
        set_error(a, "OUT OF MEMORY");
        return -1;
    }

    Result rc = fsdevMountSdmc();
    if (R_FAILED(rc)) {
        set_error(a, "CANNOT MOUNT SD CARD\nINSERT THE CARD AND REBOOT");
        return -1;
    }

    char path[512];
    snprintf(path, sizeof(path), "%s/" "manifest.json", ROOT);
    int loaded = bb_manifest_load(&a->arena, path, &a->manifest);
    if (loaded == -1) {
        set_error(a,
                  "NO STAGED GAME DATA FOUND\n"
                  "EXPECTED sdmc:/switch/beatbanger/manifest.json\n"
                  "RUN: python tools/bbforge.py stage --game <install> --out <sd>");
        return -1;
    }
    if (loaded != 0) {
        set_error(a, "MANIFEST UNREADABLE OR WRONG FORMAT\nRE-STAGE WITH THE CURRENT bbforge");
        return -1;
    }

    a->verify_failures = bb_manifest_verify(&a->manifest, ROOT, &a->verified);
    if (a->verify_failures > 0) {
        set_error(a,
                  "GAME FILE CHECK FAILED\n"
                  "SOME STAGED FILES ARE MISSING OR MODIFIED\n"
                  "RE-RUN: python tools/bbforge.py stage ... --clean");
        return -1;
    }
    if (a->manifest.level_count <= 0) {
        set_error(a, "STAGED DATA CONTAINS NO LEVELS");
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------- play */

static void start_level(app *a)
{
    bb_arena_reset(&a->play_arena);

    char notes_path[512];
    char settings_path[512];
    refresh_paths(a, notes_path, sizeof(notes_path), settings_path, sizeof(settings_path));

    double bpm = 128.0;
    bb_value *settings = bb_load_config(&a->play_arena, settings_path);
    if (settings) {
        bpm = bb_vnum(bb_obj_get(settings, "bpm"), 128.0);
    }

    int charts = bb_chartset_load(&a->play_arena, notes_path, bpm, &a->chartset);
    if (charts <= 0) {
        set_error(a, "CHART COULD NOT BE READ\nRE-STAGE THE LEVEL WITH bbforge");
        return;
    }
    if (a->chart_index >= a->chartset.chart_count) {
        a->chart_index = 0;
    }
    default_palette(&a->chartset);

    bb_chart *chart = &a->chartset.charts[a->chart_index];
    a->judged = (uint8_t *)bb_alloc(&a->play_arena, (size_t)chart->note_count + 1);
    if (!a->judged) {
        set_error(a, "OUT OF MEMORY WHILE LOADING THE CHART");
        return;
    }

    bb_state_init(&a->state, chart->note_count);
    a->cursor = 0;
    a->last_judgement = BB_JUDGE_COUNT;
    a->last_judgement_at = -10.0;
    a->song_started = now_seconds();
    a->song_time = -current_level(a)->song_offset;
    a->end_time = bb_chart_duration(chart) + 2.0;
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
    }
}

static void update_play(app *a)
{
    if (a->song_time >= a->end_time || a->state.failed) {
        a->view = VIEW_RESULTS;
        return;
    }
    bb_chart *chart = &a->chartset.charts[a->chart_index];
    while (a->cursor < chart->note_count) {
        if (a->judged[a->cursor] || (double)chart->notes[a->cursor].t + INPUT_WINDOW >= a->song_time) {
            if (a->judged[a->cursor]) {
                a->cursor++;
                continue;
            }
            break;
        }
        a->judged[a->cursor] = 1;
        bb_state_miss(&a->state);
        a->cursor++;
    }
}

static void draw_lane_columns(app *a, int *lane_x, int lane_w, int receptor_y)
{
    static const SDL_Color line = { 46, 46, 62, 255 };
    for (int lane = 0; lane < 4; lane++) {
        fill(a->renderer, lane_x[lane], 90, lane_w, receptor_y - 90 + 90, line);
        fill(a->renderer, lane_x[lane] + 2, 92, lane_w - 4, receptor_y - 92 + 88, (SDL_Color){ 18, 18, 26, 255 });
    }
}

static void draw_play(app *a)
{
    SDL_Renderer *r = a->renderer;
    SDL_Color white = { 245, 245, 250, 255 };
    SDL_Color dim = { 150, 150, 170, 255 };
    SDL_Color accent = { 255, 255, 255, 255 };

    fill(r, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 10, 10, 16, 255 });

    const bb_manifest_level *level = current_level(a);
    bb_chart *chart = &a->chartset.charts[a->chart_index];

    const int lane_w = 118;
    const int lane_gap = 18;
    const int total = 4 * lane_w + 3 * lane_gap;
    const int start_x = (SCREEN_W - total) / 2;
    const int receptor_y = 566;
    int lane_x[4];
    for (int lane = 0; lane < 4; lane++) {
        lane_x[lane] = start_x + lane * (lane_w + lane_gap);
    }

    draw_lane_columns(a, lane_x, lane_w, receptor_y);

    /* receptors */
    for (int lane = 0; lane < 4; lane++) {
        SDL_Color color = lane_color(&a->chartset, lane);
        fill(r, lane_x[lane], receptor_y, lane_w, 14, color);
        fill(r, lane_x[lane] + 3, receptor_y + 3, lane_w - 6, 8, (SDL_Color){ 8, 8, 14, 255 });
    }

    /* notes */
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

    /* HUD */
    char buffer[128];
    draw_text(r, 40, 30, 3, level ? level->title : "UNKNOWN", white);
    snprintf(buffer, sizeof(buffer), "%s  %d/%d", chart->name, a->chart_index + 1, a->chartset.chart_count);
    draw_text(r, 40, 62, 2, buffer, dim);

    snprintf(buffer, sizeof(buffer), "SCORE %d", a->state.score);
    draw_text(r, SCREEN_W - text_width(buffer, 3) - 40, 30, 3, buffer, white);

    snprintf(buffer, sizeof(buffer), "COMBO %d", a->state.combo);
    draw_text(r, SCREEN_W - text_width(buffer, 2) - 40, 62, 2, buffer, dim);

    snprintf(buffer, sizeof(buffer), "ACC %.1f%%", bb_state_accuracy(&a->state) * 100.0);
    draw_text(r, 40, SCREEN_H - 46, 2, buffer, dim);

    snprintf(buffer, sizeof(buffer), "PERFECT %d  GREAT %d  GOOD %d  BAD %d  MISS %d",
             a->state.counts[BB_JUDGE_PERFECT], a->state.counts[BB_JUDGE_GREAT],
             a->state.counts[BB_JUDGE_GOOD], a->state.counts[BB_JUDGE_BAD], a->state.counts[BB_JUDGE_MISS]);
    draw_text(r, SCREEN_W - text_width(buffer, 1) - 40, SCREEN_H - 30, 1, buffer, dim);

    /* health */
    int health_w = (int)(a->state.health * (SCREEN_W - 80));
    fill(r, 40, SCREEN_H - 20, SCREEN_W - 80, 8, (SDL_Color){ 40, 40, 54, 255 });
    fill(r, 40, SCREEN_H - 20, health_w, 8, a->state.health < 0.3 ? (SDL_Color){ 220, 60, 60, 255 } : (SDL_Color){ 90, 220, 140, 255 });

    /* judgement flash */
    if (a->last_judgement < BB_JUDGE_COUNT && now_seconds() - a->last_judgement_at < 0.45) {
        draw_text_centered(r, SCREEN_W / 2, 300, 4, bb_judge_name(a->last_judgement), accent);
    }

    if (a->song_time < 0.0) {
        snprintf(buffer, sizeof(buffer), "READY %.1f", -a->song_time);
        draw_text_centered(r, SCREEN_W / 2, 250, 3, buffer, dim);
    }
}

static void draw_results(app *a)
{
    SDL_Renderer *r = a->renderer;
    SDL_Color white = { 245, 245, 250, 255 };
    SDL_Color dim = { 150, 150, 170, 255 };
    fill(r, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 10, 10, 16, 255 });

    const bb_manifest_level *level = current_level(a);
    draw_text_centered(r, SCREEN_W / 2, 120, 4, a->state.failed ? "FAILED" : "CLEARED", white);
    draw_text_centered(r, SCREEN_W / 2, 190, 2, level ? level->title : "", dim);

    char buffer[160];
    snprintf(buffer, sizeof(buffer), "SCORE %d", a->state.score);
    draw_text_centered(r, SCREEN_W / 2, 260, 3, buffer, white);
    snprintf(buffer, sizeof(buffer), "ACCURACY %.1f%%", bb_state_accuracy(&a->state) * 100.0);
    draw_text_centered(r, SCREEN_W / 2, 310, 2, buffer, dim);
    snprintf(buffer, sizeof(buffer), "MAX COMBO %d", a->state.max_combo);
    draw_text_centered(r, SCREEN_W / 2, 344, 2, buffer, dim);
    snprintf(buffer, sizeof(buffer), "P %d  G %d  GD %d  B %d  M %d",
             a->state.counts[BB_JUDGE_PERFECT], a->state.counts[BB_JUDGE_GREAT],
             a->state.counts[BB_JUDGE_GOOD], a->state.counts[BB_JUDGE_BAD], a->state.counts[BB_JUDGE_MISS]);
    draw_text_centered(r, SCREEN_W / 2, 390, 2, buffer, dim);

    draw_text_centered(r, SCREEN_W / 2, 520, 2, "A RETRY    B LEVEL LIST    + QUIT", white);
}

/* ------------------------------------------------------------------- menu */

static void draw_menu(app *a)
{
    SDL_Renderer *r = a->renderer;
    SDL_Color white = { 245, 245, 250, 255 };
    SDL_Color dim = { 150, 150, 170, 255 };
    SDL_Color select = { 90, 220, 140, 255 };
    fill(r, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 10, 10, 16, 255 });

    draw_text(r, 60, 46, 4, "BEAT BANGER NX", white);
    draw_text(r, 60, 96, 2, "STATIC RECOMPILATION - SELECT A LEVEL", dim);

    if (a->manifest.engine[0]) {
        draw_text(r, 60, 126, 1, a->manifest.engine, dim);
    }

    const int rows = 8;
    if (a->level_index < a->menu_offset) {
        a->menu_offset = a->level_index;
    }
    if (a->level_index >= a->menu_offset + rows) {
        a->menu_offset = a->level_index - rows + 1;
    }

    for (int row = 0; row < rows; row++) {
        int index = a->menu_offset + row;
        if (index >= a->manifest.level_count) {
            break;
        }
        const bb_manifest_level *level = &a->manifest.levels[index];
        int y = 190 + row * 56;
        int charts = (int)bb_arr_len(level->charts);
        int notes = 0;
        for (int c = 0; c < charts; c++) {
            notes += bb_vint(bb_obj_get(bb_arr_at(level->charts, (size_t)c), "notes"), 0);
        }
        if (index == a->level_index) {
            fill(r, 40, y - 8, SCREEN_W - 80, 48, (SDL_Color){ 22, 46, 34, 255 });
            draw_text(r, 56, y, 2, ">", select);
        }
        draw_text(r, 92, y, 2, level->title, index == a->level_index ? white : dim);
        char buffer[96];
        snprintf(buffer, sizeof(buffer), "%s  %d CHARTS  %d NOTES", level->character, charts, notes);
        draw_text(r, 92, y + 22, 1, buffer, dim);
    }

    char footer[160];
    snprintf(footer, sizeof(footer), "%d LEVELS  %d FILES VERIFIED", a->manifest.level_count, a->verified);
    draw_text(r, 60, SCREEN_H - 70, 2, footer, dim);
    draw_text(r, 60, SCREEN_H - 40, 2, "D-PAD SELECT   A PLAY   X DIFFICULTY   + QUIT", white);
}

static void draw_error(app *a)
{
    SDL_Renderer *r = a->renderer;
    fill(r, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 18, 8, 10, 255 });
    draw_text(r, 60, 60, 4, "BEAT BANGER NX", (SDL_Color){ 245, 245, 250, 255 });
    draw_text(r, 60, 120, 2, "STARTUP CHECK FAILED", (SDL_Color){ 230, 90, 90, 255 });

    int y = 180;
    char line[160];
    const char *cursor = a->error;
    while (*cursor && y < SCREEN_H - 80) {
        size_t len = 0;
        while (cursor[len] && cursor[len] != '\n' && len + 1 < sizeof(line)) {
            len++;
        }
        memcpy(line, cursor, len);
        line[len] = '\0';
        draw_text(r, 60, y, 1, line, (SDL_Color){ 220, 220, 230, 255 });
        y += 18;
        cursor += len;
        if (*cursor == '\n') {
            y += 6;
            cursor++;
        }
    }
    draw_text(r, 60, SCREEN_H - 50, 2, "+ QUIT", (SDL_Color){ 200, 200, 210, 255 });
}

/* ------------------------------------------------------------------ input */

static void poll_pad(app *a)
{
    SDL_GameControllerUpdate();
    a->pad_prev = a->pad_now;
    memset(&a->pad_now, 0, sizeof(a->pad_now));

    if (!a->pad) {
        for (int i = 0; i < SDL_NumJoysticks(); i++) {
            if (SDL_IsGameController(i)) {
                a->pad = SDL_GameControllerOpen(i);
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
        a->pad_now.plus |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_START);
        a->pad_now.up |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_Y);
        a->pad_now.right |= SDL_GameControllerGetButton(a->pad, SDL_CONTROLLER_BUTTON_X);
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
        a->pad_now.plus |= keys[SDL_SCANCODE_Q];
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
    a.chart_index = 0;

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0) {
        return 1;
    }
    a.window = SDL_CreateWindow("Beat Banger NX", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, SCREEN_W,
                               SCREEN_H, SDL_WINDOW_SHOWN);
    if (!a.window) {
        SDL_Quit();
        return 1;
    }
    a.renderer = SDL_CreateRenderer(a.window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!a.renderer) {
        a.renderer = SDL_CreateRenderer(a.window, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!a.renderer) {
        SDL_DestroyWindow(a.window);
        SDL_Quit();
        return 1;
    }
    SDL_RenderSetLogicalSize(a.renderer, SCREEN_W, SCREEN_H);

    fill(a.renderer, 0, 0, SCREEN_W, SCREEN_H, (SDL_Color){ 10, 10, 16, 255 });
    draw_text_centered(a.renderer, SCREEN_W / 2, 300, 3, "CHECKING GAME FILES", (SDL_Color){ 240, 240, 250, 255 });
    SDL_RenderPresent(a.renderer);

    boot(&a);
    if (a.view != VIEW_ERROR) {
        a.view = VIEW_MENU;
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
            draw_error(&a);
            break;

        case VIEW_MENU:
            if (pressed(a.pad_now.up, a.pad_prev.up) && a.level_index > 0) {
                a.level_index--;
            }
            if (pressed(a.pad_now.down, a.pad_prev.down) && a.level_index + 1 < a.manifest.level_count) {
                a.level_index++;
            }
            if (pressed(a.pad_now.x, a.pad_prev.x)) {
                const bb_manifest_level *level = current_level(&a);
                int charts = level ? (int)bb_arr_len(level->charts) : 0;
                if (charts > 0) {
                    a.chart_index = (a.chart_index + 1) % charts;
                }
            }
            if (pressed(a.pad_now.a, a.pad_prev.a)) {
                start_level(&a);
            }
            draw_menu(&a);
            break;

        case VIEW_PLAY: {
            a.song_time = now_seconds() - a.song_started - current_level(&a)->song_offset;
            if (a.song_time >= 0.0) {
                if (pressed(a.pad_now.left, a.pad_prev.left)) {
                    try_hit(&a, 0);
                }
                if (pressed(a.pad_now.up, a.pad_prev.up)) {
                    try_hit(&a, 1);
                }
                if (pressed(a.pad_now.down, a.pad_prev.down)) {
                    try_hit(&a, 2);
                }
                if (pressed(a.pad_now.right, a.pad_prev.right)) {
                    try_hit(&a, 3);
                }
            }
            update_play(&a);
            if (a.view == VIEW_PLAY) {
                draw_play(&a);
            }
            break;
        }

        case VIEW_RESULTS:
            if (pressed(a.pad_now.a, a.pad_prev.a)) {
                start_level(&a);
            }
            if (pressed(a.pad_now.b, a.pad_prev.b)) {
                a.view = VIEW_MENU;
            }
            draw_results(&a);
            break;
        }

        SDL_RenderPresent(a.renderer);
    }

    if (a.pad) {
        SDL_GameControllerClose(a.pad);
    }
    SDL_DestroyRenderer(a.renderer);
    SDL_DestroyWindow(a.window);
    SDL_Quit();
    bb_arena_destroy(&a.arena);
    bb_arena_destroy(&a.play_arena);
    return 0;
}
