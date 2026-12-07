/* Install discovery, scoped to one folder.
 *
 * The front end hands in sdmc:/switch/beatbanger and nothing else, so booting
 * never walks a full SD card. Inside that folder a few fixed layouts are
 * accepted, no recursion:
 *
 *   switch/beatbanger/data/<pack>/<level>/config/notes.cfg   (normal copy)
 *   switch/beatbanger/Beat Banger/data/...                   (whole folder)
 *   switch/beatbanger/game/data/...                          (renamed folder)
 *   switch/beatbanger/<pack>/<level>/config/notes.cfg        (bare data copy)
 *
 * Existence checks use opendir/fopen instead of stat: some homebrew
 * environments serve directories and files fine but fail stat, and a probe
 * that cannot answer "is this a directory" is useless.
 */
#include "bb.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCAN_PATH_MAX 768

/* Overridden by the Switch front end's boot log; harmless no-op elsewhere. */
__attribute__((weak)) void bb_scan_trace(const char *message)
{
    (void)message;
}

static int dir_exists(const char *path)
{
    DIR *dir = opendir(path);
    if (!dir) {
        return 0;
    }
    closedir(dir);
    return 1;
}

static int file_exists(const char *path)
{
    FILE *handle = fopen(path, "rb");
    if (!handle) {
        return 0;
    }
    fclose(handle);
    return 1;
}

static void log_probe(bb_install *out, const char *path)
{
    if (!path) {
        return;
    }
    size_t used = strlen(out->tried);
    size_t need = strlen(path) + 1;
    if (used + need + 1 >= sizeof(out->tried)) {
        return;
    }
    memcpy(out->tried + used, path, need);
    out->tried[used + need - 1] = '\n';
    out->tried[used + need] = '\0';
}

/* True when `data_root` contains at least one <pack>/<level>/config/notes.cfg. */
static int is_data_tree(const char *data_root)
{
    DIR *packs = opendir(data_root);
    if (!packs) {
        return 0;
    }
    int found = 0;
    struct dirent *pack;
    while (!found && (pack = readdir(packs)) != NULL) {
        if (pack->d_name[0] == '.') {
            continue;
        }
        char pack_path[SCAN_PATH_MAX];
        snprintf(pack_path, sizeof(pack_path), "%s/%s", data_root, pack->d_name);
        DIR *levels = opendir(pack_path);
        if (!levels) {
            continue;
        }
        struct dirent *level;
        while ((level = readdir(levels)) != NULL) {
            if (level->d_name[0] == '.') {
                continue;
            }
            char probe[SCAN_PATH_MAX];
            snprintf(probe, sizeof(probe), "%s/%s/config/notes.cfg", pack_path, level->d_name);
            if (file_exists(probe)) {
                found = 1;
                break;
            }
        }
        closedir(levels);
    }
    closedir(packs);
    return found;
}

static int ogg_ok(const char *path)
{
    FILE *handle = fopen(path, "rb");
    if (!handle) {
        return 0;
    }
    char magic[4];
    size_t read = fread(magic, 1, sizeof(magic), handle);
    fclose(handle);
    return read == 4 && memcmp(magic, "OggS", 4) == 0;
}

/* No executable scan: the engine label comes from an optional manifest. A
 * Godot build embeds its version string hundreds of megabytes into the exe,
 * and reading that on a console SD card is pure boot-time waste. */

