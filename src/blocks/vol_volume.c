/*
 * Volume (VOL): the original's Volume (QME-200 V1.2.2, library entry 15.0, id 0x06000003) in C, its output bit for
 * bit (tools/check_stock.py; docs/stock_port.md). A gain on both channels: Volume / 100, 1 while bypassed.
 *
 * The gain g (0 after the Init, which does not read the knob) moves to its target by (target - g) / frames per
 * sample, the step held to +-VOL_GLIDE (the original's compares: a step of VOL_GLIDE or more is VOL_GLIDE, of
 * -VOL_GLIDE or less -VOL_GLIDE), and multiplies both channels. Single precision.
 *
 * VOL_GLIDE is waveod's: the original's 0.0002 takes 113 ms from 0 to 100, which a volume pedal outruns;
 * VOL_GLIDE takes 20 ms. Everything else is the original's bit for bit: tools/check_stock.py builds with
 * WVFX_STOCK_GLIDE, the original's step.
 */
#include "../sdk/wvfx.h"

#ifdef WVFX_STOCK_GLIDE
#define VOL_GLIDE 0.00019999999494757503f   /* the original's */
#else
#define VOL_GLIDE (1.0f / 882.0f)           /* 0 to 100 in 20 ms */
#endif

static const struct wvfx_param params[] = {
    { "Volume", 0.0f, 100.0f, 1.0f, 100.0f, 0, 0x15, 0x00, 0, 0, 0 },
};

struct state {
    float gain;
};

static int init(void *state, void *buffer, const struct wvfx_env *env, const float *k)
{
    struct state *s = state;
    (void)buffer;
    (void)env;
    (void)k;
    s->gain = 0.0f;
    return 0;
}

static void process(void *state, const struct wvfx_io *io)
{
    struct state *s = state;
    float target = io->enabled ? io->knobs[0] * 0.009999999776482582f : 1.0f;
    float g = s->gain, step = (target - g) / (float)(uint32_t)io->frames;
    /* the original's BGE / BLE / LT after VCMP: a NaN takes the BLE and the LT (-0.0002) */
    if (step >= VOL_GLIDE || !(step > -VOL_GLIDE))
        step = !(step >= 0.0f) ? -VOL_GLIDE : VOL_GLIDE;
    float *p = io->io;
    for (int i = 0; i < io->frames; i++, p += 2) {
        g += step;
        p[0] *= g;
        p[1] *= g;
    }
    s->gain = g;
}

const struct wvfx_desc vol_volume_block = {
    .magic = WVFX_MAGIC,
    .abi = WVFX_ABI,
    .id = WVFX_ID(WVFX_VOL, 0x100),
    .menu = WVFX_VOL,
    .nparams = sizeof params / sizeof params[0],
    .name = "Volume",
    .category = "Volume",
    .params = params,
    .state_size = sizeof(struct state),
    .buffer_size = 0,
    .init = init,
    .process = process,
    .poll = 0,
};
