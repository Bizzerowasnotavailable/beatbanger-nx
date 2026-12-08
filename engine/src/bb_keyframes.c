/* keyframes.cfg reader.
 *
 * The file drives the picture only: camera keys, the animation loop that is on
 * screen and optional background layers. Audio and effects tracks are left to
 * the front end, so this stays stdio-free like the rest of the engine.
 */
#include "bb.h"

#include <math.h>
#include <string.h>

static void sort_loops(bb_kf_loop *items, int count)
{
    for (int i = 1; i < count; i++) {
        bb_kf_loop key = items[i];
        int j = i - 1;
        while (j >= 0 && items[j].timestamp > key.timestamp) {
            items[j + 1] = items[j];
            j--;
        }
        items[j + 1] = key;
    }
}

static void sort_camera(bb_kf_camera *items, int count)
{
    for (int i = 1; i < count; i++) {
        bb_kf_camera key = items[i];
        int j = i - 1;
        while (j >= 0 && items[j].timestamp > key.timestamp) {
            items[j + 1] = items[j];
            j--;
        }
        items[j + 1] = key;
    }
}

static void sort_background(bb_kf_background *items, int count)
{
    for (int i = 1; i < count; i++) {
        bb_kf_background key = items[i];
        int j = i - 1;
        while (j >= 0 && items[j].timestamp > key.timestamp) {
            items[j + 1] = items[j];
            j--;
        }
        items[j + 1] = key;
    }
}

static void sort_voice_banks(bb_kf_voice_bank *items, int count)
{
    for (int i = 1; i < count; i++) {
        bb_kf_voice_bank key = items[i];
        int j = i - 1;
        while (j >= 0 && items[j].timestamp > key.timestamp) {
            items[j + 1] = items[j];
            j--;
        }
        items[j + 1] = key;
    }
}

static void sort_video(bb_kf_video *items, int count)
{
    for (int i = 1; i < count; i++) {
        bb_kf_video key = items[i];
        int j = i - 1;
        while (j >= 0 && items[j].timestamp > key.timestamp) {
            items[j + 1] = items[j];
            j--;
        }
        items[j + 1] = key;
    }
}

/* Vector2(x, y) arrives as a call object; plain [x, y] is accepted too. */
static int read_vec2(const bb_value *value, float *x, float *y)
{
    bb_value *args = bb_obj_get(value, "__args");
    const bb_value *first = args ? bb_arr_at(args, 0) : bb_arr_at(value, 0);
    const bb_value *second = args ? bb_arr_at(args, 1) : bb_arr_at(value, 1);
    if (!first || !second) {
        return 0;
    }
    *x = (float)bb_vnum(first, 0.0);
    *y = (float)bb_vnum(second, 0.0);
    return 1;
}

/* The modern schema names each animation; prefer "normal" (the idle loop) and
 * fall back to the first string when a level uses another state name. */
static const char *read_animation(const bb_value *animations)
{
    if (!animations || animations->type != BB_V_OBJ) {
        return NULL;
    }
    const char *normal = bb_vstr(bb_obj_get(animations, "normal"), NULL);
    if (normal) {
        return normal;
    }
    for (bb_value *walk = animations->as.child; walk; walk = walk->next) {
        const char *text = bb_vstr(walk, NULL);
        if (text) {
            return text;
        }
    }
    return NULL;
}

static void read_sheet(const bb_value *sheet, bb_kf_loop *loop)
{
    loop->cols = bb_vint(bb_obj_get(sheet, "h"), 1);
    loop->rows = bb_vint(bb_obj_get(sheet, "v"), 1);
    loop->total = bb_vint(bb_obj_get(sheet, "total"), loop->cols * loop->rows);
    if (loop->cols < 1) {
        loop->cols = 1;
    }
    if (loop->rows < 1) {
        loop->rows = 1;
    }
    if (loop->total < 1) {
        loop->total = loop->cols * loop->rows;
    }
}

/* Legacy loop_data entries look like [timestamp, {h, v, total}]. */
static const bb_value *legacy_sheet_at(const bb_value *loop_data, int index)
{
    const bb_value *entry = bb_arr_at(loop_data, (size_t)index);
    if (!entry) {
        return NULL;
    }
    if (entry->type == BB_V_ARR) {
        return bb_arr_at(entry, 1);
    }
    return bb_obj_get(entry, "sheet_data");
}

static void read_loop(const bb_value *item, const bb_value *legacy_sheet, bb_kf_loop *loop)
{
    memset(loop, 0, sizeof(*loop));
    loop->cols = 1;
    loop->rows = 1;
    loop->total = 1;

    if (item->type == BB_V_OBJ) {
        loop->timestamp = bb_vnum(bb_obj_get(item, "timestamp"), 0.0);
        loop->file = read_animation(bb_obj_get(item, "animations"));
        read_sheet(bb_obj_get(item, "sheet_data"), loop);
        return;
    }
    if (item->type == BB_V_ARR) {
        loop->timestamp = bb_vnum(bb_arr_at(item, 0), 0.0);
        loop->file = bb_vstr(bb_arr_at(item, 1), NULL);
        if (legacy_sheet) {
            read_sheet(legacy_sheet, loop);
        }
    }
}

