/*
 * The fork's momentary ramp of our Lab8's Hammy (library id 0x01000049, filter / pitch): its knobs 4-6 are
 * Momentary FS (0 off, 1-6 = footswitch A..F), Shift Time and Return Time (0-2000 ms). While the chosen footswitch
 * is down (not in scene mode) the block's Position (knob 3) moves from the knob's value to 100, and back to the
 * knob's value once it is let go, at a constant speed: the whole 0-100 in Shift Time going up, in Return Time
 * coming back (0 = at once). The Lab8 app did it in its audio loop (B:0x802521E8); here the main loop works out
 * the position and hands it to the audio over a few blocks (chain_ramp). The stored knob never changes.
 */
#pragma once

#include "model/rig.h"
#include <stdint.h>

#define HAMMY_ID        0x01000049u
#define HAMMY_POSITION  3
#define HAMMY_FS        4
#define HAMMY_SHIFT     5
#define HAMMY_RETURN    6

/* Footswitch `key` (0..5 = A..BANK +) went down / up: 1 when a Hammy of the preset takes it (the key's own links
   then do nothing until it is let go). */
int hammy_key(struct rig *r, int key, int down, uint32_t now);

/* Main loop: move the ramps on. */
void hammy_tick(struct rig *r, uint32_t now);
