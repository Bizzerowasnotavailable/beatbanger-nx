/* Tolerant reader for the game's .cfg dialect.
 *
 * The dialect is object-literal based: unquoted keys, `;` comments (also
 * inside arrays), trailing commas, Godot-style calls such as Color(0,0,0,1)
 * and `[section]` headers. It parses plain JSON too, which is how the staged
 * manifest is read.
 */
#include "bb.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *src;
    size_t len;
    size_t pos;
    bb_arena *arena;
    int depth;
} bb_parser;

static bb_value *parse_value(bb_parser *p);

static void skip_space(bb_parser *p)
{
    while (p->pos < p->len) {
        unsigned char c = (unsigned char)p->src[p->pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f') {
            p->pos++;
            continue;
        }
        if (c == ';' || c == '#') {
            while (p->pos < p->len && p->src[p->pos] != '\n') {
                p->pos++;
            }
            continue;
        }
        break;
    }
}

static bb_value *new_node(bb_parser *p, bb_vtype type)
{
    bb_value *node = (bb_value *)bb_alloc(p->arena, sizeof(*node));
    if (!node) {
        return NULL;
    }
    node->type = type;
    return node;
}

static void append_child(bb_value *parent, bb_value *child)
{
    if (!parent->as.child) {
        parent->as.child = child;
        return;
    }
    bb_value *walk = parent->as.child;
    while (walk->next) {
        walk = walk->next;
    }
    walk->next = child;
}

static char *parse_string_text(bb_parser *p)
{
    char quote = p->src[p->pos++];

    /* Size the buffer per string. Allocating the whole file length here made
     * every key in a large notes.cfg eat the scratch arena. */
    size_t cursor = p->pos;
    while (cursor < p->len) {
        char c = p->src[cursor];
        if (c == '\\' && cursor + 1 < p->len) {
            cursor += 2;
            continue;
        }
        if (c == quote) {
            break;
        }
        cursor++;
    }

    char *buffer = (char *)bb_alloc(p->arena, (cursor - p->pos) + 1);
    if (!buffer) {
        p->pos = (cursor < p->len) ? cursor + 1 : p->len;
        return NULL;
    }

    size_t out = 0;
    while (p->pos < cursor) {
        char c = p->src[p->pos++];
        if (c == '\\' && p->pos < cursor) {
            char esc = p->src[p->pos++];
            switch (esc) {
            case 'n': c = '\n'; break;
            case 't': c = '\t'; break;
            case 'r': c = '\r'; break;
            default: c = esc; break;
            }
        }
        buffer[out++] = c;
    }
    p->pos = (cursor < p->len) ? cursor + 1 : p->len;
    buffer[out] = '\0';
    return buffer;
}

static double parse_number(bb_parser *p)
{
    char buffer[64];
    size_t out = 0;
    if (p->pos < p->len && (p->src[p->pos] == '-' || p->src[p->pos] == '+')) {
        buffer[out++] = p->src[p->pos++];
    }
    while (p->pos < p->len && out + 1 < sizeof(buffer)) {
        char c = p->src[p->pos];
        if (!isdigit((unsigned char)c) && c != '.' && c != 'e' && c != 'E' && c != '-' && c != '+') {
            break;
        }
        buffer[out++] = c;
        p->pos++;
    }
    buffer[out] = '\0';
    return strtod(buffer, NULL);
}

static char *parse_ident(bb_parser *p)
{
    size_t start = p->pos;
    while (p->pos < p->len) {
        char c = p->src[p->pos];
        if (!isalnum((unsigned char)c) && c != '_' && c != '.') {
            break;
        }
        p->pos++;
    }
    if (p->pos == start) {
        return NULL;
    }
    return bb_strndup(p->arena, p->src + start, p->pos - start);
}

static bb_value *parse_array(bb_parser *p)
{
    bb_value *array = new_node(p, BB_V_ARR);
    if (!array) {
        return NULL;
    }
    for (;;) {
        skip_space(p);
        if (p->pos >= p->len) {
            break;
        }
        if (p->src[p->pos] == ']') {
            p->pos++;
            break;
        }
        if (p->src[p->pos] == ',') {
            p->pos++;
            continue;
        }
        bb_value *item = parse_value(p);
        if (!item) {
            char msg[160];
            int snippet = (int)((p->pos + 24 < p->len) ? p->pos : (p->len > 24 ? p->len - 24 : 0));
            snprintf(msg, sizeof(msg), "parse fail: array item at %u near '%.32s'", (unsigned)p->pos,
                     p->src + snippet);
            bb_scan_trace(msg);
            p->pos++;
            continue;
        }
        append_child(array, item);
    }
    return array;
}

