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

static int build_level_dir(bb_arena *arena, bb_arena *scratch, const char *root, const char *id,
                           const char *logical_dir, const char *level_dir, bb_level *out)
{
    char msg[SCAN_PATH_MAX + 64];
    snprintf(msg, sizeof(msg), "build %s", logical_dir);
    bb_scan_trace(msg);

    char path[SCAN_PATH_MAX];
    char meta_path[SCAN_PATH_MAX];
    char legacy_path[SCAN_PATH_MAX];
    snprintf(path, sizeof(path), "%s/config/notes.cfg", level_dir);
    snprintf(meta_path, sizeof(meta_path), "%s/config/meta.cfg", level_dir);
    snprintf(legacy_path, sizeof(legacy_path), "%s/chart.cfg", level_dir);
    int legacy = !file_exists(path) && file_exists(legacy_path);
    int has_notes = file_exists(path) || legacy;
    if (!has_notes && !file_exists(meta_path)) {
        return 0;
    }

    memset(out, 0, sizeof(*out));
    out->id = bb_strdup(arena, id);
    out->root = bb_strdup(arena, root);
    out->dir = bb_strdup(arena, logical_dir);
    out->title = bb_strdup(arena, id);
    out->character = "";
    out->color[0] = 245;
    out->color[1] = 245;
    out->color[2] = 250;
    out->song = "";
    out->chart_file = "";
    out->chart_names = "";
    out->bpm = 128.0;
    if (!out->id || !out->root || !out->dir || !out->title) {
        return 0;
    }
    if (legacy) {
        out->chart_file = bb_strdup(arena, legacy_path);
        if (!out->chart_file) {
            return 0;
        }
        /* 1.x settings sit next to chart.cfg; config/ is also accepted. */
        char legacy_settings[SCAN_PATH_MAX];
        snprintf(legacy_settings, sizeof(legacy_settings), "%s/settings.cfg", level_dir);
        bb_value *legacy_cfg = bb_load_config(scratch, legacy_settings);
        if (!legacy_cfg) {
            snprintf(legacy_settings, sizeof(legacy_settings), "%s/config/settings.cfg", level_dir);
            legacy_cfg = bb_load_config(scratch, legacy_settings);
        }
        if (legacy_cfg) {
            out->bpm = bb_vnum(bb_obj_get(legacy_cfg, "bpm"), 128.0);
            out->song_offset = bb_vnum(bb_obj_get(legacy_cfg, "song_offset"), 0.0);
        }
        /* 1.x songs are usually song.ogg in the pack root. */
        char legacy_song[SCAN_PATH_MAX];
        snprintf(legacy_song, sizeof(legacy_song), "%s/song.ogg", level_dir);
        if (ogg_ok(legacy_song)) {
            out->song = bb_strdup(arena, legacy_song);
            out->song_ok = 1;
        }
    }

    const char *song_name = "";
    bb_value *meta = bb_load_config(scratch, meta_path);
    if (meta) {
        out->title = bb_strdup(arena, bb_vstr(bb_obj_get(meta, "level_name"), id));
        out->character = bb_strdup(arena, bb_vstr(bb_obj_get(meta, "character"), ""));
        out->coming_soon = bb_vnum(bb_obj_get(meta, "coming_soon"), 0.0) != 0.0;
        out->order = bb_vint(bb_obj_get(meta, "level_index"), 1000);
        const bb_value *color = bb_obj_get(meta, "color");
        if (color && color->type == BB_V_OBJ) {
            const bb_value *args = bb_obj_get(color, "__args");
            double red = bb_vnum(bb_arr_at(args, 0), -1.0);
            double green = bb_vnum(bb_arr_at(args, 1), -1.0);
            double blue = bb_vnum(bb_arr_at(args, 2), -1.0);
            if (red >= 0.0 && green >= 0.0 && blue >= 0.0) {
                out->color[0] = (unsigned char)(red * 255.0 + 0.5);
                out->color[1] = (unsigned char)(green * 255.0 + 0.5);
                out->color[2] = (unsigned char)(blue * 255.0 + 0.5);
            }
        }
        song_name = bb_vstr(bb_obj_get(meta, "song_path"), "");
    }

    /* A meta-only folder is a coming-soon slot (Jasmine in Extras): keep it in
     * the carousel as locked instead of dropping it from the section. */
    if (!has_notes) {
        if (out->coming_soon) {
            out->chart_count = 0;
            out->note_count = 0;
            out->chart_names = "";
            return 1;
        }
        return 0;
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
    int charts = bb_chartset_load(scratch, legacy ? legacy_path : path, out->bpm, &chartset);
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

static int build_level(bb_arena *arena, bb_arena *scratch, const char *root, const char *pack, const char *name,
                       bb_level *out)
{
    char level_dir[SCAN_PATH_MAX];
    char logical[SCAN_PATH_MAX];
    snprintf(level_dir, sizeof(level_dir), "%s/%s/%s", root, pack, name);
    snprintf(logical, sizeof(logical), "%s/%s", pack, name);
    return build_level_dir(arena, scratch, root, name, logical, level_dir, out);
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
            char meta_probe[SCAN_PATH_MAX];
            snprintf(meta_probe, sizeof(meta_probe), "%s/%s/config/meta.cfg", pack_path, level->d_name);
            if (file_exists(probe) || file_exists(meta_probe)) {
                count++;
            }
        }
        closedir(levels);
    }
    closedir(packs);
    return count;
}

