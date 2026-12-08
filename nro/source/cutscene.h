/* Photo-and-audio cutscenes for the pre-song and post-song scripts.
 *
 * Every level ships cutscene/pre/script.cfg and cutscene/post/script.cfg: an
 * ordered list of 1280x720 panels, each with optional dialogue, a speaker and
 * one or more OGG clips from cutscene/audio. This module parses that list,
 * draws a panel and plays its audio; the front end drives advancing.
 */
#ifndef BB_CUTSCENE_H
#define BB_CUTSCENE_H

#include <SDL2/SDL.h>

#define BB_CUTSCENE_MAX_LINES 64
#define BB_CUTSCENE_MAX_AUDIO 6
#define BB_CUTSCENE_TEXT      640
#define BB_CUTSCENE_PATH      768

typedef struct {
    char image[128];  /* shots/<image> */
    char character[64];
    char dialogue[BB_CUTSCENE_TEXT]; /* markup already stripped */
    int audio_count;
    char audio[BB_CUTSCENE_MAX_AUDIO][128]; /* audio/<file> */
} bb_cutscene_line;

typedef struct {
    bb_cutscene_line lines[BB_CUTSCENE_MAX_LINES];
    int count;
    int index;
    int post;
    char dir[BB_CUTSCENE_PATH]; /* <level root>/<level dir> */
    SDL_Texture *texture;
    double shown_at;
} bb_cutscene;

void bb_cutscene_init(bb_cutscene *c);
void bb_cutscene_free(bb_cutscene *c);

/* Loads cutscene/<pre|post>/script.cfg for a level. Returns 0 when the script
 * exists and has at least one panel. */
int bb_cutscene_load(bb_cutscene *c, const char *level_dir, int post);

/* Shows a panel: loads its image and starts its audio. */
void bb_cutscene_show(bb_cutscene *c, SDL_Renderer *renderer, int index);

void bb_cutscene_draw(bb_cutscene *c, SDL_Renderer *renderer, int width, int height);

#endif