static bb_value *parse_object(bb_parser *p)
{
    bb_value *object = new_node(p, BB_V_OBJ);
    if (!object) {
        return NULL;
    }
    for (;;) {
        skip_space(p);
        if (p->pos >= p->len) {
            break;
        }
        char c = p->src[p->pos];
        if (c == '}') {
            p->pos++;
            break;
        }
        if (c == ',') {
            p->pos++;
            continue;
        }

        char *key = NULL;
        if (c == '"' || c == '\'') {
            key = parse_string_text(p);
        } else if (c == '-' || isdigit((unsigned char)c) || c == '.') {
            double index = parse_number(p);
            key = bb_aprintf(p->arena, "%d", (int)index);
        } else {
            key = parse_ident(p);
        }
        if (!key) {
            p->pos++;
            continue;
        }

        skip_space(p);
        if (p->pos < p->len && (p->src[p->pos] == ':' || p->src[p->pos] == '=')) {
            p->pos++;
        }
        bb_value *value = parse_value(p);
        if (!value) {
            char msg[160];
            int snippet = (int)((p->pos + 24 < p->len) ? p->pos : (p->len > 24 ? p->len - 24 : 0));
            snprintf(msg, sizeof(msg), "parse fail: value at %u key=%s near '%.32s'", (unsigned)p->pos, key,
                     p->src + snippet);
            bb_scan_trace(msg);
            continue;
        }
        value->key = key;
        append_child(object, value);
    }
    return object;
}

static bb_value *parse_call(bb_parser *p, const char *name)
{
    /* name( ... ) -> object with "__call" and "__args" */
    bb_value *call = new_node(p, BB_V_OBJ);
    if (!call) {
        return NULL;
    }
    bb_value *label = new_node(p, BB_V_STR);
    if (label) {
        label->key = "__call";
        label->as.string = bb_strdup(p->arena, name);
        append_child(call, label);
    }
    bb_value *args = new_node(p, BB_V_ARR);
    if (args) {
        args->key = "__args";
        append_child(call, args);
        for (;;) {
            skip_space(p);
            if (p->pos >= p->len) {
                break;
            }
            if (p->src[p->pos] == ')') {
                p->pos++;
                break;
            }
            if (p->src[p->pos] == ',') {
                p->pos++;
                continue;
            }
            bb_value *arg = parse_value(p);
            if (!arg) {
                p->pos++;
                continue;
            }
            append_child(args, arg);
        }
    }
    return call;
}

static bb_value *parse_value(bb_parser *p)
{
    skip_space(p);
    if (p->pos >= p->len || p->depth > 48) {
        return NULL;
    }
    p->depth++;
    bb_value *result = NULL;
    char c = p->src[p->pos];

    if (c == '{') {
        p->pos++;
        result = parse_object(p);
    } else if (c == '[') {
        p->pos++;
        result = parse_array(p);
    } else if (c == '"' || c == '\'') {
        char *text = parse_string_text(p);
        result = new_node(p, BB_V_STR);
        if (result) {
            result->as.string = text;
        }
    } else if (c == '-' || isdigit((unsigned char)c) || c == '.') {
        result = new_node(p, BB_V_NUM);
        if (result) {
            result->as.number = parse_number(p);
        }
    } else if (isalpha((unsigned char)c) || c == '_') {
        char *ident = parse_ident(p);
        if (!ident) {
            result = NULL;
        } else if (strcmp(ident, "true") == 0 || strcmp(ident, "false") == 0) {
            result = new_node(p, BB_V_BOOL);
            if (result) {
                result->as.boolean = (ident[0] == 't');
            }
        } else if (strcmp(ident, "null") == 0 || strcmp(ident, "nil") == 0) {
            result = new_node(p, BB_V_NULL);
        } else {
            skip_space(p);
            if (p->pos < p->len && p->src[p->pos] == '(') {
                p->pos++;
                result = parse_call(p, ident);
            } else {
                result = new_node(p, BB_V_STR);
                if (result) {
                    result->as.string = ident;
                }
            }
        }
    }
    p->depth--;
    return result;
}

