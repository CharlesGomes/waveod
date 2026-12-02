#include "model/hammy.h"
#include "engine/chain.h"
#include <string.h>
#include "platform/sdram_code.h"           /* main-loop code: SDRAM, not ITCM */

#define BLOCK_MS 1.4512f                    /* an audio block: 64 frames at 44.1 kHz */
#define FS_MODE_SCENE 2                     /* struct rig fs_mode (ui/ui_internal.h enum fs_mode) */

static struct {
    uint32_t loads;                         /* the preset the ramps belong to (struct rig loads) */
    uint8_t active[PRESET_SLOTS];           /* the slot's Position is the ramp's, not the knob's */
    uint8_t down[PRESET_SLOTS];             /* its footswitch is down */
    float value[PRESET_SLOTS];
    uint32_t last[PRESET_SLOTS];
} h;

static int is_hammy(const struct rig *r, int s)
{
    return rig_slot_used(r, s) && r->preset.slot[s].id == HAMMY_ID;
}

static void follow_preset(struct rig *r)
{
    if (h.loads != r->loads) {              /* another preset (or the same one again): nothing ramps */
        memset(&h, 0, sizeof h);
        h.loads = r->loads;
    }
}

int hammy_key(struct rig *r, int key, int down, uint32_t now)
{
    follow_preset(r);
    if (r->fs_mode == FS_MODE_SCENE && down)    /* scene mode: the keys are the scenes (as on our Lab8) */
        return 0;
    int taken = 0;
    for (int s = 0; s < PRESET_SLOTS; s++) {
        const float *k = r->preset.slot[s].knobs;
        if (!is_hammy(r, s) || (int)(k[HAMMY_FS] + 0.5f) != key + 1)
            continue;
        if (!down && !h.down[s])
            continue;
        taken = 1;
        h.down[s] = (uint8_t)(down != 0);
        if (down && !h.active[s]) {
            h.active[s] = 1;
            h.value[s] = k[HAMMY_POSITION];
            h.last[s] = now;
        }
    }
    return taken;
}

void hammy_tick(struct rig *r, uint32_t now)
{
    follow_preset(r);
    for (int s = 0; s < PRESET_SLOTS; s++) {
        if (!h.active[s])
            continue;
        if (!is_hammy(r, s)) {              /* the block went away */
            h.active[s] = h.down[s] = 0;
            continue;
        }
        const float *k = r->preset.slot[s].knobs;
        float dt = (float)(now - h.last[s]);
        h.last[s] = now;
        float target = h.down[s] ? 100.0f : k[HAMMY_POSITION];
        float ms = h.down[s] ? k[HAMMY_SHIFT] : k[HAMMY_RETURN];
        ms = ms < 0.0f ? 0.0f : ms > 2000.0f ? 2000.0f : ms;
        float move = ms > 0.0f ? 100.0f * dt / ms : 1e9f;
        float v = h.value[s];
        v = v < target ? (target - v <= move ? target : v + move) : (v - target <= move ? target : v - move);
        h.value[s] = v;
        int blocks = (int)(dt / BLOCK_MS);
        blocks = blocks < 1 ? 1 : blocks > 32 ? 32 : blocks;
        chain_ramp(&r->chain, s, HAMMY_POSITION, v, blocks);
        if (!h.down[s] && v == target)
            h.active[s] = 0;                /* back on the knob's value: the knob's again */
    }
}
