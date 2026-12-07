/* Vector text: stb_truetype over an embedded Roboto Bold subset.
 *
 * Each string is rasterised once into a white texture with a coverage alpha
 * channel and cached; colour comes from SDL's texture modulation, so one cache
 * entry serves every colour. The cache is small and least-recently-used, which
 * covers the few static strings per screen and the handful that change during
 * play (score, accuracy) without an atlas per size.
 */
#include "text.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bb.h"

#define TEXT_CACHE_SLOTS 96
#define TEXT_PX_PER_SCALE 11.5f /* matches the cap height of the old 5x7 cell */
#define TEXT_PAD 6

extern const unsigned char bb_font_ttf[];
extern const unsigned int bb_font_ttf_len;

typedef struct {
    char *key;
    int scale;
    SDL_Texture *texture;
    int width;
    int height;
    unsigned long used;
} text_cache;

static stbtt_fontinfo g_font;
static SDL_Renderer *g_renderer;
static int g_ready;
static unsigned long g_tick;
static text_cache g_cache[TEXT_CACHE_SLOTS];

#define TEXT_FALLBACK(text, scale) ((int)strlen(text) * (BB_FONT_W + 1) * (scale))

static void bitmap_text(SDL_Renderer *renderer, int x, int y, int scale, const char *text, SDL_Color color)
{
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

int bb_text_init(SDL_Renderer *renderer)
{
    g_renderer = renderer;
    g_ready = 0;
    memset(g_cache, 0, sizeof(g_cache));
    int offset = stbtt_GetFontOffsetForIndex(bb_font_ttf, 0);
    if (offset < 0 || !stbtt_InitFont(&g_font, bb_font_ttf, offset)) {
        return -1;
    }
    g_ready = 1;
    return 0;
}

void bb_text_shutdown(void)
{
    for (int i = 0; i < TEXT_CACHE_SLOTS; i++) {
        if (g_cache[i].texture) {
            SDL_DestroyTexture(g_cache[i].texture);
        }
        free(g_cache[i].key);
        g_cache[i].texture = NULL;
        g_cache[i].key = NULL;
    }
    g_ready = 0;
}

static float scale_for(int scale)
{
    return stbtt_ScaleForPixelHeight(&g_font, scale * TEXT_PX_PER_SCALE);
}

/* The old bitmap font put its ink flush with `y`; a vector face hangs the cap
 * height below the em box top, so every string would sit a few pixels too low.
 * Shift the box up by ascent minus cap height and the layouts line up again
 * (the lane glyphs on the notes, the pause rows, every line of text). */
static int top_offset(int scale)
{
    enum { OFFSET_CACHE = 32 };
    static int cached[OFFSET_CACHE];
    static int known[OFFSET_CACHE];
    if (scale > 0 && scale < OFFSET_CACHE && known[scale]) {
        return cached[scale];
    }

    float s = scale_for(scale);
    int x0, y0, x1, y1;
    stbtt_GetCodepointBitmapBox(&g_font, 'H', s, s, &x0, &y0, &x1, &y1);
    int ascent_units, descent_units, gap_units;
    stbtt_GetFontVMetrics(&g_font, &ascent_units, &descent_units, &gap_units);
    int ascent = (int)ceilf((float)ascent_units * s);
    int offset = -y0 - ascent - TEXT_PAD;
    if (scale > 0 && scale < OFFSET_CACHE) {
        cached[scale] = offset;
        known[scale] = 1;
    }
    return offset;
}

int bb_text_width(const char *text, int scale)
{
    if (!text || !*text || scale <= 0) {
        return 0;
    }
    if (!g_ready) {
        return TEXT_FALLBACK(text, scale);
    }
    float s = scale_for(scale);
    float width = 0.0f;
    int previous = 0;
    for (const unsigned char *cursor = (const unsigned char *)text; *cursor; cursor++) {
        int advance, bearing;
        if (previous) {
            width += (float)stbtt_GetCodepointKernAdvance(&g_font, previous, *cursor) * s;
        }
        stbtt_GetCodepointHMetrics(&g_font, *cursor, &advance, &bearing);
        width += (float)advance * s;
        previous = *cursor;
    }
    return (int)ceilf(width);
}

/* Rasterise a string into a white-on-transparent texture holding `text`. */
static SDL_Texture *bake(SDL_Renderer *renderer, const char *text, int scale, int *out_w, int *out_h)
{
    float s = scale_for(scale);
    int ascent_units, descent_units, gap_units;
    stbtt_GetFontVMetrics(&g_font, &ascent_units, &descent_units, &gap_units);
    int ascent = (int)ceilf((float)ascent_units * s);
    int descent = (int)ceilf((float)-descent_units * s);
    int baseline = ascent + TEXT_PAD;
    int width = bb_text_width(text, scale) + TEXT_PAD * 2;
    int height = baseline + descent + TEXT_PAD;
    if (width < 1 || height < 1) {
        return NULL;
    }

    unsigned char *coverage = (unsigned char *)calloc((size_t)width * (size_t)height, 1);
    if (!coverage) {
        return NULL;
    }

    int pen = TEXT_PAD;
    int previous = 0;
    for (const unsigned char *cursor = (const unsigned char *)text; *cursor; cursor++) {
        int codepoint = *cursor;
        if (previous) {
            pen += (int)floorf((float)stbtt_GetCodepointKernAdvance(&g_font, previous, codepoint) * s + 0.5f);
        }
        int x0, y0, x1, y1;
        stbtt_GetCodepointBitmapBox(&g_font, codepoint, s, s, &x0, &y0, &x1, &y1);
        int gw = x1 - x0;
        int gh = y1 - y0;
        int gx = pen + x0;
        int gy = baseline + y0;
        if (gw > 0 && gh > 0 && gx >= 0 && gy >= 0 && gx + gw <= width && gy + gh <= height) {
            stbtt_MakeCodepointBitmap(&g_font, coverage + (size_t)gy * (size_t)width + (size_t)gx, gw, gh,
                                      width, s, s, codepoint);
        }
        int advance, bearing;
        stbtt_GetCodepointHMetrics(&g_font, codepoint, &advance, &bearing);
        pen += (int)floorf((float)advance * s + 0.5f);
        previous = codepoint;
    }

    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!surface) {
        free(coverage);
        return NULL;
    }
    SDL_LockSurface(surface);
    for (int y = 0; y < height; y++) {
        Uint32 *row = (Uint32 *)((Uint8 *)surface->pixels + (size_t)y * (size_t)surface->pitch);
        const unsigned char *src = coverage + (size_t)y * (size_t)width;
        for (int x = 0; x < width; x++) {
            row[x] = SDL_MapRGBA(surface->format, 255, 255, 255, src[x]);
        }
    }
    SDL_UnlockSurface(surface);

    SDL_Texture *texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_FreeSurface(surface);
    free(coverage);
    if (texture) {
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
        *out_w = width;
        *out_h = height;
    }
    return texture;
}

