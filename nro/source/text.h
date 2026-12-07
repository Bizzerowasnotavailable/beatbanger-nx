/* Vector text for the Switch front end.
 *
 * The font is a printable-ASCII subset of Roboto Bold embedded in the NRO and
 * rasterised with stb_truetype, so the UI is smooth at every size instead of
 * being scaled from a 5x7 bitmap. The engine's bitmap font stays as the
 * fallback if the face ever fails to load.
 */
#ifndef BB_TEXT_H
#define BB_TEXT_H

#include <SDL2/SDL.h>

/* Builds the glyph cache. Call once, after the renderer exists. */
int bb_text_init(SDL_Renderer *renderer);
void bb_text_shutdown(void);

/* `scale` keeps the meaning it had with the bitmap font (1 = a 7 px cell), so
 * existing layouts keep their proportions. `y` is the top of the em box. */
void bb_text_draw(SDL_Renderer *renderer, int x, int y, int scale, const char *text, SDL_Color color);
int bb_text_width(const char *text, int scale);

#endif