static int build_level(bb_arena *arena, bb_arena *scratch, const char *root, const char *pack, const char *name,
                       bb_level *out)
{
    char msg[SCAN_PATH_MAX + 64];
    snprintf(msg, sizeof(msg), "build %s/%s", pack, name);
    bb_scan_trace(msg);

    char level_dir[SCAN_PATH_MAX];
    char path[SCAN_PATH_MAX];
    snprintf(level_dir, sizeof(level_dir), "%s/%s/%s", root, pack, name);
    snprintf(path, sizeof(path), "%s/config/notes.cfg", level_dir);
    if (!file_exists(path)) {
        return 0;
    }

    memset(out, 0, sizeof(*out));
    out->id = bb_strdup(arena, name);
    out->root = bb_strdup(arena, root);
    out->dir = bb_aprintf(arena, "%s/%s", pack, name);
    out->title = bb_strdup(arena, name);
    out->character = "";
    out->song = "";
    out->chart_names = "";
    out->bpm = 128.0;
    if (!out->id || !out->root || !out->dir || !out->title) {
        return 0;
    }

    const char *song_name = "";
    char meta_path[SCAN_PATH_MAX];
    snprintf(meta_path, sizeof(meta_path), "%s/config/meta.cfg", level_dir);
    bb_value *meta = bb_load_config(scratch, meta_path);
    if (meta) {
        out->title = bb_strdup(arena, bb_vstr(bb_obj_get(meta, "level_name"), name));
        out->character = bb_strdup(arena, bb_vstr(bb_obj_get(meta, "character"), ""));
        song_name = bb_vstr(bb_obj_get(meta, "song_path"), "");
    }

    char settings_path[SCAN_PATH_MAX];
    snprintf(settings_path, sizeof(settings_path), "%s/config/settings.cfg", level_dir);
    bb_value *settings = bb_load_config(scratch, settings_path);
    if (settings) {
        out->bpm = bb_vnum(bb_obj_get(settings, "bpm"), 128.0);
        out->song_offset = bb_vnum(bb_obj_get(settings, "song_offset"), 0.0);
    }

    char asset_path[SCAN_PATH_MAX];
    snprintf(asset_path, sizeof(asset_path), "%s/config/asset.cfg", level_dir);
    bb_value *asset = bb_load_config(scratch, asset_path);
    if (asset) {
        const char *from_asset = bb_vstr(bb_obj_get(asset, "song_path"), "");
        if (from_asset && from_asset[0]) {
            song_name = from_asset;
        }
    }

    if (song_name && song_name[0]) {
        char song_path[SCAN_PATH_MAX];
        snprintf(song_path, sizeof(song_path), "%s/audio/%s", level_dir, song_name);
        out->song = bb_strdup(arena, song_path);
        out->song_ok = ogg_ok(song_path);
    }

    bb_chartset chartset;
    int charts = bb_chartset_load(scratch, path, out->bpm, &chartset);
    snprintf(msg, sizeof(msg), "  charts=%d", charts);
    bb_scan_trace(msg);
    if (charts <= 0) {
        return 0;
    }
    out->chart_count = charts;
    char names[192];
    names[0] = '\0';
    int notes = 0;
    for (int i = 0; i < charts; i++) {
        notes += chartset.charts[i].note_count;
        const char *chart_name = chartset.charts[i].name ? chartset.charts[i].name : "Chart";
        if (i > 0) {
            strncat(names, "/", sizeof(names) - strlen(names) - 1);
        }
        strncat(names, chart_name, sizeof(names) - strlen(names) - 1);
    }
    out->note_count = notes;
    out->chart_names = bb_strdup(arena, names);
    return out->chart_count > 0;
}

static int count_levels(const char *root)
{
    int count = 0;
    DIR *packs = opendir(root);
    if (!packs) {
        return 0;
    }
    struct dirent *pack;
    while ((pack = readdir(packs)) != NULL) {
        if (pack->d_name[0] == '.') {
            continue;
        }
        char pack_path[SCAN_PATH_MAX];
        snprintf(pack_path, sizeof(pack_path), "%s/%s", root, pack->d_name);
        DIR *levels = opendir(pack_path);
        if (!levels) {
            continue;
        }
        struct dirent *level;
        while ((level = readdir(levels)) != NULL) {
            if (level->d_name[0] == '.') {
                continue;
            }
            char probe[SCAN_PATH_MAX];
            snprintf(probe, sizeof(probe), "%s/%s/config/notes.cfg", pack_path, level->d_name);
            if (file_exists(probe)) {
                count++;
            }
        }
        closedir(levels);
    }
    closedir(packs);
    return count;
}

