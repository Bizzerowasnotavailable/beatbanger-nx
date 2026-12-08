/* Deterministic judgement and scoring. No rendering, no timing source: the
 * caller supplies song time, so the same code runs in the Switch build and in
 * a desktop simulation. */
#include "bb.h"

#include <string.h>

#define W_PERFECT 0.045
#define W_GREAT 0.090
#define W_GOOD 0.135
#define W_BAD 0.180
#define HEALTH_PERFECT 0.010
#define HEALTH_GREAT 0.006
#define HEALTH_GOOD 0.002
#define HEALTH_BAD -0.020
#define HEALTH_MISS -0.045
#define SCORE_PERFECT 300
#define SCORE_GREAT 200
#define SCORE_GOOD 100
#define SCORE_BAD 50

void bb_state_init(bb_state *state, int total_notes)
{
    memset(state, 0, sizeof(*state));
    state->total = total_notes;
    state->health = 1.0;
    state->lives = BB_LIVES;
}

static void add_hit(bb_state *state, int judgement, double weight, int score)
{
    state->counts[judgement]++;
    state->judged++;
    state->score += score;
    state->accuracy += weight;
    state->accuracy_max += 1.0;
    /* Every landed note gives one heart back, up to the starting amount.
     * Hearts at full do not stack: no banked lives. */
    if (state->lives < BB_LIVES) {
        state->lives++;
    }
    if (judgement == BB_JUDGE_PERFECT || judgement == BB_JUDGE_GREAT || judgement == BB_JUDGE_GOOD) {
        state->combo++;
        if (state->combo > state->max_combo) {
            state->max_combo = state->combo;
        }
    } else {
        state->combo = 0;
    }
}

int bb_state_judge(bb_state *state, double delta)
{
    double distance = delta < 0.0 ? -delta : delta;
    int judgement;
    if (distance <= W_PERFECT) {
        judgement = BB_JUDGE_PERFECT;
        add_hit(state, judgement, 1.00, SCORE_PERFECT);
        state->health += HEALTH_PERFECT;
    } else if (distance <= W_GREAT) {
        judgement = BB_JUDGE_GREAT;
        add_hit(state, judgement, 0.75, SCORE_GREAT);
        state->health += HEALTH_GREAT;
    } else if (distance <= W_GOOD) {
        judgement = BB_JUDGE_GOOD;
        add_hit(state, judgement, 0.40, SCORE_GOOD);
        state->health += HEALTH_GOOD;
    } else if (distance <= W_BAD) {
        judgement = BB_JUDGE_BAD;
        add_hit(state, judgement, 0.15, SCORE_BAD);
        state->health += HEALTH_BAD;
        state->combo = 0;
    } else {
        return -1;
    }
    if (state->health > 1.0) {
        state->health = 1.0;
    }
    if (state->health < 0.0) {
        state->health = 0.0;
    }
    return judgement;
}

void bb_state_miss(bb_state *state)
{
    state->counts[BB_JUDGE_MISS]++;
    state->judged++;
    state->combo = 0;
    state->accuracy_max += 1.0;
    state->health += HEALTH_MISS;
    if (state->health < 0.0) {
        state->health = 0.0;
    }
    /* The play screen runs on hearts, not on the fractional health bar: four
     * missed notes end the run, one heart each. Health still moves so the
     * engine keeps the same numbers, but it never fails the player. */
    if (state->lives > 0) {
        state->lives--;
    }
    if (state->lives == 0 && state->total > 0) {
        state->failed = true;
    }
}

void bb_state_tick(bb_state *state, double song_time, const bb_note *notes, int count, int *cursor)
{
    while (*cursor < count) {
        const bb_note *note = &notes[*cursor];
        if ((double)note->t + W_BAD >= song_time) {
            break;
        }
        bb_state_miss(state);
        (*cursor)++;
    }
}

double bb_state_accuracy(const bb_state *state)
{
    if (state->accuracy_max <= 0.0) {
        return 1.0;
    }
    return state->accuracy / state->accuracy_max;
}

const char *bb_judge_name(int judgement)
{
    switch (judgement) {
    case BB_JUDGE_PERFECT: return "PERFECT";
    case BB_JUDGE_GREAT: return "GREAT";
    case BB_JUDGE_GOOD: return "GOOD";
    case BB_JUDGE_BAD: return "BAD";
    case BB_JUDGE_MISS: return "MISS";
    default: return "";
    }
}
