/* Beat Banger NX - portable engine API.
 *
 * No platform code lives behind this header: it only touches stdio and the
 * arena allocator. The Switch entry point and any desktop harness can use it
 * unchanged.
 */
#ifndef BB_H
#define BB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BB_LANES 4

/* Bump when the staged manifest layout changes. */
#define BB_MANIFEST_FORMAT 1

/* -------------------------------------------------------------------------
 * arena
 * ---------------------------------------------------------------------- */

typedef struct {
    uint8_t *base;
    size_t cap;
    size_t used;
} bb_arena;

void bb_arena_init(bb_arena *arena, size_t cap);
void bb_arena_reset(bb_arena *arena);
void bb_arena_destroy(bb_arena *arena);
void *bb_alloc(bb_arena *arena, size_t size);
char *bb_strdup(bb_arena *arena, const char *text);
char *bb_strndup(bb_arena *arena, const char *text, size_t len);
char *bb_aprintf(bb_arena *arena, const char *fmt, ...);

/* Reads a whole file into arena memory, NUL terminated. NULL on failure. */
char *bb_read_text(bb_arena *arena, const char *path, size_t *out_len);

/* -------------------------------------------------------------------------
 * config document model (game .cfg dialect, also accepts JSON)
 * ---------------------------------------------------------------------- */

typedef enum { BB_V_NULL, BB_V_BOOL, BB_V_NUM, BB_V_STR, BB_V_ARR, BB_V_OBJ } bb_vtype;

typedef struct bb_value bb_value;
struct bb_value {
    bb_vtype type;
    const char *key;
    bb_value *next;
    union {
        bool boolean;
        double number;
        const char *string;
        bb_value *child;
    } as;
};

bb_value *bb_obj_get(const bb_value *object, const char *key);
bb_value *bb_obj_at(const bb_value *object, int index);
bb_value *bb_arr_at(const bb_value *array, size_t index);
size_t bb_arr_len(const bb_value *array);
size_t bb_obj_len(const bb_value *object);
const char *bb_vstr(const bb_value *value, const char *fallback);
double bb_vnum(const bb_value *value, double fallback);
int bb_vint(const bb_value *value, int fallback);

bb_value *bb_parse(bb_arena *arena, const char *text, size_t length);
/* Parses a .cfg file and returns its `[main].data` object. */
bb_value *bb_load_config(bb_arena *arena, const char *path);

/* -------------------------------------------------------------------------
 * charts
 * ---------------------------------------------------------------------- */

typedef struct {
    float t;        /* seconds */
    float hold_end; /* seconds, 0 when the note is a tap */
    uint8_t lane;
    uint8_t kind;
    uint8_t trigger_voice; /* chart asks for a voice_bank clip on this hit */
} bb_note;

typedef struct {
    const char *name;
    const char *icon;
    double rating;
    double speed;
    bb_note *notes;
    int note_count;
} bb_chart;

typedef struct {
    bb_chart *charts;
    int chart_count;
    float colors[8][4];
    int color_count;
} bb_chartset;

/* Supports the modern `charts: [...]` schema and both legacy `chart:` shapes.
 * `bpm` is used to convert legacy beat timestamps into seconds. */
int bb_chartset_load(bb_arena *arena, const char *notes_path, double bpm, bb_chartset *out);
/* Last note or hold end, in seconds. */
double bb_chart_duration(const bb_chart *chart);

/* -------------------------------------------------------------------------
 * keyframes (config/keyframes.cfg)
 *
 * Three tracks matter for the picture: the camera moves, the animation loop
 * that is playing (a sheet in <level>/images) and the background layers.
 * Both schemas are accepted: the modern `{timestamp, animations, sheet_data}`
 * objects and the legacy `[timestamp, "file"]` arrays with `loop_data`.
 * ---------------------------------------------------------------------- */

