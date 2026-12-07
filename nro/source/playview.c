/* Play view: falling notes, receptors, judgement and HUD.
 *
 * Layout follows the original game as observed: a translucent band along the
 * bottom holding either four circular receptors (downscroll) or one horizontal
 * line with a single target (sidescroll), four hearts and a song progress bar
 * along the top, five stars and the score with a multiplier on the right, and
 * the judgement word above the receptors.
 */
#include "playview.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PV_VISIBLE_SEC 2.2
#define PV_BAND_H 118
#define PV_LANES 4

static const SDL_Color PV_WHITE = { 245, 245, 250, 255 };
static const SDL_Color PV_NOTE = { 16, 16, 22, 255 };
static const SDL_Color PV_HEART = { 232, 72, 122, 255 };
static const SDL_Color PV_HEART_EMPTY = { 92, 32, 52, 255 };
static const SDL_Color PV_STAR = { 245, 184, 22, 255 };
static const SDL_Color PV_STAR_EDGE = { 120, 78, 8, 255 };
static const SDL_Color PV_MULT = { 240, 150, 30, 255 };

/* ------------------------------------------------------------------ shapes */

static void span(SDL_Renderer *renderer, int x, int y, int w, SDL_Color color)
{
    if (w <= 0) {
        return;
    }
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    SDL_Rect rect = { x, y, w, 1 };
    SDL_RenderFillRect(renderer, &rect);
}

static void box(SDL_Renderer *renderer, int x, int y, int w, int h, SDL_Color color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    SDL_Rect rect = { x, y, w, h };
    SDL_RenderFillRect(renderer, &rect);
}

static void fill_circle(SDL_Renderer *renderer, int cx, int cy, int radius, SDL_Color color)
{
    if (radius <= 0) {
        return;
    }
    for (int dy = -radius; dy <= radius; dy++) {
        int dx = (int)(sqrt((double)(radius * radius - dy * dy)) + 0.5);
        span(renderer, cx - dx, cy + dy, dx * 2 + 1, color);
    }
}

static void ring_circle(SDL_Renderer *renderer, int cx, int cy, int radius, int thickness, SDL_Color color)
{
    if (radius <= 0 || thickness <= 0) {
        return;
    }
    int inner = radius - thickness;
    if (inner < 0) {
        inner = 0;
    }
    for (int dy = -radius; dy <= radius; dy++) {
        int outer_dx = (int)(sqrt((double)(radius * radius - dy * dy)) + 0.5);
        int inner_dx = 0;
        if (inner > 0 && abs(dy) < inner) {
            inner_dx = (int)(sqrt((double)(inner * inner - dy * dy)) + 0.5);
        }
        if (inner_dx <= 0) {
            span(renderer, cx - outer_dx, cy + dy, outer_dx * 2 + 1, color);
        } else {
            span(renderer, cx - outer_dx, cy + dy, outer_dx - inner_dx, color);
            span(renderer, cx + inner_dx + 1, cy + dy, outer_dx - inner_dx, color);
        }
    }
}

/* Even-odd scanline fill, top to bottom. */
static void fill_polygon(SDL_Renderer *renderer, const float *points, int count, SDL_Color color)
{
    if (count < 3) {
        return;
    }
    float top = points[1];
    float bottom = points[1];
    for (int i = 1; i < count; i++) {
        float y = points[i * 2 + 1];
        if (y < top) {
            top = y;
        }
        if (y > bottom) {
            bottom = y;
        }
    }
    int y_start = (int)top;
    int y_end = (int)(bottom + 0.5f);
    for (int y = y_start; y <= y_end; y++) {
        float row = (float)y + 0.5f;
        float xs[16];
        int hits = 0;
        for (int i = 0; i < count && hits < 16; i++) {
            int j = (i + 1) % count;
            float y0 = points[i * 2 + 1];
            float y1 = points[j * 2 + 1];
            if ((y0 <= row && y1 > row) || (y1 <= row && y0 > row)) {
                float x0 = points[i * 2];
                float x1 = points[j * 2];
                xs[hits++] = x0 + (row - y0) / (y1 - y0) * (x1 - x0);
            }
        }
        for (int i = 0; i < hits; i++) {
            for (int j = i + 1; j < hits; j++) {
                if (xs[j] < xs[i]) {
                    float tmp = xs[i];
                    xs[i] = xs[j];
                    xs[j] = tmp;
                }
            }
        }
        for (int i = 0; i + 1 < hits; i += 2) {
            int left = (int)(xs[i] + 0.5f);
            int right = (int)(xs[i + 1] + 0.5f);
            span(renderer, left, y, right - left, color);
        }
    }
}

