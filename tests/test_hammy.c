/*
 * The fork's momentary ramp of our Lab8's Hammy (model/hammy.h): on footswitch B (Momentary FS 2) Position goes
 * from its knob (20) to 100 in Shift Time's pace (200 ms for 0-100) and back in Return Time's (400 ms), the stored
 * knob untouched; scene mode and other keys leave it alone.
 */
#include "model/hammy.h"
#include "test.h"
#include <math.h>
#include <string.h>

static struct rig r;

/* where the audio is heading for the slot's Position: the ramp's target, else the knob word */
static float heading(int slot)
{
    for (int i = 0; i < CHAIN_RAMPS; i++)
        if (r.chain.ramp[i].left && r.chain.ramp[i].slot == slot && r.chain.ramp[i].knob == HAMMY_POSITION)
            return r.chain.ramp[i].target;
    return r.chain.slot[slot].knobs[HAMMY_POSITION];
}

static void settle(void)
{
    for (int i = 0; i < CHAIN_RAMPS; i++)
        r.chain.ramp[i].left = 0;           /* the interrupt took them */
}

void test_hammy(void)
{
    memset(&r, 0, sizeof r);
    for (int s = 0; s < PRESET_SLOTS; s++)
        r.preset.slot[s].menu = -1;
    r.loads = 1;
    struct preset_slot *h = &r.preset.slot[2];
    h->menu = MENU_FX;
    h->id = HAMMY_ID;
    h->knobs[HAMMY_POSITION] = 20.0f;
    h->knobs[HAMMY_FS] = 2.0f;              /* B */
    h->knobs[HAMMY_SHIFT] = 200.0f;
    h->knobs[HAMMY_RETURN] = 400.0f;
    r.chain.slot[2].knobs[HAMMY_POSITION] = 20.0f;

    CHECK(!hammy_key(&r, 0, 1, 0), "A is not the Hammy's");
    r.fs_mode = 2;
    CHECK(!hammy_key(&r, 1, 1, 0), "scene mode: B is a scene");
    r.fs_mode = 0;
    CHECK(hammy_key(&r, 1, 1, 0), "B down: the Hammy takes it");

    hammy_tick(&r, 50);                     /* 50 ms of 200 for 0-100: +25 */
    CHECK(fabsf(heading(2) - 45.0f) < 0.01f, "shift: 45 after 50 ms (%g)", heading(2));
    settle();
    hammy_tick(&r, 200);
    CHECK(heading(2) == 100.0f, "at 100, and it stays (%g)", heading(2));
    settle();
    CHECK(h->knobs[HAMMY_POSITION] == 20.0f, "the stored knob untouched");

    CHECK(hammy_key(&r, 1, 0, 200), "B up: the Hammy's too");
    hammy_tick(&r, 300);                    /* 100 ms of 400 for 0-100: -25 */
    CHECK(fabsf(heading(2) - 75.0f) < 0.01f, "return: 75 after 100 ms (%g)", heading(2));
    settle();
    hammy_tick(&r, 600);
    CHECK(heading(2) == 20.0f, "back on the knob (%g)", heading(2));
    settle();
    hammy_tick(&r, 700);
    int ramps = 0;
    for (int i = 0; i < CHAIN_RAMPS; i++)
        ramps += r.chain.ramp[i].left != 0;
    CHECK(!ramps, "then nothing moves it");

    h->knobs[HAMMY_SHIFT] = 0.0f;           /* 0 ms: at once */
    hammy_key(&r, 1, 1, 1000);
    hammy_tick(&r, 1001);
    CHECK(heading(2) == 100.0f, "shift 0: at once (%g)", heading(2));
    settle();
    r.loads = 2;                            /* another preset: nothing ramps */
    hammy_tick(&r, 1100);
    CHECK(!hammy_key(&r, 1, 0, 1100), "after a load the key's release is not the Hammy's");
}