int bb_keyframes_load(bb_arena *arena, const char *path, bb_keyframes *out)
{
    if (!out) {
        return -1;
    }
    memset(out, 0, sizeof(*out));

    bb_value *data = bb_load_config(arena, path);
    if (!data) {
        return -1;
    }

    const bb_value *loops = bb_obj_get(data, "loops");
    const bb_value *loop_data = bb_obj_get(data, "loop_data");
    size_t count = bb_arr_len(loops);
    for (size_t i = 0; i < count && out->loop_count < BB_KF_LOOPS; i++) {
        bb_kf_loop loop;
        read_loop(bb_arr_at(loops, i), legacy_sheet_at(loop_data, (int)i), &loop);
        if (!loop.file) {
            continue;
        }
        out->loops[out->loop_count++] = loop;
    }
    sort_loops(out->loops, out->loop_count);

    const bb_value *camera = bb_obj_get(data, "camera");
    count = bb_arr_len(camera);
    for (size_t i = 0; i < count && out->camera_count < BB_KF_CAMERA; i++) {
        const bb_value *item = bb_arr_at(camera, i);
        if (!item || item->type != BB_V_OBJ) {
            continue;
        }
        bb_kf_camera key;
        memset(&key, 0, sizeof(key));
        key.scale_x = 1.0f;
        key.scale_y = 1.0f;
        key.speed = 0.5f;
        key.timestamp = bb_vnum(bb_obj_get(item, "timestamp"), 0.0);
        key.speed = (float)bb_vnum(bb_obj_get(item, "speed"), key.speed);
        if (key.speed < 0.0f) {
            key.speed = 0.0f;
        }
        read_vec2(bb_obj_get(item, "position"), &key.x, &key.y);
        if (!read_vec2(bb_obj_get(item, "scale"), &key.scale_x, &key.scale_y)) {
            key.scale_x = 1.0f;
            key.scale_y = 1.0f;
        }
        if (key.scale_x <= 0.0f) {
            key.scale_x = 1.0f;
        }
        if (key.scale_y <= 0.0f) {
            key.scale_y = 1.0f;
        }
        out->camera[out->camera_count++] = key;
    }
    sort_camera(out->camera, out->camera_count);

    const bb_value *background = bb_obj_get(data, "background");
    count = bb_arr_len(background);
    for (size_t i = 0; i < count && out->background_count < BB_KF_BACKGROUND; i++) {
        const bb_value *item = bb_arr_at(background, i);
        if (!item) {
            continue;
        }
        bb_kf_background layer;
        memset(&layer, 0, sizeof(layer));
        if (item->type == BB_V_OBJ) {
            layer.timestamp = bb_vnum(bb_obj_get(item, "timestamp"), 0.0);
            layer.file = bb_vstr(bb_obj_get(item, "path"), NULL);
            layer.repeat = (int)bb_vnum(bb_obj_get(item, "repeat"), 1.0);
        } else if (item->type == BB_V_ARR) {
            layer.timestamp = bb_vnum(bb_arr_at(item, 0), 0.0);
            layer.file = bb_vstr(bb_arr_at(item, 1), NULL);
            layer.repeat = (int)bb_vnum(bb_arr_at(item, 2), 1.0);
        }
        if (!layer.file) {
            continue;
        }
        out->background[out->background_count++] = layer;
    }
    sort_background(out->background, out->background_count);

    /* The video track is not decoded here, but its timestamps and names are
     * needed by the front end to know how long the post-chart ending runs. */
    const bb_value *video = bb_obj_get(data, "video");
    count = bb_arr_len(video);
    for (size_t i = 0; i < count && out->video_count < BB_KF_VIDEO; i++) {
        const bb_value *item = bb_arr_at(video, i);
        if (!item) {
            continue;
        }
        bb_kf_video clip;
        memset(&clip, 0, sizeof(clip));
        if (item->type == BB_V_OBJ) {
            clip.timestamp = bb_vnum(bb_obj_get(item, "timestamp"), 0.0);
            clip.file = bb_vstr(bb_obj_get(item, "path"), NULL);
        } else if (item->type == BB_V_ARR) {
            clip.timestamp = bb_vnum(bb_arr_at(item, 0), 0.0);
            clip.file = bb_vstr(bb_arr_at(item, 1), NULL);
        }
        if (!clip.file) {
            continue;
        }
        out->video[out->video_count++] = clip;
    }
    sort_video(out->video, out->video_count);

    /* Voice banks: timestamp plus the clips that may fire on trigger_voice
     * notes until the next bank takes over. */
    const bb_value *voices = bb_obj_get(data, "voice_bank");
    count = bb_arr_len(voices);
    for (size_t i = 0; i < count && out->voice_bank_count < BB_KF_VOICE_BANKS; i++) {
        const bb_value *item = bb_arr_at(voices, i);
        if (!item || item->type != BB_V_OBJ) {
            continue;
        }
        bb_kf_voice_bank *bank = &out->voice_bank[out->voice_bank_count];
        memset(bank, 0, sizeof(*bank));
        bank->timestamp = bb_vnum(bb_obj_get(item, "timestamp"), 0.0);
        const bb_value *paths = bb_obj_get(item, "voice_paths");
        size_t path_count = bb_arr_len(paths);
        for (size_t p = 0; p < path_count && bank->path_count < BB_KF_VOICE_PATHS; p++) {
            const char *path = bb_vstr(bb_arr_at(paths, p), NULL);
            if (path) {
                bank->paths[bank->path_count++] = path;
            }
        }
        out->voice_bank_count++;
    }
    sort_voice_banks(out->voice_bank, out->voice_bank_count);

    return out->loop_count;
}