/* Heart from the usual implicit curve: (x^2 + y^2 - 1)^3 - x^2 y^3 <= 0. */
static void fill_heart(SDL_Renderer *renderer, int cx, int cy, int size, SDL_Color color)
{
    int steps = size * 2;
    for (int iy = 0; iy <= steps; iy++) {
        double y = 1.15 - (double)iy / (double)size * 1.3;
        int left = 0;
        int right = -1;
        for (int ix = 0; ix <= steps; ix++) {
            double x = -1.25 + (double)ix / (double)size * 1.25;
            double a = x * x + y * y - 1.0;
            if (a * a * a - x * x * y * y * y <= 0.0) {
                if (right < 0) {
                    left = ix;
                }
                right = ix;
            }
        }
        if (right >= left) {
            span(renderer, cx - size + left, cy - size + iy, right - left + 1, color);
        }
    }
}

static void fill_star(SDL_Renderer *renderer, int cx, int cy, int outer, int inner, SDL_Color color)
{
    float points[20];
    for (int i = 0; i < 10; i++) {
        float radius = (i % 2 == 0) ? (float)outer : (float)inner;
        float angle = (float)(-M_PI / 2.0 + i * M_PI / 5.0);
        points[i * 2] = (float)cx + cosf(angle) * radius;
        points[i * 2 + 1] = (float)cy + sinf(angle) * radius;
    }
    fill_polygon(renderer, points, 10, color);
}

/* --------------------------------------------------------------- bitmap text */

