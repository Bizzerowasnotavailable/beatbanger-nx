/* Install discovery for drag-and-drop mode.
 *
 * The plan's probe order, then a bounded walk of the SD card. No manifest is
 * required: any folder holding <pack>/<level>/config/notes.cfg is accepted, so
 * copying `Beat Banger/` or just its `data/` folder under sdmc:/switch/ works.
 *
 * Directory types are always confirmed with stat(): a homebrew SD mount can
 * report DT_UNKNOWN in dirent.d_type.
 */
#include "bb.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define SCAN_PATH_MAX 768
#define SCAN_QUEUE_MAX 192
#define SCAN_MAX_DEPTH 3

static int path_is_dir(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) {
        return 0;
    }
    return S_ISDIR(st.st_mode);
}

static int path_is_file(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) {
        return 0;
    }
    return S_ISREG(st.st_mode);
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
        if (!path_is_dir(pack_path)) {
            continue;
        }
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
            if (path_is_file(probe)) {
                found = 1;
                break;
            }
        }
        closedir(levels);
    }
    closedir(packs);
    return found;
}

static int is_noise(const char *name)
{
    static const char *const skip[] = {
        "Nintendo", "atmosphere", "bootloader", "contents", "save",
        "album", "themes", "hbappstore", "system", "wiiu", "emummc",
    };
    for (size_t i = 0; i < sizeof(skip) / sizeof(skip[0]); i++) {
        if (strcmp(name, skip[i]) == 0) {
            return 1;
        }
    }
    return 0;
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

/* Small read of the game executable, purely to show the engine version. */
static const char *find_engine(bb_arena *arena, const char *data_root)
{
    static const char marker[] = "Godot Engine v";
    char candidate[SCAN_PATH_MAX];
    for (int up = 1; up <= 2; up++) {
        if (up == 1) {
            snprintf(candidate, sizeof(candidate), "%s/../beatbanger.exe", data_root);
        } else {
            snprintf(candidate, sizeof(candidate), "%s/../../beatbanger.exe", data_root);
        }
        FILE *handle = fopen(candidate, "rb");
        if (!handle) {
            continue;
        }
        char buffer[1 << 20];
        size_t carry = 0;
        int scanned = 0;
        while (scanned < 8) {
            size_t read = fread(buffer + carry, 1, sizeof(buffer) - carry, handle);
            if (read == 0) {
                break;
            }
            scanned++;
            size_t total = carry + read;
            for (size_t i = 0; i + sizeof(marker) < total; i++) {
                if (memcmp(buffer + i, marker, sizeof(marker) - 1) == 0) {
                    size_t end = i + sizeof(marker) - 1;
                    while (end < total && buffer[end] != '\0' && end - i < 48) {
                        end++;
                    }
                    char *text = bb_strndup(arena, buffer + i, end - i);
                    fclose(handle);
                    return text;
                }
            }
            carry = total < 64 ? total : 64;
            memmove(buffer, buffer + total - carry, carry);
        }
        fclose(handle);
    }
    return "";
}

static int build_level(bb_arena *arena, bb_arena *scratch, const char *root, const char *pack, const char *name,
                       bb_level *out)
{
    char level_dir[SCAN_PATH_MAX];
    char path[SCAN_PATH_MAX];
    snprintf(level_dir, sizeof(level_dir), "%s/%s/%s", root, pack, name);
    snprintf(path, sizeof(path), "%s/config/notes.cfg", level_dir);
    if (!path_is_file(path)) {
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
            if (path_is_file(probe)) {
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
    int capacity = count_levels(out->root);
    if (capacity <= 0) {
        return 0;
    }
    out->levels = (bb_level *)bb_alloc(arena, sizeof(bb_level) * (size_t)capacity);
    if (!out->levels) {
        return 0;
    }

    bb_arena scratch;
    bb_arena_init(&scratch, 16u << 20);
    if (!scratch.base) {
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
                out->levels[out->level_count++] = parsed;
            }
        }
        closedir(levels);
    }
    closedir(packs);
    bb_arena_destroy(&scratch);
    return out->level_count;
}

typedef struct {
    char path[SCAN_PATH_MAX];
    int depth;
} scan_node;

static int walk_for_data(bb_install *out, const char *const *roots, int root_count, char *chosen, size_t chosen_len)
{
    static scan_node queue[SCAN_QUEUE_MAX];
    int head = 0;
    int tail = 0;

    for (int i = 0; i < root_count && tail < SCAN_QUEUE_MAX; i++) {
        snprintf(queue[tail].path, sizeof(queue[tail].path), "%s", roots[i]);
        queue[tail].depth = 0;
        tail++;
    }

    while (head < tail) {
        scan_node node;
        memcpy(&node, &queue[head], sizeof(node));
        head++;
        if (node.depth >= SCAN_MAX_DEPTH) {
            continue;
        }
        DIR *dir = opendir(node.path);
        if (!dir) {
            continue;
        }
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            if (entry->d_name[0] == '.' || is_noise(entry->d_name)) {
                continue;
            }
            char child[SCAN_PATH_MAX];
            snprintf(child, sizeof(child), "%s/%s", node.path, entry->d_name);
            if (!path_is_dir(child)) {
                continue;
            }
            char data_dir[SCAN_PATH_MAX];
            snprintf(data_dir, sizeof(data_dir), "%s/data", child);
            log_probe(out, data_dir);
            if (is_data_tree(data_dir)) {
                snprintf(chosen, chosen_len, "%s", data_dir);
                closedir(dir);
                return 1;
            }
            log_probe(out, child);
            if (is_data_tree(child)) {
                snprintf(chosen, chosen_len, "%s", child);
                closedir(dir);
                return 1;
            }
            if (tail < SCAN_QUEUE_MAX) {
                snprintf(queue[tail].path, sizeof(queue[tail].path), "%s", child);
                queue[tail].depth = node.depth + 1;
                tail++;
            }
        }
        closedir(dir);
    }
    return 0;
}

