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
    int loop_start_hits; /* hits landed when the current sheet started */
    char status[192]; /* last sheet change, for the boot log */
} bb_sprites;

/* Reads config/keyframes.cfg under `level_dir`. Returns the loop count, or -1
 * when the level has no keyframes file (play continues without a picture). */
int bb_sprites_load(bb_sprites *sprites, bb_arena *arena, SDL_Renderer *renderer, const char *level_dir);
void bb_sprites_unload(bb_sprites *sprites);

/* Draws the background and the active sheet frame behind the play field. */
/* `hits` is the number of notes landed so far: the sheet only advances when
 * one lands, so the art moves with the player instead of the clock. */
void bb_sprites_draw(bb_sprites *sprites, SDL_Renderer *renderer, double song_time, int hits, int width, int height);

#endif /* BB_SPRITES_H */