bb_value *bb_parse(bb_arena *arena, const char *text, size_t length)
{
    if (!text) {
        return NULL;
    }
    bb_parser p = { text, length, 0, arena, 0 };
    skip_space(&p);
    if (p.pos >= p.len) {
        return NULL;
    }
    /* A leading '{' is a JSON document (the staged manifest). A leading '[' is
     * a cfg section header such as [main], never a JSON array: treating it as
     * one swallowed the whole file. */
    if (p.src[p.pos] == '{') {
        return parse_value(&p);
    }

    bb_value *root = new_node(&p, BB_V_OBJ);
    if (!root) {
        return NULL;
    }
    bb_value *section = root;

    while (1) {
        skip_space(&p);
        if (p.pos >= p.len) {
            break;
        }
        char c = p.src[p.pos];
        if (c == '[') {
            p.pos++;
            size_t start = p.pos;
            while (p.pos < p.len && p.src[p.pos] != ']' && p.src[p.pos] != '\n') {
                p.pos++;
            }
            char *name = bb_strndup(arena, text + start, p.pos - start);
            while (p.pos < p.len && p.src[p.pos] != ']') {
                p.pos++;
            }
            if (p.pos < p.len) {
                p.pos++;
            }
            if (!name) {
                continue;
            }
            bb_value *node = new_node(&p, BB_V_OBJ);
            if (!node) {
                break;
            }
            node->key = name;
            append_child(root, node);
            section = node;
            continue;
        }

        size_t key_start = p.pos;
        char *key = NULL;
        if (c == '"' || c == '\'') {
            key = parse_string_text(&p);
        } else {
            while (p.pos < p.len) {
                char k = p.src[p.pos];
                if (!isalnum((unsigned char)k) && k != '_' && k != '-' && k != '.') {
                    break;
                }
                p.pos++;
            }
            if (p.pos == key_start) {
                p.pos++;
                continue;
            }
            key = bb_strndup(arena, text + key_start, p.pos - key_start);
        }
        if (!key) {
            continue;
        }

        skip_space(&p);
        if (p.pos < p.len && (p.src[p.pos] == '=' || p.src[p.pos] == ':')) {
            p.pos++;
        } else {
            continue;
        }
        bb_value *value = parse_value(&p);
        if (!value) {
            continue;
        }
        value->key = key;
        append_child(section, value);
    }
    return root;
}

bb_value *bb_obj_get(const bb_value *object, const char *key)
{
    if (!object || object->type != BB_V_OBJ || !key) {
        return NULL;
    }
    for (bb_value *walk = object->as.child; walk; walk = walk->next) {
        if (walk->key && strcmp(walk->key, key) == 0) {
            return walk;
        }
    }
    return NULL;
}

bb_value *bb_obj_at(const bb_value *object, int index)
{
    if (!object || object->type != BB_V_OBJ || index < 0) {
        return NULL;
    }
    int i = 0;
    for (bb_value *walk = object->as.child; walk; walk = walk->next, i++) {
        if (i == index) {
            return walk;
        }
    }
    return NULL;
}

bb_value *bb_arr_at(const bb_value *array, size_t index)
{
    if (!array || (array->type != BB_V_ARR && array->type != BB_V_OBJ)) {
        return NULL;
    }
    size_t i = 0;
    for (bb_value *walk = array->as.child; walk; walk = walk->next, i++) {
        if (i == index) {
            return walk;
        }
    }
    return NULL;
}

size_t bb_arr_len(const bb_value *array)
{
    if (!array || array->type != BB_V_ARR) {
        return 0;
    }
    size_t n = 0;
    for (bb_value *walk = array->as.child; walk; walk = walk->next) {
        n++;
    }
    return n;
}

size_t bb_obj_len(const bb_value *object)
{
    if (!object || object->type != BB_V_OBJ) {
        return 0;
    }
    size_t n = 0;
    for (bb_value *walk = object->as.child; walk; walk = walk->next) {
        n++;
    }
    return n;
}

const char *bb_vstr(const bb_value *value, const char *fallback)
{
    if (value && value->type == BB_V_STR && value->as.string) {
        return value->as.string;
    }
    return fallback;
}

double bb_vnum(const bb_value *value, double fallback)
{
    if (value && value->type == BB_V_NUM) {
        return value->as.number;
    }
    if (value && value->type == BB_V_BOOL) {
        return value->as.boolean ? 1.0 : 0.0;
    }
    return fallback;
}

int bb_vint(const bb_value *value, int fallback)
{
    return (int)bb_vnum(value, (double)fallback);
}

bb_value *bb_load_config(bb_arena *arena, const char *path)
{
    size_t length = 0;
    char *text = bb_read_text(arena, path, &length);
    if (!text) {
        return NULL;
    }
    bb_value *root = bb_parse(arena, text, length);
    if (!root) {
        return NULL;
    }
    bb_value *main = bb_obj_get(root, "main");
    bb_value *data = main ? bb_obj_get(main, "data") : NULL;
    if (data) {
        return data;
    }
    data = bb_obj_get(root, "data");
    if (data) {
        return data;
    }
    return main ? main : root;
}
