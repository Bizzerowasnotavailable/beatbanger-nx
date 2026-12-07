/* Arena allocation and small string helpers. */
#include "bb.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void bb_arena_init(bb_arena *arena, size_t cap)
{
    size_t want = cap ? cap : (1u << 20);
    arena->base = (uint8_t *)malloc(want);
    arena->cap = arena->base ? want : 0;
    arena->used = 0;
}

void bb_arena_reset(bb_arena *arena)
{
    arena->used = 0;
}

void bb_arena_destroy(bb_arena *arena)
{
    free(arena->base);
    arena->base = NULL;
    arena->cap = 0;
    arena->used = 0;
}

void *bb_alloc(bb_arena *arena, size_t size)
{
    size_t aligned = (size + 7u) & ~(size_t)7u;
    if (!arena->base || arena->used + aligned > arena->cap) {
        return NULL;
    }
    void *ptr = arena->base + arena->used;
    arena->used += aligned;
    memset(ptr, 0, size);
    return ptr;
}

char *bb_strndup(bb_arena *arena, const char *text, size_t len)
{
    char *copy = (char *)bb_alloc(arena, len + 1);
    if (!copy) {
        return NULL;
    }
    memcpy(copy, text, len);
    copy[len] = '\0';
    return copy;
}

char *bb_strdup(bb_arena *arena, const char *text)
{
    if (!text) {
        return NULL;
    }
    return bb_strndup(arena, text, strlen(text));
}

char *bb_aprintf(bb_arena *arena, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    int needed = vsnprintf(NULL, 0, fmt, args);
    va_end(args);
    if (needed < 0) {
        return NULL;
    }
    char *buffer = (char *)bb_alloc(arena, (size_t)needed + 1);
    if (!buffer) {
        return NULL;
    }
    va_start(args, fmt);
    vsnprintf(buffer, (size_t)needed + 1, fmt, args);
    va_end(args);
    return buffer;
}

char *bb_read_text(bb_arena *arena, const char *path, size_t *out_len)
{
    FILE *handle = fopen(path, "rb");
    if (!handle) {
        return NULL;
    }

    /* Always stream until EOF. fseek/ftell are unreliable on some homebrew
     * filesystem backends, and an exact-length read is not a short read. */
    size_t capacity = 64u << 10;
    size_t used = 0;
    char *buffer = (char *)malloc(capacity);
    if (!buffer) {
        fclose(handle);
        return NULL;
    }
    for (;;) {
        if (used + (8u << 10) > capacity) {
            size_t grown = capacity * 2;
            char *bigger = (char *)realloc(buffer, grown);
            if (!bigger) {
                free(buffer);
                fclose(handle);
                return NULL;
            }
            buffer = bigger;
            capacity = grown;
        }
        size_t chunk = fread(buffer + used, 1, 8u << 10, handle);
        used += chunk;
        if (chunk == 0) {
            break;
        }
    }
    fclose(handle);

    char *copy = (char *)bb_alloc(arena, used + 1);
    if (!copy) {
        free(buffer);
        return NULL;
    }
    memcpy(copy, buffer, used);
    copy[used] = '\0';
    free(buffer);
    if (out_len) {
        *out_len = used;
    }
    return copy;
}
