/* Backgrounds, camera and sprite sheets for the play view. */
#include "sprites.h"

#include <SDL2/SDL_image.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

void bb_log(const char *fmt, ...);
void bb_log_debug(const char *fmt, ...);

static SDL_Texture *open_texture(SDL_Renderer *renderer, const char *path)
{
    if (!path || !path[0]) {
        return NULL;
    }
    return IMG_LoadTexture(renderer, path);
}

/* ------------------------------------------------------- background sheet load */

/* The screen is 1280 wide and the camera zooms at most about 1.7x, so a sheet
 * wider than this only costs memory and upload time. */
#define BB_SHEET_MAX_W 2560

static SDL_Surface *sheet_scale_down(SDL_Surface *surface)
{
    if (!surface || surface->w <= BB_SHEET_MAX_W) {
        return surface;
    }
    int width = BB_SHEET_MAX_W;
    int height = surface->h * width / surface->w;
    if (height < 1) {
        height = 1;
    }
    SDL_Surface *scaled = SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, surface->format->format);
    if (!scaled) {
        return surface;
    }
    if (SDL_SoftStretchLinear(surface, NULL, scaled, NULL) != 0) {
        SDL_FreeSurface(scaled);
        return surface;
    }
    SDL_FreeSurface(surface);
    return scaled;
}

/* Decodes one sheet off the render thread. IMG_Load only builds a surface, so
 * the renderer is never touched here; the upload happens on the main thread
 * when the act changes. The worker runs at low priority so the song keeps its
 * frame rate while the next act is prepared. */
static int sheet_worker(void *data)
{
    bb_sprites *sprites = (bb_sprites *)data;
    char path[BB_SPRITE_PATH];
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_LOW);
    SDL_LockMutex(sprites->job.lock);
    memcpy(path, sprites->job.path, sizeof(path));
    Uint32 format = sprites->job.format;
    SDL_UnlockMutex(sprites->job.lock);

    Uint32 decode_started = SDL_GetTicks();
    SDL_Surface *surface = IMG_Load(path);
    if (surface && surface->format->format != format) {
        /* Convert here, not on the render thread: the upload then only copies. */
        SDL_Surface *converted = SDL_ConvertSurfaceFormat(surface, format, 0);
        SDL_FreeSurface(surface);
        surface = converted;
    }
    surface = sheet_scale_down(surface);
    bb_log_debug("sheet: %s decoded in %.2fs (%dx%d)", path, (SDL_GetTicks() - decode_started) / 1000.0,
           surface ? surface->w : 0, surface ? surface->h : 0);

    SDL_LockMutex(sprites->job.lock);
    sprites->job.surface = surface;
    sprites->job.ready = 1;
    sprites->job.busy = 0;
    SDL_UnlockMutex(sprites->job.lock);
    return 0;
}

/* Stops the worker and drops whatever it produced. */
static void sheet_job_free(bb_sprites *sprites)
{
    if (sprites->job.thread) {
        SDL_WaitThread(sprites->job.thread, NULL);
        sprites->job.thread = NULL;
    }
    if (sprites->job.lock) {
        SDL_LockMutex(sprites->job.lock);
    }
    if (sprites->job.surface) {
        SDL_FreeSurface(sprites->job.surface);
        sprites->job.surface = NULL;
    }
    sprites->job.busy = 0;
    sprites->job.ready = 0;
    sprites->job.index = -1;
    if (sprites->job.lock) {
        SDL_UnlockMutex(sprites->job.lock);
    }
}

static int sheet_job_busy_for(bb_sprites *sprites, int index)
{
    if (!sprites->job.lock) {
        return 0;
    }
    SDL_LockMutex(sprites->job.lock);
    int busy = sprites->job.busy && sprites->job.index == index;
    SDL_UnlockMutex(sprites->job.lock);
    return busy;
}

static int sheet_job_pending(bb_sprites *sprites)
{
    if (!sprites->job.lock) {
        return 0;
    }
    SDL_LockMutex(sprites->job.lock);
    int pending = sprites->job.busy || sprites->job.ready;
    SDL_UnlockMutex(sprites->job.lock);
    return pending;
}

static void sheet_job_start(bb_sprites *sprites, int index, const char *path)
{
    if (!sprites->job.lock || sheet_job_pending(sprites)) {
        return;
    }
    if (sprites->job.thread) {
        SDL_WaitThread(sprites->job.thread, NULL);
        sprites->job.thread = NULL;
    }
    SDL_LockMutex(sprites->job.lock);
    sprites->job.index = index;
    snprintf(sprites->job.path, sizeof(sprites->job.path), "%s", path);
    sprites->job.busy = 1;
    SDL_UnlockMutex(sprites->job.lock);
    sprites->job.thread = SDL_CreateThreadWithStackSize(sheet_worker, "bb-sheet", 512 * 1024, sprites);
    if (!sprites->job.thread) {
        SDL_LockMutex(sprites->job.lock);
        sprites->job.busy = 0;
        SDL_UnlockMutex(sprites->job.lock);
    }
}