static int collect_levels(bb_arena *arena, bb_install *out)
{
    char msg[SCAN_PATH_MAX + 64];
    int capacity = count_levels(out->root);
    snprintf(msg, sizeof(msg), "count_levels(%s)=%d", out->root, capacity);
    bb_scan_trace(msg);
    if (capacity <= 0) {
        return 0;
    }
    out->levels = (bb_level *)bb_alloc(arena, sizeof(bb_level) * (size_t)capacity);
    if (!out->levels) {
        bb_scan_trace("levels alloc failed");
        return 0;
    }

    bb_arena scratch;
    bb_arena_init(&scratch, 16u << 20);
    if (!scratch.base) {
        bb_scan_trace("scratch alloc failed");
        return 0;
    }

    DIR *packs = opendir(out->root);
    if (!packs) {
        bb_arena_destroy(&scratch);
        return 0;
    }
    struct dirent *pack;
    while ((pack = readdir(packs)) != NULL && out->level_count < capacity) {
        if (pack->d_name[0] == '.') {
            continue;
        }
        char pack_path[SCAN_PATH_MAX];
        snprintf(pack_path, sizeof(pack_path), "%s/%s", out->root, pack->d_name);
        DIR *levels = opendir(pack_path);
        if (!levels) {
            continue;
        }
        struct dirent *level;
        while ((level = readdir(levels)) != NULL && out->level_count < capacity) {
            if (level->d_name[0] == '.') {
                continue;
            }
            bb_arena_reset(&scratch);
            bb_level parsed;
            if (build_level(arena, &scratch, out->root, pack->d_name, level->d_name, &parsed)) {
                /* Skip levels without an audio track: they are
                 * "coming soon" placeholders with no playable song. */
                if (!parsed.song_ok) {
                    snprintf(msg, sizeof(msg), "  skipped %s/%s (no audio)", pack->d_name, level->d_name);
                    bb_scan_trace(msg);
                    continue;
                }
                out->levels[out->level_count++] = parsed;
            } else {
                snprintf(msg, sizeof(msg), "  skipped %s/%s", pack->d_name, level->d_name);
                bb_scan_trace(msg);
            }
        }
        closedir(levels);
    }
    closedir(packs);
    bb_arena_destroy(&scratch);
    return out->level_count;
}

int bb_scan_install(bb_arena *arena, bb_install *out, const char *const *search_roots, int search_root_count)
{
    memset(out, 0, sizeof(*out));
    out->source = BB_SOURCE_SCANNED;
    out->engine = "";

    bb_scan_trace("enter");

    static const struct {
        const char *suffix;
        int is_data_root;
    } probes[] = {
        { "/data", 1 },
        { "/Beat Banger/data", 1 },
        { "/game/data", 1 },
        { "", 1 },
    };

    char chosen[SCAN_PATH_MAX];
    chosen[0] = '\0';

    for (int root = 0; root < search_root_count && !chosen[0]; root++) {
        for (size_t i = 0; i < sizeof(probes) / sizeof(probes[0]) && !chosen[0]; i++) {
            char candidate[SCAN_PATH_MAX];
            snprintf(candidate, sizeof(candidate), "%s%s", search_roots[root], probes[i].suffix);
            log_probe(out, candidate);

            int dir_ok = dir_exists(candidate);
            char msg[SCAN_PATH_MAX + 64];
            snprintf(msg, sizeof(msg), "probe %s dir=%d", candidate, dir_ok);
            bb_scan_trace(msg);
            if (!dir_ok) {
                continue;
            }
            int tree = is_data_tree(candidate);
            snprintf(msg, sizeof(msg), "  tree=%d", tree);
            bb_scan_trace(msg);
            if (tree) {
                snprintf(chosen, sizeof(chosen), "%s", candidate);
            }
        }
    }

    if (!chosen[0]) {
        bb_scan_trace("no data tree");
        return BB_SCAN_NO_DATA;
    }

    char msg[SCAN_PATH_MAX + 64];
    snprintf(msg, sizeof(msg), "chosen=%s", chosen);
    bb_scan_trace(msg);

    out->root = bb_strdup(arena, chosen);
    if (!out->root) {
        bb_scan_trace("root strdup failed");
        return BB_SCAN_NO_DATA;
    }
    if (collect_levels(arena, out) <= 0) {
        bb_scan_trace("no levels collected");
        return BB_SCAN_NO_DATA;
    }
    return BB_SCAN_OK;
}
