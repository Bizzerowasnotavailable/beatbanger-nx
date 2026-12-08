/* SDL2 side of the keyframes milestone: backgrounds, camera and the sprite
 * sheet loop. One sheet is kept on the GPU at a time; a sheet is ~22 MB, so
 * caching every loop of a level would not fit on the Switch.
 */
#ifndef BB_SPRITES_H
#define BB_SPRITES_H

#include <SDL2/SDL.h>

#include "bb.h"

#define BB_SPRITE_PATH 768

typedef struct {
    bb_keyframes keyframes;
    char image_dir[BB_SPRITE_PATH];
    int loaded;
    int loop_index; /* loop whose sheet is resident, -1 for none */
    SDL_Texture *sheet;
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
