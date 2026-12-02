/*
 * Presets saved by our Lab8-based firmware (the original's app with binary patches and a C extension), read into
 * waveod's model when they are loaded from the original's record store:
 *
 *   - CTRL 5 / CTRL 6 (the Lab8's footswitch functions 0x24 / 0x25, the fork's FSF_CTRL5 / 6): their block masks,
 *     a "CTL1" field the Lab8 writes in the record's padding at +0x3E2 ({'C','T','L','1', u16 + u8 = 24-bit mask,
 *     u8 check}; bits 0-11 CTRL 5, 12-23 CTRL 6, bit i = slot i), become the preset's `ctrl56`;
 *   - our six scenes ("SCN3", the record's 192 bytes after the 0x48C image, firmware/ext/src/scenes.c in the
 *     project that forked waveod): each scene's blocks on and the parameters that differ from the saved image
 *     become waveod's scenes (scene parameters by knob position); the footswitch function of each scene key
 *     (a scene, a block, CTRL 1-6) becomes the key's link in scene mode;
 *   - our parallel paths (the last 8 bytes of the SCN3 blob when its flag bit 2 is set, slot_route.h there): one
 *     parallel section (common slots, then A / B slots, then common slots) becomes waveod's routing grid.
 *
 * What waveod cannot hold is left out and counted in the report: a scene's preset volume, parameters past
 * SCENE_PARAMS, the scene LED colours, a second parallel section or lanes too long for a row.
 */
#pragma once

#include "fw/preset_format.h"
#include <stdint.h>

#define LAB8_FSF_CTRL5 FSF_CTRL5
#define LAB8_FSF_CTRL6 FSF_CTRL6

struct lab8_report {
    uint8_t ctrl56;             /* the CTRL 5 / 6 masks were read */
    uint8_t scenes;             /* scenes captured in the record (0 = no SCN3 blob read) */
    uint8_t params;             /* scene parameters taken */
    uint8_t params_dropped;     /* scene parameters past SCENE_PARAMS */
    uint8_t volume_dropped;     /* the scenes had different preset volumes */
    uint8_t roles;              /* scene keys with another function than their scene */
    uint8_t route;              /* 1 parallel, 2 dual L/R */
    uint8_t route_dropped;      /* a parallel config that waveod's grid cannot hold */
};

/* `p` was decoded from `rec` (`len` bytes: the record store's record size; the Lab8's is 0x54C) with its controls
   converted from the original's fields. Adds what the Lab8 extras give; 1 = something was taken. `rep` may be 0. */
int lab8_import(const uint8_t *rec, unsigned len, struct preset *p, struct lab8_report *rep);