static void pv_text(SDL_Renderer *renderer, int x, int y, int scale, const char *text, SDL_Color color)
{
    if (!text || scale <= 0) {
        return;
    }
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    SDL_Rect batch[256];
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
                if (count == 256) {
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

static int pv_text_width(const char *text, int scale)
{
    return (int)(text ? strlen(text) : 0) * (BB_FONT_W + 1) * scale;
}

static void pv_text_centered(SDL_Renderer *renderer, int cx, int y, int scale, const char *text, SDL_Color color)
{
    pv_text(renderer, cx - pv_text_width(text, scale) / 2, y, scale, text, color);
}

/* ------------------------------------------------------------------- pieces */

static SDL_Color lane_color(const bb_playview *view, int lane)
{
    SDL_Color color = { 200, 200, 210, 255 };
    const bb_chartset *set = view->chartset;
    if (set && lane >= 0 && lane < set->color_count && lane < 8) {
        color.r = (Uint8)set->colors[lane][0];
        color.g = (Uint8)set->colors[lane][1];
        color.b = (Uint8)set->colors[lane][2];
    }
    return color;
}

/* Lane glyph: the button that plays this lane, as the game shows it. */
static const char *lane_glyph(int lane)
{
    switch (lane) {
    case 0:
        return "B";
    case 1:
        return "A";
    case 2:
        return "Y";
    default:
        return "X";
    }
}

/* Punch: a white circle pushed out from the receptor that fades as it grows. */
static void draw_punch(SDL_Renderer *renderer, int cx, int cy, double age)
{
    if (age < 0.0 || age > 0.32) {
        return;
    }
    int radius = 25 + (int)(age * 150.0);
    int alpha = (int)(235.0 * (1.0 - age / 0.32));
    ring_circle(renderer, cx, cy, radius, 3, (SDL_Color){ 255, 255, 255, (Uint8)alpha });
    if (age < 0.10) {
        fill_circle(renderer, cx, cy, 13, (SDL_Color){ 255, 255, 255, (Uint8)alpha });
    }
}

static void draw_note(SDL_Renderer *renderer, const bb_playview *view, int cx, int cy, int lane)
{
    SDL_Color color = lane_color(view, lane);
    fill_circle(renderer, cx, cy, 20, (SDL_Color){ 8, 8, 12, 150 });
    fill_circle(renderer, cx, cy, 17, PV_NOTE);
    ring_circle(renderer, cx, cy, 19, 4, color);
    pv_text_centered(renderer, cx, cy - 7, 2, lane_glyph(lane), PV_WHITE);
}

static void draw_judgement(SDL_Renderer *renderer, const bb_playview *view, int width, int y)
{
    if (view->last_judgement < 0 || view->last_judgement >= BB_JUDGE_COUNT || view->judgement_age > 0.55) {
        return;
    }
    /* The original calls a miss "WHAT?" rather than "MISS". */
    const char *name = view->last_judgement == BB_JUDGE_MISS ? "WHAT?" : bb_judge_name(view->last_judgement);
    SDL_Color color = view->last_judgement == BB_JUDGE_MISS ? (SDL_Color){ 232, 90, 60, 255 } : PV_WHITE;
    int fade = (int)(255.0 * (1.0 - view->judgement_age / 0.55));
    if (fade < 60) {
        fade = 60;
    }
    color.a = (Uint8)fade;
    pv_text_centered(renderer, width / 2, y, 3, name, color);
    if (view->last_judgement == BB_JUDGE_MISS) {
        pv_text_centered(renderer, width / 2, y + 30, 1, "+0", PV_MULT);
    }
}

static void draw_hud(SDL_Renderer *renderer, const bb_playview *view, int width, int height)
{
    (void)height;

    /* Hearts are lives: a missed note costs one, four misses end the run. */
    int hearts = BB_LIVES;
    int lit = view->state ? view->state->lives : BB_LIVES;
    if (lit < 0) {
        lit = 0;
    }
    if (lit > hearts) {
        lit = hearts;
    }
    for (int i = 0; i < hearts; i++) {
        int cx = 52 + i * 40;
        fill_heart(renderer, cx, 62, 16, i < lit ? PV_HEART : PV_HEART_EMPTY);
    }

    /* Song progress, outlined, filling left to right. */
    int bar_w = 320;
    int bar_x = width / 2 - bar_w / 2;
    int bar_y = 56;
    box(renderer, bar_x, bar_y, bar_w, 10, (SDL_Color){ 0, 0, 0, 120 });
    ring_circle(renderer, bar_x, bar_y + 5, 6, 2, (SDL_Color){ 120, 120, 132, 255 });
    ring_circle(renderer, bar_x + bar_w, bar_y + 5, 6, 2, (SDL_Color){ 120, 120, 132, 255 });
    box(renderer, bar_x, bar_y, bar_w, 1, (SDL_Color){ 120, 120, 132, 255 });
    box(renderer, bar_x, bar_y + 9, bar_w, 1, (SDL_Color){ 120, 120, 132, 255 });
    double progress = 0.0;
    if (view->duration > 0.0 && view->song_time > 0.0) {
        progress = view->song_time / view->duration;
    }
    if (progress > 1.0) {
        progress = 1.0;
    }
    int fill = (int)(bar_w * progress);
    if (fill > 0) {
        box(renderer, bar_x, bar_y + 3, fill, 4, PV_WHITE);
    }

    /* Five stars along the right edge, one per 10% of accuracy over 60%. */
    int stars = 0;
    if (view->state) {
        double accuracy = bb_state_accuracy(view->state);
        stars = (int)floor((accuracy - 0.5) * 10.0 + 0.0001);
        if (stars < 0) {
            stars = 0;
        }
        if (stars > 5) {
            stars = 5;
        }
    }
    for (int i = 0; i < 5; i++) {
        int cx = width - 268 + i * 54;
        fill_star(renderer, cx, 62, 21, 9, PV_STAR_EDGE);
        fill_star(renderer, cx, 62, 18, 7, i < stars ? PV_STAR : (SDL_Color){ 70, 70, 78, 255 });
    }

    /* Score, right aligned, with the multiplier under it. */
    char score[32];
    snprintf(score, sizeof(score), "%06d", view->state ? view->state->score : 0);
    pv_text(renderer, width - 40 - pv_text_width(score, 5), 96, 5, score, PV_WHITE);

    char mult[16];
    snprintf(mult, sizeof(mult), "x%.1f", 1.0);
    pv_text(renderer, width - 40 - pv_text_width(mult, 2), 146, 2, mult, PV_MULT);
}

/* ---------------------------------------------------------------- playfield */

static void draw_downscroll(SDL_Renderer *renderer, const bb_playview *view, int width, int height)
{
    const int receptor_y = height - 88;
    const int spacing = 89;
    int centre = width / 2;

    int lane_x[PV_LANES];
    for (int lane = 0; lane < PV_LANES; lane++) {
        lane_x[lane] = centre + (int)((lane - 1.5) * spacing);
    }

    /* Miss flash sits behind the notes and receptors. */
    if (view->miss_lane >= 0 && view->miss_lane < PV_LANES && view->miss_age >= 0.0 && view->miss_age < 0.3) {
        int alpha = (int)(120.0 * (1.0 - view->miss_age / 0.3));
        fill_circle(renderer, lane_x[view->miss_lane], receptor_y + 20, 74, (SDL_Color){ 230, 60, 70, (Uint8)alpha });
    }

    for (int lane = 0; lane < PV_LANES; lane++) {
        SDL_Color color = lane_color(view, lane);
        int cx = lane_x[lane];
        ring_circle(renderer, cx, receptor_y, 26, 6, color);
        fill_circle(renderer, cx, receptor_y, 17, (SDL_Color){ 10, 10, 14, 200 });
        if (view->hit_lane == lane) {
            draw_punch(renderer, cx, receptor_y, view->hit_age);
        }
    }

    const bb_chart *chart = view->chart;
    if (!chart || !chart->notes) {
        return;
    }
    for (int i = 0; i < chart->note_count; i++) {
        if (view->judged && view->judged[i]) {
            continue;
        }
        const bb_note *note = &chart->notes[i];
        double delta = (double)note->t - view->song_time;
        if (delta > PV_VISIBLE_SEC || delta < -0.25) {
            continue;
        }
        int lane = note->lane & 3;
        int y = receptor_y - (int)(delta / PV_VISIBLE_SEC * (receptor_y - 20));
        if (note->hold_end > note->t) {
            int hold_y = receptor_y - (int)(((double)note->hold_end - view->song_time) / PV_VISIBLE_SEC * (receptor_y - 20));
            SDL_Color color = lane_color(view, lane);
            if (hold_y < y) {
                box(renderer, lane_x[lane] - 4, hold_y, 8, y - hold_y, color);
            }
        }
        draw_note(renderer, view, lane_x[lane], y, lane);
    }
}

static void draw_sidescroll(SDL_Renderer *renderer, const bb_playview *view, int width, int height)
{
    const int line_y = height - 84;
    const int left = 20;
    const int right = width - 20;
    int target = width / 2;

    if (view->miss_age >= 0.0 && view->miss_age < 0.3) {
        int alpha = (int)(120.0 * (1.0 - view->miss_age / 0.3));
        fill_circle(renderer, target, line_y, 80, (SDL_Color){ 230, 60, 70, (Uint8)alpha });
    }

    /* One line, with the single target where notes land. */
    box(renderer, left, line_y, right - left, 2, (SDL_Color){ 210, 210, 220, 180 });
    ring_circle(renderer, target, line_y, 26, 4, (SDL_Color){ 220, 220, 230, 220 });
    ring_circle(renderer, target, line_y, 14, 3, (SDL_Color){ 150, 150, 165, 200 });
    draw_punch(renderer, target, line_y, view->hit_age);

    const bb_chart *chart = view->chart;
    if (!chart || !chart->notes) {
        return;
    }
    for (int i = 0; i < chart->note_count; i++) {
        if (view->judged && view->judged[i]) {
            continue;
        }
        const bb_note *note = &chart->notes[i];
        double delta = (double)note->t - view->song_time;
        if (delta > PV_VISIBLE_SEC || delta < -0.25) {
            continue;
        }
        int lane = note->lane & 3;
        int x = target - (int)(delta / PV_VISIBLE_SEC * (target - left - 24));
        draw_note(renderer, view, x, line_y, lane);
    }
}

void bb_playview_draw(SDL_Renderer *renderer, const bb_playview *view, int width, int height)
{
    if (!renderer || !view) {
        return;
    }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

    /* Translucent band the notes live in, so the art stays visible around it. */
    box(renderer, 0, height - PV_BAND_H, width, PV_BAND_H, (SDL_Color){ 0, 0, 0, 130 });

    if (view->scroll == BB_SCROLL_SIDE) {
        draw_sidescroll(renderer, view, width, height);
        draw_judgement(renderer, view, width, height - PV_BAND_H - 34);
    } else {
        draw_downscroll(renderer, view, width, height);
        draw_judgement(renderer, view, width, height - PV_BAND_H - 34);
    }

    draw_hud(renderer, view, width, height);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
}
