#include "model/expression.h"
#include "platform/time.h"
#include <string.h>

#define POLL_MS     5                       /* the board reads its ADC every 5 ms */
#define TAN_0_3     0.30933624f             /* tan(0.3) */

void expression_init(struct expression *x)
{
    memset(x, 0, sizeof *x);
    x->value[0] = x->value[1] = -1;
    x->pos[0] = x->pos[1] = 1.0f;           /* the original starts with both pedals at the top (FUN_000399F0) */
}

/* atan for |y| <= tan(0.3) (series, error below 1e-6 there) */
static float small_atan(float y)
{
    float y2 = y * y;
    return y * (1.0f - y2 * (1.0f / 3.0f - y2 * (0.2f - y2 * (1.0f / 7.0f - y2 / 9.0f))));
}

/* a new reading of pedal n at `now`, ms after the last one: 1 when the value followed moved */
static int sample(struct expression *x, int n, int raw, uint32_t now, uint32_t ms)
{
    raw = raw < 0 ? 0 : raw > 4095 ? 4095 : raw;
    if (x->value[n] < 0) {
        x->last[n] = x->value[n] = (int16_t)raw;
        x->y[n] = (float)raw;
        return 1;
    }
    float m = 0.5f * (float)(raw + x->last[n]), e = m - x->y[n];
    x->last[n] = (int16_t)raw;
    if (e > EXP_TRAIL)
        x->y[n] = m - EXP_TRAIL;
    else if (e < -EXP_TRAIL)
        x->y[n] = m + EXP_TRAIL;
    else
        x->y[n] += e * (float)ms / (float)(ms + EXP_SETTLE_MS);
    int v = (int)(x->y[n] + 0.5f), d = v - x->value[n];
    if (d >= EXP_STEP || d <= -EXP_STEP) {
        x->settle[n] = 1;
    } else if (!x->settle[n] || now - x->sent_at[n] < EXP_SETTLE_REPORT_MS) {
        return 0;
    } else {
        x->settle[n] = 0;                   /* at rest: the last few counts, once */
        if (!d)
            return 0;
    }
    x->value[n] = (int16_t)v;
    x->sent_at[n] = now;
    return 1;
}

float expression_position(const struct globals *g, int n, int value)
{
    /* the calibration is in steps of 16 counts: their middles */
    float lo = (float)g->exp_min[n] * 16.0f + 8.0f, hi = (float)g->exp_max[n] * 16.0f + 8.0f;
    if (hi <= lo)
        return 0.0f;
    float lin = ((float)value - lo) / (hi - lo);
    lin = (lin - EXP_END_ZONE) / (1.0f - 2.0f * EXP_END_ZONE);
    return lin < 0.0f ? 0.0f : lin > 1.0f ? 1.0f : lin;
}

/* FUN_000200D0 for pedal n with value v (12 bit) */
static void pedal(struct expression *x, struct rig *r, const struct globals *g, int n, int value,
                  control_run_fn run, void *ctx)
{
    if (n == 0) {
        int v = value >> 4, thr = g->exp_toe[0], hi = g->exp_max[0];
        if (!x->toe && v > thr) {
            x->toe = 1;
            control_press(r, CK_TOE, CM_ALL, 0, run, ctx);
        } else if (x->toe && v < (hi + 2 * thr) / 3) {
            x->toe = 0;
        }
    }
    float lin = expression_position(g, n, value);
    x->pos[n] = n == 0 ? small_atan(TAN_0_3 * lin) / 0.3f : lin;
    rig_exp(r, n == 0 ? r->preset.exp_group : 2, x->pos[n]);
}

int expression_poll(struct expression *x, struct rig *r, const struct globals *g, const int raw[2],
                    control_run_fn run, void *ctx)
{
    uint32_t now = time_ms(), ms = now - x->polled_at;
    if (ms < POLL_MS)
        return 0;
    x->polled_at = now;
    int moved = 0;
    for (int n = 0; n < 2; n++)
        if (sample(x, n, raw[n], now, ms > 100 ? 100 : ms) && (n == 0 || g->exp2_jack == EXP2_PEDAL)) {   /* FUN_000398A2 */
            pedal(x, r, g, n, x->value[n], run, ctx);
            moved = 1;
        }
    return control_exp_tick(r, now) || moved;
}

void expression_learn_start(struct expression *x)
{
    for (int n = 0; n < 2; n++)
        x->base[n] = (int16_t)(x->value[n] < 0 ? -1 : x->value[n] >> 4);
    x->learn_key = -1;
}

int expression_learn(struct expression *x, const struct rig *r, const struct globals *g, const int raw[2])
{
    uint32_t now = time_ms(), ms = now - x->polled_at;
    if (ms < POLL_MS)
        return -1;
    x->polled_at = now;
    for (int n = 0; n < 2; n++) {
        sample(x, n, raw[n], now, ms > 100 ? 100 : ms);
        if (n == 1 && g->exp2_jack != EXP2_PEDAL)
            continue;
        int v = x->value[n] >> 4, lo = g->exp_min[n], hi = g->exp_max[n];
        if (x->base[n] < 0)                 /* learning started before the first reading */
            x->base[n] = (int16_t)v;
        if (n == 0) {
            int thr = g->exp_toe[0];
            if (!x->toe && v > thr) {
                x->toe = 1;
                return CK_TOE;
            }
            if (x->toe && v < (hi + 2 * thr) / 3)
                x->toe = 0;
        }
        int d = v - x->base[n], span = hi > lo ? hi - lo : 255;
        if ((d < 0 ? -d : d) * 4 >= span) {
            int key = n == 1 ? CK_EXP2 : r->preset.exp_group ? CK_EXP1B : CK_EXP1A;
            int still = v - x->learn_v[n];
            if (x->learn_key != key || still > 2 || still < -2) {       /* moving: the rest starts again */
                x->learn_at = now;
                x->learn_v[n] = (int16_t)v;
            }
            x->learn_key = (int8_t)key;
        }
    }
    if (x->learn_key >= 0 && now - x->learn_at >= LEARN_REST_MS) {
        int k = x->learn_key;
        x->learn_key = -1;
        return k;
    }
    return -1;
}

int expression_value(const struct expression *x, int n)
{
    return n >= 0 && n < 2 && x->value[n] >= 0 ? x->value[n] >> 4 : 0;
}

/* on a preset load (FUN_00021666 calls FUN_000201D8 without telling the editor) */
void expression_apply(const struct expression *x, struct rig *r)
{
    r->quiet++;
    rig_exp(r, r->preset.exp_group, x->pos[0]);
    rig_exp(r, 2, x->pos[1]);
    r->quiet--;
}