/* Takes the decoded surface, whatever act it belongs to. */
static SDL_Surface *sheet_job_take_any(bb_sprites *sprites, int *index)
{
    if (!sprites->job.lock) {
        return NULL;
    }
    SDL_Surface *surface = NULL;
    SDL_LockMutex(sprites->job.lock);
    if (sprites->job.ready) {
        surface = sprites->job.surface;
        *index = sprites->job.index;
        sprites->job.surface = NULL;
        sprites->job.ready = 0;
        sprites->job.index = -1;
    }
    SDL_UnlockMutex(sprites->job.lock);
    return surface;
}

/* Starts decoding the act after the one that is already prepared. */
static void sheet_preload_next(bb_sprites *sprites, double song_time)
{
    const bb_keyframes *kf = &sprites->keyframes;
    if (sprites->upload.texture || sheet_job_pending(sprites)) {
        return;
    }
    /* With a sheet already waiting, look past it so the pipeline stays full:
     * current act on screen, next act in `ready`, the one after decoding. */
    double after = song_time;
    if (sprites->ready.texture) {
        int index = sprites->ready.index;
        if (index >= 0 && index < kf->loop_count) {
            after = kf->loops[index].timestamp;
        }
    }
    int next = -1;
    for (int i = 0; i < kf->loop_count; i++) {
        if (kf->loops[i].timestamp > after) {
            next = i;
            break;
        }
    }
    if (next < 0 || next == sprites->loop_index) {
        return;
    }
    /* The sheet on screen already holds this file: the swap reuses it. */
    if (sprites->sheet && strcmp(kf->loops[next].file, sprites->sheet_file) == 0) {
        return;
    }
    char path[BB_SPRITE_PATH];
    snprintf(path, sizeof(path), "%s/%s", sprites->image_dir, kf->loops[next].file);
    sheet_job_start(sprites, next, path);
}

/* ------------------------------------------------------------ sheet upload */

static void sheet_ready_free(bb_sprites *sprites)
{
    if (sprites->ready.texture) {
        SDL_DestroyTexture(sprites->ready.texture);
    }
    memset(&sprites->ready, 0, sizeof(sprites->ready));
}

static void sheet_upload_free(bb_sprites *sprites)
{
    if (sprites->upload.texture) {
        SDL_DestroyTexture(sprites->upload.texture);
    }
    if (sprites->upload.surface) {
        SDL_FreeSurface(sprites->upload.surface);
    }
    memset(&sprites->upload, 0, sizeof(sprites->upload));
}

static void sheet_upload_begin(bb_sprites *sprites, SDL_Renderer *renderer, SDL_Surface *surface, int index)
{
    sheet_upload_free(sprites);
    SDL_Texture *texture = SDL_CreateTexture(renderer, surface->format->format, SDL_TEXTUREACCESS_STATIC,
                                             surface->w, surface->h);
    if (!texture) {
        SDL_FreeSurface(surface);
        return;
    }
    /* Match IMG_LoadTexture: blend the sheet's alpha instead of drawing the
     * raw pixels, or cut-out areas turn into solid blocks. */
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    sprites->upload.surface = surface;
    sprites->upload.texture = texture;
    sprites->upload.index = index;
    sprites->upload.started = SDL_GetTicks();
    sprites->upload.rows_done = 0;
    sprites->upload.rows_step = surface->h / 12;
    sprites->upload.width = surface->w;
    sprites->upload.height = surface->h;
    if (sprites->upload.rows_step < 1) {
        sprites->upload.rows_step = 1;
    }
}