/* A mod level is any folder with a normal config/meta.cfg or notes.cfg. */
static int has_level_files(const char *dir)
{
    char probe[SCAN_PATH_MAX];
    snprintf(probe, sizeof(probe), "%s/config/notes.cfg", dir);
    if (file_exists(probe)) {
        return 1;
    }
    /* Legacy 1.x packs keep one chart.cfg at the pack root. */
    snprintf(probe, sizeof(probe), "%s/chart.cfg", dir);
    if (file_exists(probe)) {
        return 1;
    }
    snprintf(probe, sizeof(probe), "%s/config/meta.cfg", dir);
    return file_exists(probe);
}

/* Mods live beside data/: mods/<mod>/default/config/notes.cfg for 2.x packs,
 * or mods/<mod>/config/notes.cfg for a flat mod. */
static int count_mod_levels(const char *mods_root)
{
    DIR *mods = opendir(mods_root);
    if (!mods) {
        return 0;
    }
    int count = 0;
    struct dirent *mod;
    while ((mod = readdir(mods)) != NULL) {
        if (mod->d_name[0] == '.') {
            continue;
        }
        char mod_path[SCAN_PATH_MAX];
        snprintf(mod_path, sizeof(mod_path), "%s/%s", mods_root, mod->d_name);
        if (has_level_files(mod_path)) {
            count++;
            continue;
        }
        DIR *levels = opendir(mod_path);
        if (!levels) {
            continue;
        }
        struct dirent *level;
        while ((level = readdir(levels)) != NULL) {
            if (level->d_name[0] == '.') {
                continue;
            }
            char level_path[SCAN_PATH_MAX];
            snprintf(level_path, sizeof(level_path), "%s/%s", mod_path, level->d_name);
            if (has_level_files(level_path)) {
                count++;
            }
        }
        closedir(levels);
    }
    closedir(mods);
    return count;
}