int bb_keyframes_loop_index(const bb_keyframes *kf, double t)
{
    int index = -1;
    for (int i = 0; i < kf->loop_count; i++) {
        if (kf->loops[i].timestamp <= t) {
            index = i;
        } else {
            break;
        }
    }
    return index;
}

int bb_keyframes_background_index(const bb_keyframes *kf, double t)
{
    int index = -1;
    for (int i = 0; i < kf->background_count; i++) {
        if (kf->background[i].timestamp <= t) {
            index = i;
        } else {
            break;
        }
    }
    return index;
}

int bb_keyframes_video_index(const bb_keyframes *kf, double t)
{
    int index = -1;
    for (int i = 0; i < kf->video_count; i++) {
        if (kf->video[i].timestamp <= t) {
            index = i;
        } else {
            break;
        }
    }
    return index;
}

int bb_keyframes_voice_bank_index(const bb_keyframes *kf, double t)
{
    int index = -1;
    for (int i = 0; i < kf->voice_bank_count; i++) {
        if (kf->voice_bank[i].timestamp <= t) {
            index = i;
        } else {
            break;
        }
    }
    return index;
}

int bb_keyframes_frame(const bb_kf_loop *loop, double elapsed, double span)
{
    if (!loop || loop->total < 1 || !(span > 0.001)) {
        return 0;
    }
    if (!(elapsed > 0.0)) {
        return 0;
    }
    /* One cycle per note: the frames stretch across the gap to the next note,
     * and the last frame holds until that note lands and restarts the sheet. */
    int frame = (int)floor(elapsed / span * (double)loop->total);
    if (frame >= loop->total) {
        frame = loop->total - 1;
    }
    if (frame < 0) {
        frame = 0;
    }
    return frame;
}

static float smooth(float u)
{
    if (u <= 0.0f) {
        return 0.0f;
    }
    if (u >= 1.0f) {
        return 1.0f;
    }
    return u * u * (3.0f - 2.0f * u);
}

void bb_keyframes_camera_at(const bb_keyframes *kf, double t, float *x, float *y, float *scale_x, float *scale_y)
{
    *x = 0.0f;
    *y = 0.0f;
    *scale_x = 1.0f;
    *scale_y = 1.0f;
    if (!kf || kf->camera_count == 0) {
        return;
    }
    /* Keys hold: the pose belongs to a key at its timestamp, reached with a
     * short move that starts `speed` seconds earlier. Without this the camera
     * crawls across the whole gap between keys instead of hitting the beat. */
    int prev = 0;
    int next = -1;
    for (int i = 1; i < kf->camera_count; i++) {
        if (t >= kf->camera[i].timestamp) {
            prev = i;
        } else {
            next = i;
            break;
        }
    }
    if (next < 0) {
        const bb_kf_camera *last = &kf->camera[kf->camera_count - 1];
        *x = last->x;
        *y = last->y;
        *scale_x = last->scale_x;
        *scale_y = last->scale_y;
        return;
    }

    const bb_kf_camera *from = &kf->camera[prev];
    const bb_kf_camera *to = &kf->camera[next];
    double start = to->timestamp - (double)to->speed;
    if (start < from->timestamp) {
        start = from->timestamp;
    }
    double span = to->timestamp - start;
    float u = span > 0.0 ? (float)((t - start) / span) : 1.0f;
    u = smooth(u);
    *x = from->x + (to->x - from->x) * u;
    *y = from->y + (to->y - from->y) * u;
    *scale_x = from->scale_x + (to->scale_x - from->scale_x) * u;
    *scale_y = from->scale_y + (to->scale_y - from->scale_y) * u;
}