/* Copies one slice. The finished sheet waits in `ready` for its act. */
static void sheet_upload_step(bb_sprites *sprites)
{
    bb_sheet_upload *up = &sprites->upload;
    if (!up->texture || !up->surface) {
        return;
    }
    int rows = up->surface->h - up->rows_done;
    if (rows > up->rows_step) {
        rows = up->rows_step;
    }
    SDL_Rect rect = { 0, up->rows_done, up->surface->w, rows };
    Uint8 *pixels = (Uint8 *)up->surface->pixels + (size_t)up->rows_done * (size_t)up->surface->pitch;
    if (SDL_UpdateTexture(up->texture, &rect, pixels, up->surface->pitch) != 0) {
        sheet_upload_free(sprites);
        return;
    }
    up->rows_done += rows;
    if (up->rows_done < up->surface->h) {
        return;
    }
    sheet_ready_free(sprites);
    sprites->ready.texture = up->texture;
    sprites->ready.index = up->index;
    sprites->ready.width = up->width;
    sprites->ready.height = up->height;
    if (up->index >= 0 && up->index < sprites->keyframes.loop_count) {
        const bb_kf_loop *entry = &sprites->keyframes.loops[up->index];
        snprintf(sprites->ready.file, sizeof(sprites->ready.file), "%s", entry->file);
        sprites->ready.cols = entry->cols;
        sprites->ready.rows = entry->rows;
        sprites->ready.total = entry->total;
    }
    if (sprites->ready.index == sprites->loop_index) {
        /* The act began while this sheet uploaded: swap it in now. */
        if (sprites->sheet) {
            SDL_DestroyTexture(sprites->sheet);
        }
        sprites->sheet = sprites->ready.texture;
        sprites->sheet_w = sprites->ready.width;
        sprites->sheet_h = sprites->ready.height;
        sprites->sheet_cols = sprites->ready.cols;
        sprites->sheet_rows = sprites->ready.rows;
        sprites->sheet_total = sprites->ready.total;
        snprintf(sprites->sheet_file, sizeof(sprites->sheet_file), "%s", sprites->ready.file);
        sprites->pending_loop = -1;
        memset(&sprites->ready, 0, sizeof(sprites->ready));
    } else if (sprites->ready.index < sprites->loop_index) {
        /* The act already passed: drop it so it cannot block the pipeline. */
        sheet_ready_free(sprites);
    }
    bb_log_debug("sheet: upload %dx%d took %.2fs", up->width, up->height,
           (SDL_GetTicks() - up->started) / 1000.0);
    SDL_FreeSurface(up->surface);
    memset(up, 0, sizeof(*up));
}

/* Render-thread fallback: load a sheet directly when the worker could not. */
static SDL_Texture *open_sheet(bb_sprites *sprites, SDL_Renderer *renderer, const char *file)
{
    char path[BB_SPRITE_PATH];
    snprintf(path, sizeof(path), "%s/%s", sprites->image_dir, file);
    SDL_Texture *texture = open_texture(renderer, path);
    sprites->sheet_w = 0;
    sprites->sheet_h = 0;
    if (texture) {
        SDL_QueryTexture(texture, NULL, NULL, &sprites->sheet_w, &sprites->sheet_h);
    }
    return texture;
}

