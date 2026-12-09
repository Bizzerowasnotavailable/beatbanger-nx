/* SDL2 side of the keyframes milestone: backgrounds, camera and the sprite
 * sheet loop. One sheet is kept on the GPU at a time; a sheet is ~22 MB, so
 * caching every loop of a level would not fit on the Switch.
 */
#ifndef BB_SPRITES_H
#define BB_SPRITES_H

#include <SDL2/SDL.h>

#include "bb.h"

#define BB_SPRITE_PATH 768

/* One sheet decode running off the render thread. The worker turns the PNG
 * into a surface; the render thread uploads it when the act changes. */
typedef struct {
    SDL_Thread *thread;
    SDL_mutex *lock;
    int busy;  /* worker is still decoding */
    int ready; /* surface is decoded and waiting for the upload */
    int index; /* loop the surface belongs to */
    Uint32 format; /* renderer texture format the worker converts to */
    char path[BB_SPRITE_PATH];
    SDL_Surface *surface;
} bb_sheet_job;

/* A big sheet is copied to the GPU in slices, so one act change cannot eat a
 * whole frame. The sheet appears when the last slice lands. */
typedef struct {
    SDL_Surface *surface;
    SDL_Texture *texture;
    int index; /* loop the surface belongs to */
    Uint32 started; /* SDL ticks when the upload began */
    int rows_done;
    int rows_step;
    int width;
    int height;
} bb_sheet_upload;

/* A sheet that is already on the GPU, waiting for its act. */
typedef struct {
    SDL_Texture *texture;
    int index;
    char file[BB_SPRITE_PATH];
    int cols;
    int rows;
    int total;
    int width;
    int height;
} bb_sheet_ready;

typedef struct {
    bb_keyframes keyframes;
    char image_dir[BB_SPRITE_PATH];
    int loaded;
    int loop_index; /* loop whose sheet is resident, -1 for none */
    SDL_Texture *sheet;
    char sheet_file[BB_SPRITE_PATH]; /* file the resident sheet came from */
    int sheet_w;                     /* resident texture size, cached */
    int sheet_h;
    int pending_loop;                /* act whose sheet is still on its way */
    bb_sheet_job job;
    bb_sheet_upload upload;
    bb_sheet_ready ready; /* next act's sheet, already uploaded */
    int sheet_cols;
    int sheet_rows;
    int sheet_total;
    int background_index;
    SDL_Texture *background;
    int frozen; /* a miss is showing: grey the art out */
    double anim_start; /* when the current note's cycle began */
    double anim_span;  /* how long that cycle lasts: the gap to the next note */
    int end_loop;      /* chart is over: cycle the sheet without notes */
    double end_start;  /* clock value when the ending loop began */
    double end_cycle;  /* seconds for one full sheet cycle while ending */
    int transitions;   /* scene switches after the first draw (loops/backgrounds) */
    int loop_primed;
    int background_primed;
    char status[192]; /* last sheet change, for the boot log */
} bb_sprites;

/* Reads config/keyframes.cfg under `level_dir`. Returns the loop count, or -1
 * when the level has no keyframes file (play continues without a picture). */
int bb_sprites_load(bb_sprites *sprites, bb_arena *arena, SDL_Renderer *renderer, const char *level_dir);
void bb_sprites_unload(bb_sprites *sprites);

/* Draws the background and the active sheet frame behind the play field. */
void bb_sprites_draw(bb_sprites *sprites, SDL_Renderer *renderer, double song_time, int width, int height);
/* Starts a full sheet cycle at `start` that lasts `span` seconds: called for
 * every landed note, so the art only moves when the player hits. */
void bb_sprites_note_hit(bb_sprites *sprites, double start, double span);
/* The chart is over: keep the current sheet cycling at a natural rate until
 * the play view closes, even when the last note was missed and nothing is
 * left to unfreeze the art. */
void bb_sprites_end_start(bb_sprites *sprites, double start, double cycle);

#endif /* BB_SPRITES_H */
