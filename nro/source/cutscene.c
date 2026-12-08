#include "cutscene.h"

#include <SDL2/SDL_image.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio.h"
#include "text.h"

void bb_log(const char *fmt, ...);

static const char *skip_space(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        p++;
    }
    return p;
}

/* End of the object/array that starts at `open`, respecting JSON strings. */
static const char *match_close(const char *open, char a, char b)
{
    int depth = 0;
    int quoted = 0;
    for (const char *p = open; *p; p++) {
        if (quoted) {
            if (*p == '\\' && p[1]) {
                p++;
            } else if (*p == '"') {
                quoted = 0;
            }
            continue;
        }
        if (*p == '"') {
            quoted = 1;
        } else if (*p == a) {
            depth++;
        } else if (*p == b) {
            depth--;
            if (depth == 0) {
                return p;
            }
        }
    }
    return NULL;
}

static int read_string(const char *p, char *out, size_t size)
{
    if (!p || *p != '"') {
        return 0;
    }
    p++;
    size_t used = 0;
    while (*p && *p != '"') {
        char ch = *p;
        if (ch == '\\' && p[1]) {
            p++;
            ch = *p;
            if (ch == 'n') {
                ch = '\n';
            } else if (ch == 't') {
                ch = '\t';
            }
        }
        if (used + 1 < size) {
            out[used++] = ch;
        }
        p++;
    }
    out[used] = '\0';
    return *p == '"';
}

/* `obj` is a temporary, NUL-terminated panel object. */
static void field(const char *obj, const char *key, char *out, size_t size)
{
    char needle[40];
    snprintf(needle, sizeof(needle), "\"%s\"", key);
    out[0] = '\0';
    const char *p = strstr(obj, needle);
    if (!p) {
        return;
    }
    p = strchr(p + strlen(needle), ':');
    if (!p) {
        return;
    }
    read_string(skip_space(p + 1), out, size);
}

/* Dialogue uses BBCode-ish tags ([color=red], [shake limit=1], ...) that this
 * screen does not implement, so they are dropped rather than shown. */
static void strip_markup(const char *in, char *out, size_t size)
{
    size_t used = 0;
    int in_tag = 0;
    for (const char *p = in; *p; p++) {
        if (*p == '[') {
            in_tag = 1;
        } else if (*p == ']') {
            in_tag = 0;
        } else if (!in_tag && used + 1 < size) {
            out[used++] = *p;
        }
    }
    out[used] = '\0';
}

static int parse_script(bb_cutscene *c, const char *script_path)
{
    FILE *file = fopen(script_path, "rb");
    if (!file) {
        return -1;
    }
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    if (size <= 0 || size > (4L << 20)) {
        fclose(file);
        return -1;
    }
    char *text = (char *)malloc((size_t)size + 1);
    if (!text) {
        fclose(file);
        return -1;
    }
    size_t got = fread(text, 1, (size_t)size, file);
    fclose(file);
    text[got] = '\0';

    const char *lines = strstr(text, "lines=");
    if (!lines) {
        free(text);
        return -1;
    }
    const char *array = strchr(lines, '[');
    if (!array) {
        free(text);
        return -1;
    }
    const char *array_end = match_close(array, '[', ']');

    const char *p = array + 1;
    while (*p && c->count < BB_CUTSCENE_MAX_LINES) {
        const char *open = strchr(p, '{');
        if (!open || (array_end && open > array_end)) {
            break;
        }
        const char *close = match_close(open, '{', '}');
        if (!close) {
            break;
        }
        char saved = *close;
        ((char *)close)[0] = '\0';

        bb_cutscene_line *line = &c->lines[c->count];
        memset(line, 0, sizeof(*line));
        field(open, "src", line->image, sizeof(line->image));
        field(open, "character", line->character, sizeof(line->character));
        char raw_dialogue[BB_CUTSCENE_TEXT];
        field(open, "dialogue", raw_dialogue, sizeof(raw_dialogue));
        strip_markup(raw_dialogue, line->dialogue, sizeof(line->dialogue));

        const char *audio = strstr(open, "\"audio\"");
        if (audio) {
            const char *list = strchr(audio, '[');
            if (list && list < close) {
                const char *list_end = match_close(list, '[', ']');
                const char *at = list;
                while (line->audio_count < BB_CUTSCENE_MAX_AUDIO) {
                    const char *path = strstr(at, "\"path\"");
                    if (!path || (list_end && path > list_end) || path > close) {
                        break;
                    }
                    const char *value = strchr(path + 6, ':');
                    if (!value || value > close) {
                        break;
                    }
                    if (read_string(skip_space(value + 1), line->audio[line->audio_count],
                                    sizeof(line->audio[0]))) {
                        line->audio_count++;
                    }
                    at = value + 1;
                }
            }
        }

        ((char *)close)[0] = saved;
        p = close + 1;
        if (line->image[0]) {
            c->count++;
        }
    }

    free(text);
    return c->count > 0 ? 0 : -1;
}

void bb_cutscene_init(bb_cutscene *c)
{
    memset(c, 0, sizeof(*c));
    c->index = -1;
}

void bb_cutscene_free(bb_cutscene *c)
{
    if (c->texture) {
        SDL_DestroyTexture(c->texture);
        c->texture = NULL;
    }
    audio_scene_stop();
    c->count = 0;
    c->index = -1;
}

