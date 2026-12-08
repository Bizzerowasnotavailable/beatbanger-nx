/* Backgrounds, camera and sprite sheets for the play view. */
#include "sprites.h"

#include <SDL2/SDL_image.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static SDL_Texture *open_texture(SDL_Renderer *renderer, const char *path)
{
    if (!path || !path[0]) {
        return NULL;
    }
    return IMG_LoadTexture(renderer, path);
}

int bb_sprites_load(bb_sprites *sprites, bb_arena *arena, SDL_Renderer *renderer, const char *level_dir)
{
    (void)renderer;
    memset(sprites, 0, sizeof(*sprites));
    sprites->loop_index = -1;
    sprites->background_index = -1;

    snprintf(sprites->image_dir, sizeof(sprites->image_dir), "%s/images", level_dir);

    char path[BB_SPRITE_PATH];
    snprintf(path, sizeof(path), "%s/config/keyframes.cfg", level_dir);
    int loops = bb_keyframes_load(arena, path, &sprites->keyframes);
    sprites->loaded = loops >= 0;
    return loops;
}

void bb_sprites_unload(bb_sprites *sprites)
{
    if (sprites->sheet) {
        SDL_DestroyTexture(sprites->sheet);
    }
    if (sprites->background) {
        SDL_DestroyTexture(sprites->background);
    }
    sprites->sheet = NULL;
    sprites->background = NULL;
    sprites->loop_index = -1;
    sprites->background_index = -1;
    /* No cycle yet: span 0 holds the sheet on its first frame until a note. */
    sprites->anim_start = 0.0;
    sprites->anim_span = 0.0;
    sprites->end_loop = 0;
    sprites->end_start = 0.0;
    sprites->end_cycle = 0.0;
    sprites->loaded = 0;
}

/* Keep the sheet in view: with the camera zoomed in it is larger than the
 * screen and the offset may pan, but it must never expose the edges. */
static SDL_Rect cover_rect(int width, int height, float scale_x, float scale_y, float offset_x, float offset_y)
{
    if (scale_x < 1.0f) {
        scale_x = 1.0f;
    }
    if (scale_y < 1.0f) {
        scale_y = 1.0f;
    }
    SDL_Rect dst;
    dst.w = (int)(width * scale_x);
    dst.h = (int)(height * scale_y);
    dst.x = (width - dst.w) / 2 + (int)offset_x;
    dst.y = (height - dst.h) / 2 + (int)offset_y;
    if (dst.w > width) {
        if (dst.x > 0) {
            dst.x = 0;
        }
        if (dst.x + dst.w < width) {
            dst.x = width - dst.w;
        }
    } else {
        dst.x = (width - dst.w) / 2;
    }
    if (dst.h > height) {
        if (dst.y > 0) {
            dst.y = 0;
        }
        if (dst.y + dst.h < height) {
            dst.y = height - dst.h;
        }
    } else {
        dst.y = (height - dst.h) / 2;
    }
    return dst;
}

static void draw_background(bb_sprites *sprites, SDL_Renderer *renderer, int width, int height)
{
    if (sprites->background) {
        SDL_Rect dst = cover_rect(width, height, 1.0f, 1.0f, 0.0f, 0.0f);
        SDL_RenderCopy(renderer, sprites->background, NULL, &dst);
    }
}

static void draw_sheet(bb_sprites *sprites, SDL_Renderer *renderer, const bb_kf_loop *loop, double song_time,
                       double anim_elapsed, double anim_span, int wrap, int width, int height)
{
    int texture_w = 0;
    int texture_h = 0;
    if (!sprites->sheet || SDL_QueryTexture(sprites->sheet, NULL, NULL, &texture_w, &texture_h) != 0) {
        return;
    }
    int cols = sprites->sheet_cols > 0 ? sprites->sheet_cols : 1;
    int rows = sprites->sheet_rows > 0 ? sprites->sheet_rows : 1;
    int total = sprites->sheet_total > 0 ? sprites->sheet_total : cols * rows;

    int frame;
    if (wrap && anim_span > 0.001 && loop && loop->total > 0) {
        /* The chart is over: run the sheet as a normal loop instead of the
         * once-per-note cycle, so the ending keeps moving on its own. */
        double cycles = anim_elapsed / anim_span;
        double fraction = cycles - floor(cycles);
        frame = (int)(fraction * (double)loop->total);
    } else {
        frame = bb_keyframes_frame(loop, anim_elapsed, anim_span);
    }
    if (frame >= total) {
        frame = total - 1;
    }
    if (frame < 0) {
        frame = 0;
    }
    int col = frame % cols;
    int row = frame / cols;
    if (row >= rows) {
        row = rows - 1;
    }

    SDL_Rect src;
    src.x = col * (texture_w / cols);
    src.y = row * (texture_h / rows);
    src.w = texture_w / cols;
    src.h = texture_h / rows;

    float cam_x, cam_y, scale_x, scale_y;
    bb_keyframes_camera_at(&sprites->keyframes, song_time, &cam_x, &cam_y, &scale_x, &scale_y);
    SDL_Rect dst = cover_rect(width, height, scale_x, scale_y, cam_x, cam_y);
    SDL_RenderCopy(renderer, sprites->sheet, &src, &dst);
}