int bb_scan_install(bb_arena *arena, bb_install *out, const char *const *search_roots, int search_root_count)
{
    memset(out, 0, sizeof(*out));
    out->source = BB_SOURCE_SCANNED;
    out->engine = "";

    static const struct {
        const char *suffix;
        int is_data_root;
    } probes[] = {
        { "/beatbanger/data", 1 },
        { "/beatbanger/Beat Banger/data", 1 },
        { "/Beat Banger/data", 1 },
        { "/beatbanger/game/data", 1 },
        { "/beatbanger", 0 },
        { "/Beat Banger", 0 },
        { "/beatbanger/Beat Banger", 0 },
    };

    char chosen[SCAN_PATH_MAX];
    chosen[0] = '\0';

    for (int root = 0; root < search_root_count && !chosen[0]; root++) {
        for (size_t i = 0; i < sizeof(probes) / sizeof(probes[0]) && !chosen[0]; i++) {
            char candidate[SCAN_PATH_MAX];
            snprintf(candidate, sizeof(candidate), "%s%s", search_roots[root], probes[i].suffix);
            log_probe(out, candidate);
            if (!path_is_dir(candidate)) {
                continue;
            }
            if (probes[i].is_data_root) {
                if (is_data_tree(candidate)) {
                    snprintf(chosen, sizeof(chosen), "%s", candidate);
                }
            } else {
                char nested[SCAN_PATH_MAX];
                snprintf(nested, sizeof(nested), "%s/data", candidate);
                if (is_data_tree(nested)) {
                    snprintf(chosen, sizeof(chosen), "%s", nested);
                }
            }
        }
    }

    if (!chosen[0]) {
        walk_for_data(out, search_roots, search_root_count, chosen, sizeof(chosen));
    }
    if (!chosen[0]) {
        return BB_SCAN_NO_DATA;
    }

    out->root = bb_strdup(arena, chosen);
    if (!out->root) {
        return BB_SCAN_NO_DATA;
    }
    if (collect_levels(arena, out) <= 0) {
        return BB_SCAN_NO_DATA;
    }
    out->engine = find_engine(arena, out->root);
    return BB_SCAN_OK;
}