int bb_cutscene_load(bb_cutscene *c, const char *level_dir, int post)
{
    bb_cutscene_free(c);
    snprintf(c->dir, sizeof(c->dir), "%s", level_dir);
    c->post = post != 0;

    char path[BB_CUTSCENE_PATH + 64];
    snprintf(path, sizeof(path), "%s/cutscene/%s/script.cfg", level_dir, post ? "post" : "pre");
    if (parse_script(c, path) != 0) {
        return -1;
    }
    bb_log("cutscene: %s %d panels", post ? "post" : "pre", c->count);
    return 0;
}

void bb_cutscene_show(bb_cutscene *c, SDL_Renderer *renderer, int index)
{
    if (index < 0 || index >= c->count) {
        return;
    }
    c->index = index;
    const bb_cutscene_line *line = &c->lines[index];

    if (c->texture) {
        SDL_DestroyTexture(c->texture);
        c->texture = NULL;
    }
    char path[BB_CUTSCENE_PATH + 64];
    snprintf(path, sizeof(path), "%s/cutscene/shots/%s", c->dir, line->image);
    c->texture = IMG_LoadTexture(renderer, path);
    if (!c->texture) {
        bb_log("cutscene: image missing %s", path);
    }

    const char *paths[BB_CUTSCENE_MAX_AUDIO];
    char full[BB_CUTSCENE_MAX_AUDIO][BB_CUTSCENE_PATH + 64];
    int count = 0;
    for (int i = 0; i < line->audio_count; i++) {
        snprintf(full[count], sizeof(full[count]), "%s/cutscene/audio/%s", c->dir, line->audio[i]);
        paths[count] = full[count];
        count++;
    }
    if (count > 0 && audio_scene_load(paths, count) == 0) {
        audio_scene_play();
    } else {
        audio_scene_stop();
    }

    c->shown_at = (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency();
    bb_log("cutscene: panel %d/%d %s audio=%d", index + 1, c->count, line->image, count);
}

static void fill(SDL_Renderer *renderer, int x, int y, int w, int h, SDL_Color color)
{
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    SDL_Rect rect = { x, y, w, h };
    SDL_RenderFillRect(renderer, &rect);
}

static void draw_wrapped(SDL_Renderer *renderer, int x, int y, int scale, int max_w, const char *text,
                         SDL_Color color)
{
    char line[512];
    size_t used = 0;
    line[0] = '\0';
    int line_height = scale * 15;
    const char *p = text;
    while (*p) {
        while (*p == ' ') {
            p++;
        }
        if (!*p) {
            break;
        }
        const char *word = p;
        while (*p && *p != ' ') {
            p++;
        }
        char chunk[160];
        size_t len = (size_t)(p - word);
        if (len >= sizeof(chunk)) {
            len = sizeof(chunk) - 1;
        }
        memcpy(chunk, word, len);
        chunk[len] = '\0';

        char candidate[512];
        snprintf(candidate, sizeof(candidate), "%s%s%s", line, used ? " " : "", chunk);
        if (used && bb_text_width(candidate, scale) > max_w) {
            bb_text_draw(renderer, x, y, scale, line, color);
            y += line_height;
            snprintf(line, sizeof(line), "%s", chunk);
            used = len;
        } else {
            snprintf(line, sizeof(line), "%s", candidate);
            used = strlen(line);
        }
        if (*p == ' ') {
            p++;
        }
    }
    if (used) {
        bb_text_draw(renderer, x, y, scale, line, color);
    }
}

void bb_cutscene_draw(bb_cutscene *c, SDL_Renderer *renderer, int width, int height)
{
    fill(renderer, 0, 0, width, height, (SDL_Color){ 0, 0, 0, 255 });
    if (c->texture) {
        SDL_RenderCopy(renderer, c->texture, NULL, NULL);
    }
    if (c->index < 0 || c->index >= c->count) {
        return;
    }
    const bb_cutscene_line *line = &c->lines[c->index];

    int box_y = height - 214;
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    fill(renderer, 0, box_y, width, height - box_y, (SDL_Color){ 5, 5, 10, 205 });
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    fill(renderer, 0, box_y, width, 2, (SDL_Color){ 255, 165, 60, 230 });

    int x = 64;
    int y = box_y + 18;
    if (line->character[0]) {
        bb_text_draw(renderer, x, y, 2, line->character, (SDL_Color){ 255, 165, 60, 255 });
        y += 34;
    } else {
        y += 8;
    }
    if (line->dialogue[0]) {
        draw_wrapped(renderer, x, y, 2, width - 128, line->dialogue, (SDL_Color){ 245, 245, 250, 255 });
    }

    const char *hint = (c->index + 1 >= c->count) ? (c->post ? "A  RESULTS" : "A  START") : "A  NEXT";
    bb_text_draw(renderer, width - 64 - bb_text_width(hint, 2), height - 54, 2, hint,
                 (SDL_Color){ 255, 165, 60, 255 });
    const char *skip = "B  SKIP";
    bb_text_draw(renderer, width - 64 - bb_text_width(skip, 1), height - 28, 1, skip,
                 (SDL_Color){ 150, 150, 170, 255 });

    char counter[32];
    snprintf(counter, sizeof(counter), "%d / %d", c->index + 1, c->count);
    bb_text_draw(renderer, width - 64 - bb_text_width(counter, 1), 24, 1, counter,
                 (SDL_Color){ 170, 170, 182, 255 });
}