static void collect_mod_levels(bb_arena *arena, bb_arena *scratch, const char *root, const char *mods_root,
                               bb_install *out, int capacity)
{
    DIR *mods = opendir(mods_root);
    if (!mods) {
        return;
    }
    struct dirent *mod;
    while ((mod = readdir(mods)) != NULL && out->level_count < capacity) {
        if (mod->d_name[0] == '.') {
            continue;
        }
        char mod_path[SCAN_PATH_MAX];
        snprintf(mod_path, sizeof(mod_path), "%s/%s", mods_root, mod->d_name);

        char logical[SCAN_PATH_MAX];
        if (has_level_files(mod_path)) {
            snprintf(logical, sizeof(logical), "mods/%s", mod->d_name);
            bb_level parsed;
            bb_arena_reset(scratch);
            if (build_level_dir(arena, scratch, root, mod->d_name, logical, mod_path, &parsed)) {
                out->levels[out->level_count++] = parsed;
            }
            continue;
        }

        DIR *levels = opendir(mod_path);
        if (!levels) {
            continue;
        }
        struct dirent *level;
        while ((level = readdir(levels)) != NULL && out->level_count < capacity) {
            if (level->d_name[0] == '.') {
                continue;
            }
            char level_path[SCAN_PATH_MAX];
            snprintf(level_path, sizeof(level_path), "%s/%s", mod_path, level->d_name);
            if (!has_level_files(level_path)) {
                continue;
            }
            char id[SCAN_PATH_MAX];
            if (strcmp(level->d_name, "default") == 0) {
                snprintf(id, sizeof(id), "%s", mod->d_name);
            } else {
                snprintf(id, sizeof(id), "%s/%s", mod->d_name, level->d_name);
            }
            snprintf(logical, sizeof(logical), "mods/%s/%s", mod->d_name, level->d_name);
            bb_level parsed;
            bb_arena_reset(scratch);
            if (build_level_dir(arena, scratch, root, id, logical, level_path, &parsed)) {
                out->levels[out->level_count++] = parsed;
            }
        }
        closedir(levels);
    }
    closedir(mods);
}

static int compare_level_order(const void *left, const void *right)
{
    const bb_level *a = (const bb_level *)left;
    const bb_level *b = (const bb_level *)right;
    if (a->order != b->order) {
        return a->order < b->order ? -1 : 1;
    }
    return 0;
}

static int collect_levels(bb_arena *arena, bb_install *out, const char *mods_root, const char *mods_base)
{
    char msg[SCAN_PATH_MAX + 64];
    int data_capacity = count_levels(out->root);
    int mod_capacity = count_mod_levels(mods_root);
    int capacity = data_capacity + mod_capacity;
    snprintf(msg, sizeof(msg), "count_levels(%s)=%d mods(%s)=%d", out->root, data_capacity, mods_root,
             mod_capacity);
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
        /* Skip the base pack: it holds templates, not playable volumes. */
        if (strcmp(pack->d_name, "base") == 0) {
            continue;
        }
        char pack_path[SCAN_PATH_MAX];
        snprintf(pack_path, sizeof(pack_path), "%s/%s", out->root, pack->d_name);
        DIR *levels = opendir(pack_path);
        if (!levels) {
            continue;
        }
        int pack_start = out->level_count;
        struct dirent *level;
        while ((level = readdir(levels)) != NULL && out->level_count < capacity) {
            if (level->d_name[0] == '.') {
                continue;
            }
            bb_arena_reset(&scratch);
            bb_level parsed;
            if (build_level(arena, &scratch, out->root, pack->d_name, level->d_name, &parsed)) {
                out->levels[out->level_count++] = parsed;
            } else {
                snprintf(msg, sizeof(msg), "  skipped %s/%s", pack->d_name, level->d_name);
                bb_scan_trace(msg);
            }
        }
        closedir(levels);
        /* meta.cfg level_index is the retail order inside each volume. */
        int pack_count = out->level_count - pack_start;
        if (pack_count > 1) {
            qsort(out->levels + pack_start, (size_t)pack_count, sizeof(bb_level), compare_level_order);
        }
    }
    closedir(packs);
    collect_mod_levels(arena, &scratch, mods_base, mods_root, out, capacity);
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

    /* Mods sit next to data/: strip a trailing /data from the chosen tree. */
    char base[SCAN_PATH_MAX];
    snprintf(base, sizeof(base), "%s", chosen);
    size_t base_len = strlen(base);
    if (base_len > 5 && strcmp(base + base_len - 5, "/data") == 0) {
        base[base_len - 5] = '\0';
    }
    char mods_root[SCAN_PATH_MAX];
    snprintf(mods_root, sizeof(mods_root), "%s/mods", base);

    if (collect_levels(arena, out, mods_root, base) <= 0) {
        bb_scan_trace("no levels collected");
        return BB_SCAN_NO_DATA;
    }
    return BB_SCAN_OK;
}
