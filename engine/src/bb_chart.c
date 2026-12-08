/* Chart extraction for both the modern `charts` schema and the legacy
 * `chart` arrays (beat timestamps, list rows or object rows). */
#include "bb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void sort_notes(bb_note *notes, int count)
{
    for (int i = 1; i < count; i++) {
        bb_note key = notes[i];
        int j = i - 1;
        while (j >= 0 && notes[j].t > key.t) {
            notes[j + 1] = notes[j];
            j--;
        }
        notes[j + 1] = key;
    }
}

static void read_colors(const bb_value *data, bb_chartset *out)
{
    const bb_value *colors = bb_obj_get(data, "colors");
    if (!colors || colors->type != BB_V_OBJ) {
        return;
    }
    for (int lane = 0; lane < 8; lane++) {
        char key[8];
        snprintf(key, sizeof(key), "%d", lane);
        const bb_value *entry = bb_obj_get(colors, key);
        if (!entry || entry->type != BB_V_ARR) {
            continue;
        }
        for (int i = 0; i < 4; i++) {
            out->colors[lane][i] = (float)bb_vnum(bb_arr_at(entry, (size_t)i), i == 3 ? 255.0 : 255.0);
        }
        if (lane + 1 > out->color_count) {
            out->color_count = lane + 1;
        }
    }
}

static int load_modern(bb_arena *arena, const bb_value *data, bb_chartset *out)
{
    const bb_value *charts = bb_obj_get(data, "charts");
    size_t count = bb_arr_len(charts);
    if (count == 0) {
        return -1;
    }
    out->charts = (bb_chart *)bb_alloc(arena, sizeof(bb_chart) * count);
    if (!out->charts) {
        return -1;
    }
    out->chart_count = (int)count;

    for (size_t i = 0; i < count; i++) {
        const bb_value *node = bb_arr_at(charts, i);
        bb_chart *chart = &out->charts[i];
        chart->name = bb_vstr(bb_obj_get(node, "name"), "Chart");
        chart->icon = bb_vstr(bb_obj_get(node, "icon"), "");
        chart->rating = bb_vnum(bb_obj_get(node, "rating"), 0.0);
        chart->speed = bb_vnum(bb_obj_get(node, "speed"), 0.0);

        const bb_value *notes = bb_obj_get(node, "notes");
        size_t note_count = bb_arr_len(notes);
        if (note_count == 0) {
            continue;
        }
        chart->notes = (bb_note *)bb_alloc(arena, sizeof(bb_note) * note_count);
        if (!chart->notes) {
            return -1;
        }
        for (size_t n = 0; n < note_count; n++) {
            const bb_value *row = bb_arr_at(notes, n);
            bb_note *note = &chart->notes[chart->note_count++];
            note->t = (float)bb_vnum(bb_obj_get(row, "timestamp"), 0.0);
            note->hold_end = (float)bb_vnum(bb_obj_get(row, "hold_end_timestamp"), 0.0);
            note->lane = (uint8_t)bb_vint(bb_obj_get(row, "input_type"), 0);
            note->kind = (uint8_t)bb_vint(bb_obj_get(row, "note_modifier"), 0);
            note->trigger_voice = (uint8_t)(bb_vint(bb_obj_get(row, "trigger_voice"), 0) != 0);
            if (note->lane >= 8) {
                note->lane = 0;
            }
        }
        sort_notes(chart->notes, chart->note_count);
    }
    return 0;
}

static int load_legacy(bb_arena *arena, const bb_value *data, double bpm, bb_chartset *out)
{
    const bb_value *rows = bb_obj_get(data, "chart");
    size_t count = bb_arr_len(rows);
    if (count == 0) {
        return -1;
    }
    out->charts = (bb_chart *)bb_alloc(arena, sizeof(bb_chart));
    if (!out->charts) {
        return -1;
    }
    out->chart_count = 1;
    bb_chart *chart = &out->charts[0];
    chart->name = "Primary";
    chart->notes = (bb_note *)bb_alloc(arena, sizeof(bb_note) * count);
    if (!chart->notes) {
        return -1;
    }

    double beat = 60.0 / (bpm > 1.0 ? bpm : 128.0);
    for (size_t i = 0; i < count; i++) {
        const bb_value *row = bb_arr_at(rows, i);
        bb_note *note = &chart->notes[chart->note_count];
        if (row->type == BB_V_OBJ) {
            note->t = (float)(bb_vnum(bb_obj_get(row, "timestamp"), 0.0) * beat);
            note->hold_end = (float)(bb_vnum(bb_obj_get(row, "hold_end_timestamp"), 0.0) * beat);
            note->lane = (uint8_t)bb_vint(bb_obj_get(row, "input_type"), 0);
            note->kind = (uint8_t)bb_vint(bb_obj_get(row, "note_modifier"), 0);
            note->trigger_voice = (uint8_t)(bb_vint(bb_obj_get(row, "trigger_voice"), 0) != 0);
        } else if (row->type == BB_V_ARR && bb_arr_len(row) >= 2) {
            note->t = (float)(bb_vnum(bb_arr_at(row, 0), 0.0) * beat);
            note->hold_end = 0.0f;
            note->lane = (uint8_t)bb_vint(bb_arr_at(row, 1), 0);
            note->kind = (uint8_t)bb_vint(bb_arr_at(row, 2), 0);
            note->trigger_voice = 0;
        } else {
            continue;
        }
        if (note->lane >= 8) {
            note->lane = 0;
        }
        chart->note_count++;
    }
    sort_notes(chart->notes, chart->note_count);
    return chart->note_count > 0 ? 0 : -1;
}

double bb_chart_duration(const bb_chart *chart)
{
    double end = 0.0;
    for (int i = 0; i < chart->note_count; i++) {
        if ((double)chart->notes[i].t > end) {
            end = (double)chart->notes[i].t;
        }
        if ((double)chart->notes[i].hold_end > end) {
            end = (double)chart->notes[i].hold_end;
        }
    }
    return end;
}

int bb_chartset_load(bb_arena *arena, const char *notes_path, double bpm, bb_chartset *out)
{
    memset(out, 0, sizeof(*out));
    bb_value *data = bb_load_config(arena, notes_path);
    if (!data) {
        return -1;
    }
    read_colors(data, out);

    if (bb_obj_get(data, "charts") && load_modern(arena, data, out) == 0) {
        return out->chart_count;
    }
    if (load_legacy(arena, data, bpm, out) == 0) {
        return out->chart_count;
    }
    return 0;
}