int bb_sprites_load(bb_sprites *sprites, bb_arena *arena, SDL_Renderer *renderer, const char *level_dir)
{
    if (sprites->job.lock) {
        sheet_job_free(sprites);
        sheet_upload_free(sprites);
        sheet_ready_free(sprites);
        SDL_DestroyMutex(sprites->job.lock);
        sprites->job.lock = NULL;
    }
    memset(sprites, 0, sizeof(*sprites));
    sprites->loop_index = -1;
    sprites->background_index = -1;
    sprites->pending_loop = -1;
    sprites->job.index = -1;

    snprintf(sprites->image_dir, sizeof(sprites->image_dir), "%s/images", level_dir);

    char path[BB_SPRITE_PATH];
    snprintf(path, sizeof(path), "%s/config/keyframes.cfg", level_dir);
    int loops = bb_keyframes_load(arena, path, &sprites->keyframes);
    sprites->loaded = loops >= 0;
    sprites->job.lock = SDL_CreateMutex();
    /* Keep an alpha channel: many sheets are cut-outs, and a format without
     * alpha turns their clear pixels into solid blocks (white backgrounds). */
    sprites->job.format = SDL_PIXELFORMAT_ABGR8888;
    SDL_RendererInfo info;
    if (renderer && SDL_GetRendererInfo(renderer, &info) == 0) {
        for (int i = 0; i < info.num_texture_formats; i++) {
            if (SDL_ISPIXELFORMAT_ALPHA(info.texture_formats[i])) {
                sprites->job.format = info.texture_formats[i];
                break;
            }
        }
    }
    if (loops > 0) {
        /* Decode the first act now: the lead-in before the song hides it. */
        sheet_preload_next(sprites, -1e9);
    }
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
    sheet_job_free(sprites);
    sheet_upload_free(sprites);
    sheet_ready_free(sprites);
    if (sprites->job.lock) {
        SDL_DestroyMutex(sprites->job.lock);
        sprites->job.lock = NULL;
    }
    sprites->sheet = NULL;
    sprites->background = NULL;
    sprites->sheet_file[0] = '\0';
    sprites->sheet_w = 0;
    sprites->sheet_h = 0;
    sprites->pending_loop = -1;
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
    int texture_w = sprites->sheet_w;
    int texture_h = sprites->sheet_h;
    if (!sprites->sheet || texture_w <= 0 || texture_h <= 0) {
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
    /* The countdown before the song runs at a negative time: the background
     * and the camera hold their first key, the first act waits for its own. */
    double clock = song_time < 0.0 ? 0.0 : song_time;

    const bb_keyframes *kf = &sprites->keyframes;

    /* Upload the next act's sheet while the current one plays, one slice per
     * frame, so the swap itself costs nothing. */
    if (sprites->upload.texture) {
        sheet_upload_step(sprites);
    }
    if (!sprites->upload.texture && !sprites->ready.texture) {
        int index = -1;
        SDL_Surface *surface = sheet_job_take_any(sprites, &index);
        if (surface) {
            sheet_upload_begin(sprites, renderer, surface, index);
        }
    }

    int background = bb_keyframes_background_index(kf, clock);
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

    /* The act keys are absolute: during the countdown the first act has not
     * begun yet, which gives its sheet time to decode and upload. */
    int loop = bb_keyframes_loop_index(kf, song_time);
    if (loop != sprites->loop_index) {
        /* A new act/sheet: tell the front end so it can blink over the load. */
        if (sprites->loop_primed) {
            sprites->transitions++;
        }
        sprites->loop_primed = 1;
        sprites->loop_index = loop;
        sprites->pending_loop = -1;
        if (loop >= 0) {
            const bb_kf_loop *entry = &kf->loops[loop];
            /* The same file with the same grid is already on the GPU. */
            int same = sprites->sheet && strcmp(entry->file, sprites->sheet_file) == 0 &&
                       entry->cols == sprites->sheet_cols && entry->rows == sprites->sheet_rows &&
                       entry->total == sprites->sheet_total;
            if (same && sprites->ready.texture && sprites->ready.index == loop) {
                /* The resident sheet already covers this act. */
                sheet_ready_free(sprites);
            }
            if (!same) {
                if (sprites->ready.texture && sprites->ready.index == loop &&
                    strcmp(sprites->ready.file, entry->file) == 0 && sprites->ready.cols == entry->cols &&
                    sprites->ready.rows == entry->rows && sprites->ready.total == entry->total) {
                    /* The preload is already on the GPU: swap it in. */
                    if (sprites->sheet) {
                        SDL_DestroyTexture(sprites->sheet);
                    }
                    sprites->sheet = sprites->ready.texture;
                    sprites->sheet_w = sprites->ready.width;
                    sprites->sheet_h = sprites->ready.height;
                    sprites->sheet_cols = entry->cols;
                    sprites->sheet_rows = entry->rows;
                    sprites->sheet_total = entry->total;
                    snprintf(sprites->sheet_file, sizeof(sprites->sheet_file), "%s", entry->file);
                    memset(&sprites->ready, 0, sizeof(sprites->ready));
                } else if ((sprites->upload.texture && sprites->upload.index == loop) ||
                           sheet_job_busy_for(sprites, loop)) {
                    /* The sheet is on its way: keep the old art until it lands
                     * instead of freezing on a full-size load. */
                    sprites->pending_loop = loop;
                } else {
                    sheet_ready_free(sprites);
                    if (sprites->sheet) {
                        SDL_DestroyTexture(sprites->sheet);
                        sprites->sheet = NULL;
                    }
                    sprites->sheet = open_sheet(sprites, renderer, entry->file);
                    sprites->sheet_cols = entry->cols;
                    sprites->sheet_rows = entry->rows;
                    sprites->sheet_total = entry->total;
                    snprintf(sprites->sheet_file, sizeof(sprites->sheet_file), "%s", entry->file);
                }
                int texture_w = 0;
                int texture_h = 0;
                if (sprites->pending_loop == loop) {
                    snprintf(sprites->status, sizeof(sprites->status), "%s loading in background", entry->file);
                } else if (sprites->sheet && SDL_QueryTexture(sprites->sheet, NULL, NULL, &texture_w, &texture_h) == 0) {
                    snprintf(sprites->status, sizeof(sprites->status), "%s %dx%d grid=%dx%d frame=%d", entry->file,
                             texture_w, texture_h, entry->cols, entry->rows, entry->total);
                } else {
                    snprintf(sprites->status, sizeof(sprites->status), "%s LOAD FAILED: %s", entry->file,
                             IMG_GetError());
                }
            }
        }
    }
    sheet_preload_next(sprites, song_time);
    if (loop >= 0) {
        double elapsed = clock - (sprites->end_loop ? sprites->end_start : sprites->anim_start);
        double span = sprites->end_loop ? sprites->end_cycle : sprites->anim_span;
        draw_sheet(sprites, renderer, &kf->loops[loop], clock, elapsed, span, sprites->end_loop, width, height);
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
