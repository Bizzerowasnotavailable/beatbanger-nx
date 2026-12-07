/* Reads the manifest that bbforge writes next to the staged game data and
 * verifies every recorded file. This is the "your own game files" gate: the
 * application refuses to run on data it did not stage from a real install. */
#include "bb.h"

#include <stdio.h>
#include <string.h>

int bb_manifest_load(bb_arena *arena, const char *path, bb_manifest *out)
{
    memset(out, 0, sizeof(*out));
    size_t length = 0;
    char *text = bb_read_text(arena, path, &length);
    if (!text) {
        return -1;
    }
    bb_value *root = bb_parse(arena, text, length);
    if (!root) {
        return -2;
    }

    out->format = bb_vint(bb_obj_get(root, "format"), 0);
    out->engine = bb_vstr(bb_obj_get(root, "engine"), "");
    out->total_bytes = (unsigned long long)bb_vnum(bb_obj_get(root, "total_bytes"), 0.0);
    if (out->format != BB_MANIFEST_FORMAT) {
        return -3;
    }

    const bb_value *levels = bb_obj_get(root, "levels");
    size_t level_count = bb_arr_len(levels);
    out->levels = (bb_manifest_level *)bb_alloc(arena, sizeof(bb_manifest_level) * (level_count ? level_count : 1));
    if (!out->levels) {
        return -4;
    }
    out->level_count = (int)level_count;
    for (size_t i = 0; i < level_count; i++) {
        const bb_value *node = bb_arr_at(levels, i);
        bb_manifest_level *level = &out->levels[i];
        level->id = bb_vstr(bb_obj_get(node, "id"), "");
        level->dir = bb_vstr(bb_obj_get(node, "dir"), "");
        level->title = bb_vstr(bb_obj_get(node, "title"), "");
        level->character = bb_vstr(bb_obj_get(node, "character"), "");
        level->song = bb_vstr(bb_obj_get(node, "song"), "");
        level->song_offset = bb_vnum(bb_obj_get(node, "song_offset"), 0.0);
        level->note_offset = bb_vnum(bb_obj_get(node, "note_offset"), 0.0);
        level->charts = bb_obj_get(node, "charts");
    }

    const bb_value *files = bb_obj_get(root, "files");
    size_t file_count = bb_arr_len(files);
    out->files = (bb_manifest_file *)bb_alloc(arena, sizeof(bb_manifest_file) * (file_count ? file_count : 1));
    if (!out->files) {
        return -4;
    }
    out->file_count = (int)file_count;
    for (size_t i = 0; i < file_count; i++) {
        const bb_value *node = bb_arr_at(files, i);
        bb_manifest_file *file = &out->files[i];
        file->path = bb_vstr(bb_obj_get(node, "path"), "");
        file->size = (unsigned long long)bb_vnum(bb_obj_get(node, "size"), 0.0);
        file->sha256 = bb_vstr(bb_obj_get(node, "sha256"), "");
    }
    return 0;
}

int bb_manifest_verify(const bb_manifest *manifest, const char *root, int *checked)
{
    int failures = 0;
    if (checked) {
        *checked = 0;
    }
    char path[1024];
    for (int i = 0; i < manifest->file_count; i++) {
        const bb_manifest_file *file = &manifest->files[i];
        uint8_t digest[32];
        char hex[65];
        snprintf(path, sizeof(path), "%s/%s", root, file->path);
        if (bb_sha256_file(path, digest) != 0) {
            failures++;
            continue;
        }
        bb_hex(digest, sizeof(digest), hex, sizeof(hex));
        if (strcmp(hex, file->sha256) != 0) {
            failures++;
            continue;
        }
        if (checked) {
            (*checked)++;
        }
    }
    return failures;
}