#define BB_KF_LOOPS 32
#define BB_KF_CAMERA 64
#define BB_KF_BACKGROUND 16
#define BB_KF_VIDEO 8
#define BB_KF_VOICE_BANKS 16
#define BB_KF_VOICE_PATHS 16

typedef struct {
    double timestamp;
    const char *file; /* sheet name inside <level>/images/ */
    int cols;         /* sheet_data.h: frames across */
    int rows;         /* sheet_data.v: frames down */
    int total;
} bb_kf_loop;

typedef struct {
    double timestamp;
    float x, y;
    float scale_x, scale_y;
    float speed; /* seconds the move into this key takes */
} bb_kf_camera;

typedef struct {
    double timestamp;
    const char *file;
    int repeat;
} bb_kf_background;

typedef struct {
    double timestamp;
    const char *file;
} bb_kf_video;

typedef struct {
    double timestamp;
    const char *paths[BB_KF_VOICE_PATHS];
    int path_count;
} bb_kf_voice_bank;

typedef struct {
    bb_kf_loop loops[BB_KF_LOOPS];
    int loop_count;
    bb_kf_camera camera[BB_KF_CAMERA];
    int camera_count;
    bb_kf_background background[BB_KF_BACKGROUND];
    int background_count;
    bb_kf_video video[BB_KF_VIDEO];
    int video_count;
    bb_kf_voice_bank voice_bank[BB_KF_VOICE_BANKS];
    int voice_bank_count;
} bb_keyframes;

/* Returns the number of loops read, or -1 when the file is missing. */
int bb_keyframes_load(bb_arena *arena, const char *path, bb_keyframes *out);
/* Index of the loop active at `t`, or -1 when the level has none. */
int bb_keyframes_loop_index(const bb_keyframes *kf, double t);
/* Frame inside a loop: every landed note restarts the sheet and runs one full
 * cycle over `span` seconds, the gap to the next note, so nothing moves unless
 * a note is hit and dense charts animate faster than sparse ones. */
int bb_keyframes_frame(const bb_kf_loop *loop, double elapsed, double span);
/* Camera at `t`. Each key's pose is reached at its timestamp after a short
 * move over its `speed`, and held until the next key moves; identity when the
 * level has no keys. */
void bb_keyframes_camera_at(const bb_keyframes *kf, double t, float *x, float *y, float *scale_x, float *scale_y);
/* Index of the background layer active at `t`, or -1. */
int bb_keyframes_background_index(const bb_keyframes *kf, double t);
/* Index of the video active at `t`, or -1. */
int bb_keyframes_video_index(const bb_keyframes *kf, double t);
/* Index of the voice bank active at `t`, or -1. */
int bb_keyframes_voice_bank_index(const bb_keyframes *kf, double t);

/* -------------------------------------------------------------------------
 * gameplay
 * ---------------------------------------------------------------------- */

enum { BB_JUDGE_PERFECT = 0, BB_JUDGE_GREAT, BB_JUDGE_GOOD, BB_JUDGE_BAD, BB_JUDGE_MISS, BB_JUDGE_COUNT };

#define BB_LIVES 4

typedef struct {
    int score;
    int combo;
    int max_combo;
    int counts[BB_JUDGE_COUNT];
    int judged;
    int total;
    int lives;          /* BB_LIVES at start, one heart per missed note */
    double health;      /* 0..1, kept for the HUD that is not life based */
    double accuracy;    /* accumulated weighted hits */
    double accuracy_max;
    bool failed;        /* true once every life is gone */
} bb_state;

void bb_state_init(bb_state *state, int total_notes);
/* delta = input time - note time, seconds. Returns a BB_JUDGE_* value. */
int bb_state_judge(bb_state *state, double delta);
void bb_state_miss(bb_state *state);
/* Retires notes that are past the hit window. `cursor` is advanced. */
void bb_state_tick(bb_state *state, double song_time, const bb_note *notes, int count, int *cursor);
double bb_state_accuracy(const bb_state *state);
const char *bb_judge_name(int judgement);