static text_cache *cache_lookup(const char *text, int scale)
{
    g_tick++;
    text_cache *oldest = &g_cache[0];
    for (int i = 0; i < TEXT_CACHE_SLOTS; i++) {
        text_cache *entry = &g_cache[i];
        if (entry->key && entry->scale == scale && strcmp(entry->key, text) == 0) {
            entry->used = g_tick;
            return entry;
        }
        if (!entry->key) {
            oldest = entry;
            break;
        }
        if (entry->used < oldest->used) {
            oldest = entry;
        }
    }

    if (oldest->texture) {
        SDL_DestroyTexture(oldest->texture);
        oldest->texture = NULL;
    }
    free(oldest->key);
    oldest->key = NULL;

    size_t len = strlen(text);
    char *key = (char *)malloc(len + 1);
    if (!key) {
        return NULL;
    }
    memcpy(key, text, len + 1);
    int width = 0, height = 0;
    SDL_Texture *texture = bake(g_renderer, text, scale, &width, &height);
    if (!texture) {
        free(key);
        return NULL;
    }
    oldest->key = key;
    oldest->scale = scale;
    oldest->texture = texture;
    oldest->width = width;
    oldest->height = height;
    oldest->used = g_tick;
    return oldest;
}

void bb_text_draw(SDL_Renderer *renderer, int x, int y, int scale, const char *text, SDL_Color color)
{
    if (!text || !*text || scale <= 0) {
        return;
    }
    if (!g_ready) {
        bitmap_text(renderer, x, y, scale, text, color);
        return;
    }

    text_cache *entry = cache_lookup(text, scale);
    if (!entry) {
        bitmap_text(renderer, x, y, scale, text, color);
        return;
    }

    SDL_SetTextureColorMod(entry->texture, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(entry->texture, color.a);
    SDL_Rect dst = { x, y + top_offset(scale), entry->width, entry->height };
    SDL_RenderCopy(renderer, entry->texture, NULL, &dst);
    SDL_SetTextureColorMod(entry->texture, 255, 255, 255);
    SDL_SetTextureAlphaMod(entry->texture, 255);
}