void bb_sprites_note_hit(bb_sprites *sprites, double start, double span)
{
    sprites->anim_start = start;
    sprites->anim_span = span;
    sprites->end_loop = 0;
}

void bb_sprites_end_start(bb_sprites *sprites, double start, double cycle)
{
    sprites->end_loop = 1;
    sprites->end_start = start;
    sprites->end_cycle = cycle > 0.05 ? cycle : 0.75;
}

void bb_sprites_draw(bb_sprites *sprites, SDL_Renderer *renderer, double song_time, int width, int height)
{
    if (!sprites->loaded) {
        return;
    }
    if (song_time < 0.0) {
        song_time = 0.0;
    }

    const bb_keyframes *kf = &sprites->keyframes;

    int background = bb_keyframes_background_index(kf, song_time);
    if (background != sprites->background_index) {
        if (sprites->background_primed) {
            sprites->transitions++;
        }
        sprites->background_primed = 1;
        if (sprites->background) {
            SDL_DestroyTexture(sprites->background);
            sprites->background = NULL;
        }
        sprites->background_index = background;
        if (background >= 0) {
            char path[BB_SPRITE_PATH];
            snprintf(path, sizeof(path), "%s/%s", sprites->image_dir, kf->background[background].file);
            sprites->background = open_texture(renderer, path);
        }
    }
    draw_background(sprites, renderer, width, height);

    int loop = bb_keyframes_loop_index(kf, song_time);
    if (loop != sprites->loop_index) {
        /* A new act/sheet: tell the front end so it can blink over the load. */
        if (sprites->loop_primed) {
            sprites->transitions++;
        }
        sprites->loop_primed = 1;
        if (sprites->sheet) {
            SDL_DestroyTexture(sprites->sheet);
            sprites->sheet = NULL;
        }
        sprites->loop_index = loop;
        if (loop >= 0) {
            const bb_kf_loop *entry = &kf->loops[loop];
            char path[BB_SPRITE_PATH];
            snprintf(path, sizeof(path), "%s/%s", sprites->image_dir, entry->file);
            sprites->sheet = open_texture(renderer, path);
            sprites->sheet_cols = entry->cols;
            sprites->sheet_rows = entry->rows;
            sprites->sheet_total = entry->total;
            int texture_w = 0;
            int texture_h = 0;
            if (sprites->sheet && SDL_QueryTexture(sprites->sheet, NULL, NULL, &texture_w, &texture_h) == 0) {
                snprintf(sprites->status, sizeof(sprites->status), "%s %dx%d grid=%dx%d frame=%d", entry->file,
                         texture_w, texture_h, entry->cols, entry->rows, entry->total);
            } else {
                snprintf(sprites->status, sizeof(sprites->status), "%s LOAD FAILED: %s", entry->file,
                         IMG_GetError());
            }
        }
    }
    if (loop >= 0) {
        double elapsed = song_time - (sprites->end_loop ? sprites->end_start : sprites->anim_start);
        double span = sprites->end_loop ? sprites->end_cycle : sprites->anim_span;
        draw_sheet(sprites, renderer, &kf->loops[loop], song_time, elapsed, span, sprites->end_loop, width, height);
    }

    /* A miss drains the picture: the art goes grey until the next hit lands.
     * SDL2's renderer cannot desaturate a texture, so the wash approximates it;
     * the frozen frame comes from the front end handing us a stopped clock. */
    if (sprites->frozen) {
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, 130, 130, 138, 165);
        SDL_Rect shade = { 0, 0, width, height };
        SDL_RenderFillRect(renderer, &shade);
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    }
}
