/* Play view recreated from scratch: note highway, receptors, judgement and
 * HUD. Nothing here is taken from the original game's export; it is drawn
 * with SDL2 primitives to match what the game looks like while playing.
 */
#ifndef BB_PLAYVIEW_H
#define BB_PLAYVIEW_H

#include <SDL2/SDL.h>

#include "bb.h"

typedef enum { BB_SCROLL_DOWN = 0, BB_SCROLL_SIDE = 1 } bb_scroll_mode;

typedef struct {
    const bb_chart *chart;
    const uint8_t *judged;
    const bb_chartset *chartset;
    const bb_state *state;
    double song_time;
    double duration;
    int scroll;          /* bb_scroll_mode */
    int last_judgement;  /* BB_JUDGE_*, or BB_JUDGE_COUNT for none */
    double judgement_age;
    int hit_lane;
    double hit_age;
    int miss_lane;
    double miss_age;
    const char *miss_word; /* WHAT!/BOO!/HUH! shown for the lost life */
    int theme;           /* 0 chart colours, 1 shop NEON LANES */
    double note_speed;   /* 1.0 is normal; 2.0 halves the travel time */
    int no_hud;          /* hide hearts, score, stars and progress */
    int no_beatbar;      /* hide only the song progress bar */
} bb_playview;

/* Draws the whole play field in front of the level art. */
void bb_playview_draw(SDL_Renderer *renderer, const bb_playview *view, int width, int height);

#endif /* BB_PLAYVIEW_H */
