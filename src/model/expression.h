/*
 * Expression pedals:
 *   - the reading: the board's 12-bit value (ADC1 averaging 32 conversions, read once a main loop pass, every 5 ms
 *     at most), the mean of the last two, is followed by a value that trails a moving pedal by EXP_TRAIL counts at
 *     most (a quick sweep: a couple of ms) and, inside that, closes in on it with a time constant of EXP_SETTLE_MS,
 *     which keeps a resting pedal's noise out (the QME-200's EXP 1 at rest: white, sd 6.3 counts, peaks of +-28).
 *     The value goes to the preset when it moved EXP_STEP counts, and once more EXP_SETTLE_REPORT_MS after the last
 *     time if it moved at all since (the last few counts of a pedal come to rest). The original reported the value averaged 1:3 per
 *     10 ms poll only after it moved 64 counts (or 16 counts for 21 polls in a row), on top of the main loop's own
 *     smoothing: on the pedal 100 ms behind a moving pedal and up to half a second to settle (FUN_0001AB10);
 *   - the position (FUN_000200D0): the value in the calibrated range (global settings, 0..255, taken at 12 bits),
 *     its first and last EXP_END_ZONE being the heel and the toe exactly, so a calibrated pedal reaches both ends.
 *     EXP 2 moves its targets linearly, EXP 1 with atan(tan(0.3) x) / 0.3 (each link adds its own curve,
 *     model/control.c), and pressing EXP 1 past the toe switch threshold presses the preset's toe key (CK_TOE: by
 *     default EXP A/B, flipping the preset between groups A and B), released below (max + 2 threshold) / 3.
 */
#pragma once

#include "fw/globals_format.h"
#include "model/control.h"

#define EXP_TRAIL     24.0f            /* 12-bit counts: 1 % of a calibrated travel, 4 sd of the noise at rest */
#define EXP_SETTLE_MS 60               /* inside the trail */
#define EXP_STEP      4                /* counts */
#define EXP_SETTLE_REPORT_MS 150
#define EXP_END_ZONE  0.02f            /* of the calibrated range, at each end: the heel and the toe */

struct expression {
    uint32_t polled_at;
    int16_t value[2];               /* the value the preset has (12 bit), -1 = none yet */
    int16_t last[2];                /* the previous reading */
    float y[2];                     /* the value following the readings */
    uint32_t sent_at[2];            /* when the value last went to the preset */
    uint8_t settle[2];              /* ... and it is still to go once more, exactly (EXP_SETTLE_REPORT_MS) */
    uint8_t toe;                    /* EXP 1 toe switch down */
    float pos[2];                   /* last position, applied again to a new preset */
    int16_t base[2], learn_v[2];    /* learning: the values it started from, where it last moved (0..255) */
    int8_t learn_key;               /* learning: the pedal moved far enough, -1 = none yet */
    uint32_t learn_at;              /* ... when it last moved */
};

void expression_init(struct expression *x);

/* Poll with the pedals' 12-bit values; 1 when the preset's parameters or blocks changed. The toe key's functions
   go to run. */
int expression_poll(struct expression *x, struct rig *r, const struct globals *g, const int raw[2],
                    control_run_fn run, void *ctx);

/* Learning which pedal the player uses (a link's key): from expression_learn_start on, expression_learn is
   polled instead of expression_poll and nothing acts. It returns CK_TOE when the toe switch is pressed, CK_EXP1A /
   CK_EXP1B (the preset's group) or CK_EXP2 when that pedal moved a quarter of its range and then rested
   LEARN_REST_MS (a stomp on the toe switch passes through the range first), else -1. */
#define LEARN_REST_MS 300
void expression_learn_start(struct expression *x);
int expression_learn(struct expression *x, const struct rig *r, const struct globals *g, const int raw[2]);

/* The pedal's current value, 0..255 (for calibrating). */
int expression_value(const struct expression *x, int n);

/* A pedal's position 0..1 (heel..toe) for its value (12 bit) and calibration, before EXP 1's curve. */
float expression_position(const struct globals *g, int n, int value);

/* A preset was loaded: its targets take the pedals' current positions (the original's load does the same). */
void expression_apply(const struct expression *x, struct rig *r);