/* -------------------------------------------------------------------------
 * sha256 (staged file verification)
 * ---------------------------------------------------------------------- */

typedef struct {
    uint32_t state[8];
    uint64_t length;
    uint8_t block[64];
    size_t block_len;
} bb_sha256;

void bb_sha256_init(bb_sha256 *ctx);
void bb_sha256_update(bb_sha256 *ctx, const void *data, size_t len);
void bb_sha256_final(bb_sha256 *ctx, uint8_t out[32]);
int bb_sha256_file(const char *path, uint8_t out[32]);
void bb_hex(const uint8_t *bytes, size_t len, char *out, size_t out_len);

/* -------------------------------------------------------------------------
 * staged manifest
 * ---------------------------------------------------------------------- */

typedef struct {
    const char *path;
    unsigned long long size;
    const char *sha256;
} bb_manifest_file;

typedef struct {
    const char *id;
    const char *dir;
    const char *title;
    const char *character;
    const char *song;
    double song_offset;
    double note_offset;
    const bb_value *charts;
} bb_manifest_level;

typedef struct {
    int format;
    const char *engine;
    bb_manifest_level *levels;
    int level_count;
    bb_manifest_file *files;
    int file_count;
    unsigned long long total_bytes;
} bb_manifest;

int bb_manifest_load(bb_arena *arena, const char *path, bb_manifest *out);
/* Returns the number of files that are missing or do not match. */
int bb_manifest_verify(const bb_manifest *manifest, const char *root, int *checked);

/* -------------------------------------------------------------------------
 * install discovery (drag and drop mode)
 *
 * Scans the SD card for a game data tree instead of requiring a staged
 * manifest: any folder that holds <pack>/<level>/config/notes.cfg works, as
 * does a normal `Beat Banger` folder with its `data/` subfolder.
 * ---------------------------------------------------------------------- */

enum { BB_SOURCE_VERIFIED = 0, BB_SOURCE_SCANNED = 1 };
enum { BB_SCAN_OK = 0, BB_SCAN_NO_DATA = -1 };

typedef struct {
    const char *id;          /* level folder name */
    const char *root;        /* data root, e.g. "sdmc:/switch/Beat Banger/data" */
    const char *dir;         /* "<pack>/<level>" relative to root */
    const char *title;
    const char *character;
    const char *song;        /* absolute path, empty when the level has no audio */
    const char *chart_file;  /* legacy 1.x chart.cfg path, empty for notes.cfg levels */
    const char *chart_names; /* "Virgin/Normal/Expert" */
    double bpm;
    double song_offset;
    int chart_count;
    int note_count;
    int song_ok;             /* song exists and starts with an OggS header */
    int coming_soon;         /* meta.cfg marks this level as unreleased */
    int order;               /* meta.cfg level_index: retail order inside its pack */
    unsigned char color[3];  /* meta.cfg character colour, used by level select */
} bb_level;

typedef struct {
    const char *root;
    const char *engine;
    const char *source_path; /* manifest that verified the data, if any */
    int source;              /* BB_SOURCE_* */
    bb_level *levels;
    int level_count;
    int verified_files;
    char tried[1024];        /* newline separated probe log for the error screen */
} bb_install;

/* Probes the well known locations under each search root, then walks them to
 * a bounded depth. Returns BB_SCAN_OK when at least one level was found. */
int bb_scan_install(bb_arena *arena, bb_install *out, const char *const *search_roots, int search_root_count);

/* Optional trace sink; the Switch front end points this at its boot log. */
void bb_scan_trace(const char *message);

/* -------------------------------------------------------------------------
 * 5x7 bitmap font (uppercase, digits, punctuation)
 * ---------------------------------------------------------------------- */

#define BB_FONT_W 5
#define BB_FONT_H 7

int bb_font_has(char c);
int bb_font_pixel(char c, int x, int y);

#endif /* BB_H */
