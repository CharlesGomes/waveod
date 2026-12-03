/*
 * Presets of our Lab8-based firmware (fw/lab8_import.c): a factory preset made into a record the way that firmware
 * writes one (0x54C bytes: CTRL 5 / 6 masks in "CTL1", six scenes, scene-key functions and a parallel config in
 * "SCN3"), decoded and imported, against what waveod's model must then hold.
 */
#include "engine/cabir.h"
#include "engine/cabmic.h"
#include "fw/bytes.h"
#include "fw/catalog.h"
#include "fw/crc32.h"
#include "fw/flash_map.h"
#include "fw/lab8_import.h"
#include "fw/library.h"
#include "fw/presets.h"
#include "fw/wv_preset.h"
#include "model/rig.h"
#include "model/route.h"
#include "platform/flash.h"
#include "test.h"
#include <stdlib.h>
#include <string.h>

#define REC_SIZE 0x54C

static uint8_t rec[REC_SIZE];
static struct preset p, q;
static struct library lib;

static int knob_of(int slot, int k)
{
    const struct preset_slot *s = &p.slot[slot];
    int menu, index;
    struct lib_entry e;
    struct lib_param prm;
    if (lib_locate(&lib, s->id, &menu, &index) != 0 || lib_entry(&lib, menu, index, &e) != 0 ||
        lib_param(&e, k, &prm) != 0)
        return -1;
    return prm.idx;
}

/* the SCN3 value encoding (firmware/ext/src/scenes.c encode_value) */
static unsigned put_value(uint8_t *o, float f)
{
    int i = (int)f;
    if ((float)i == f && i >= 0 && i <= 127) {
        o[0] = (uint8_t)i;
        return 1;
    }
    if ((float)i == f && i >= -32768 && i <= 32767) {
        o[0] = 0x80;
        put16le(o + 1, (uint16_t)(int16_t)i);
        return 3;
    }
    uint32_t u;
    memcpy(&u, &f, 4);
    o[0] = 0x81;
    put32le(o + 1, u);
    return 5;
}

struct change { int scene, slot, k; float v; };

static int find_param(const struct preset_scenes *sc, int slot, int knob)
{
    for (int i = 0; i < sc->nparams; i++)
        if (sc->param[i].slot == slot && sc->param[i].knob == knob)
            return i;
    return -1;
}

static const struct control *find_link(const struct preset_controls *c, int key, int mode, int action, int slot)
{
    for (int i = 0; i < c->count; i++)
        if (c->c[i].key == key && (c->c[i].modes & mode) && c->c[i].when == CW_PRESS && c->c[i].action == action &&
            c->c[i].slot == slot)
            return &c->c[i];
    return 0;
}

/* A Lab8 Cab entry has its own module's mic (Mic Type, Position X / Y / Z) after VOLUME, LOW CUT and HIGH CUT. On
   waveod's Cab / IR engine that module does not run: the item shows the three it reads, then the virtual mic;
   on the original's engine the entry's seven. A Cab placed keeps the Lab8 mic's defaults for the original's. */
static void test_lab8_cab_params(void)
{
    static struct catalog cat;
    if (catalog_open(&cat) != 0)
        return;
    struct lib_entry e;
    if (lib_entry(&cat.lib, MENU_CAB, 0, &e) != 0 || e.nparams <= CABIR_ENTRY_PARAMS)
        return;                             /* the original's library: its Cab entry has just the three */
    CHECK(e.nparams == 7, "the Lab8 Cab entry: %d parameters", e.nparams);
    for (int engine = 1; engine >= 0; engine--) {
        cabir_set_in_use(engine);
        struct catalog_item it;
        CHECK(catalog_item(&cat, MENU_CAB, 0, &it) == 0, "Cab 1");
        struct lib_param p;
        int idx[16] = {0}, n = it.nparams;
        for (int k = 0; k < n && k < 16; k++)
            idx[k] = catalog_param(&it, k, &p) == 0 ? p.idx : -1;
        if (engine) {
            CHECK(it.entry_nparams == CABIR_ENTRY_PARAMS && n == CABIR_ENTRY_PARAMS + CABMIC_PARAMS,
                  "waveod's engine: the entry's three, then the mic (%d + %d)", it.entry_nparams, n - it.entry_nparams);
            CHECK(idx[0] == CABIR_KNOB_VOLUME && idx[1] == CABIR_KNOB_LOW_CUT && idx[2] == CABIR_KNOB_HIGH_CUT,
                  "the three the engine reads: knobs %d %d %d", idx[0], idx[1], idx[2]);
            CHECK(idx[3] == CABMIC_KNOB_POSITION && idx[6] == CABMIC_KNOB_TYPE, "then the mic: knobs %d .. %d",
                  idx[3], idx[6]);
        } else {
            CHECK(!it.block && it.entry_nparams == 7 && n == 7, "the original's engine: the entry's seven (%d)", n);
        }
    }

    cabir_set_in_use(1);
    static struct rig r;                    /* a Cab placed on waveod's engine keeps the Lab8 mic's defaults */
    rig_init(&r, RIG_AVOID_NONE);
    int placed = -1;
    for (int cell = 0; cell < PRESET_SLOTS && placed < 0; cell++)
        placed = rig_place(&r, cell, MENU_CAB, 0);
    if (placed >= 0) {
        struct lib_param p;
        int kept = 1;
        for (int k = 3; k < e.nparams; k++)
            kept &= lib_param(&e, k, &p) == 0 && r.preset.slot[placed].knobs[p.idx] == p.def;
        CHECK(kept, "a Cab placed keeps the Lab8 mic's defaults in its knobs");
        CHECK(rig_mic_first(&r, placed) == CABIR_ENTRY_PARAMS, "the MIC screen's first parameter: %d",
              rig_mic_first(&r, placed));
    }
}

void test_lab8(void)
{
    test_lab8_cab_params();
    CHECK(lib_open(&lib, flash_ptr(FLASH_LIBRARY, 0x18), FLASH_LIBRARY_MAX) == 0, "effect library");
    struct preset_source src;
    presets_open(&src);
    presets_read(&src, 0, rec);
    CHECK(preset_decode(rec, &p) == 0 && p.count >= 6, "factory preset 01A: %d blocks", p.count);
    int s0 = p.order[0], s1 = p.order[1];

    /* CTRL 5 on A in stomp mode (the Lab8's function 0x24) */
    p.fs[FS_STOMP][0] = LAB8_FSF_CTRL5;
    memset(rec, 0xFF, sizeof rec);
    preset_encode(&p, 0, rec);
    CHECK(preset_decode(rec, &p) == 0, "re-decoded");
    uint32_t m = (1u << s0 | 1u << s1) | (1u << s1) << 12;    /* CTRL 5: s0 + s1, CTRL 6: s1 */
    uint8_t *c = rec + 0x3E2;
    memcpy(c, "CTL1", 4);
    c[4] = (uint8_t)m;
    c[5] = (uint8_t)(m >> 8);
    c[6] = (uint8_t)(m >> 16);
    c[7] = (uint8_t)(0xA5 ^ c[4] ^ c[5] ^ c[6]);

    /* six scenes, 1, 2, 5 and 6 captured: 1 = the image; 2 = s0 off, its parameter 0 at 7 and s1's 1 at 3.5;
       5 = s1's parameter 1 at -200; 6 = another preset volume */
    static const struct change ch[] = { { 1, 0, 0, 7.0f }, { 1, 1, 1, 3.5f }, { 4, 1, 1, -200.0f } };
    uint8_t *b = rec + PRESET_RECORD_SIZE;
    unsigned pos = 18, valid = 1 | 2 | 16 | 32;
    uint16_t now = 0;
    for (int i = 0; i < PRESET_SLOTS; i++)
        if (p.slot[i].menu >= 0 && p.slot[i].on)
            now |= (uint16_t)(1u << i);
    for (int s = 0; s < 6; s++) {
        if (!(valid >> s & 1))
            continue;
        uint16_t on = s == 1 ? (uint16_t)(now & ~(1u << s0)) : now;
        put16le(b + pos, on);
        b[pos + 2] = s == 5 ? (uint8_t)(p.volume + 10) : p.volume;
        unsigned at_n = pos + 3, n = 0;
        pos += 4;
        for (unsigned i = 0; i < sizeof ch / sizeof ch[0]; i++)
            if (ch[i].scene == s) {
                int slot = ch[i].slot ? s1 : s0;
                b[pos++] = (uint8_t)(slot * 15 + ch[i].k);
                pos += put_value(b + pos, ch[i].v);
                n++;
            }
        b[at_n] = (uint8_t)n;
    }
    pos += 3;                                           /* colours (flag 0): skipped by the import */
    uint8_t roles[7] = { 0, 0, 0, (uint8_t)(0x10 + s1), 0, 0x25, 0 };   /* D = block s1, BANK + = CTRL 6 */
    memcpy(b + pos, roles, sizeof roles);
    pos += sizeof roles;
    /* paths: the first two blocks common, the next three A, the rest B, mix, levels 100 / 80, pans 20 / 80 */
    uint32_t r = 0;
    int na = 3, nb = p.count - 5;
    for (int i = 2; i < p.count; i++)
        r |= (uint32_t)(i < 5 ? 1 : 2) << (2 * p.order[i]);
    uint8_t par[8] = { (uint8_t)r, (uint8_t)(r >> 8), (uint8_t)(r >> 16), 1, 100, 80, 20, 80 };
    memcpy(b + pos, par, sizeof par);
    pos += sizeof par;
    put32le(b, 0x334E4353u);
    b[4] = 1;
    b[5] = 6;
    put16le(b + 6, (uint16_t)pos);
    put32le(b + 8, crc32(0, rec, PRESET_RECORD_SIZE));
    b[16] = (uint8_t)valid;
    b[17] = 1 | 2 | 4;
    put32le(b + 12, crc32(0, b + 16, pos - 16));

    const char *out = getenv("WAVEOD_LAB8_RECORD");        /* tools/check_lab8.py --presets: the record to store */
    if (out) {
        FILE *f = fopen(out, "wb");
        if (f) {
            fwrite(rec, 1, sizeof rec, f);
            fclose(f);
        }
    }
    CHECK(preset_decode(rec, &q) == 0, "the Lab8 record decodes");
    struct lab8_report rep;
    CHECK(lab8_import(rec, REC_SIZE, &q, &rep) == 1, "imported");

    /* CTRL 5 / 6: the fork runs them (FSF_CTRL5 / 6 on the keys, the masks in ctrl56) */
    CHECK(rep.ctrl56 == 1 && q.ctrl56[0] == (uint16_t)(1u << s0 | 1u << s1) && q.ctrl56[1] == (uint16_t)(1u << s1),
          "CTRL 5 / 6 masks %#x / %#x", q.ctrl56[0], q.ctrl56[1]);
    int fn5 = 0;
    for (int i = 0; i < q.controls.count; i++)
        fn5 += q.controls.c[i].key == CK_A && (q.controls.c[i].modes & CM_STOMP) && q.controls.c[i].action == CA_FN &&
               q.controls.c[i].arg == LAB8_FSF_CTRL5;
    CHECK(fn5 == 1, "stomp A keeps CTRL 5");

    /* scene keys */
    CHECK(rep.roles == 2, "scene keys with a function: %d", rep.roles);
    CHECK(find_link(&q.controls, CK_D, CM_SCENE, CA_BLOCK, s1) && !find_link(&q.controls, CK_D, CM_SCENE, CA_SCENE, -1),
          "scene mode D = block %d instead of scene 4", s1);
    const struct control *f6 = find_link(&q.controls, CK_BANK_UP, CM_SCENE, CA_FN, -1);
    CHECK(f6 && f6->arg == LAB8_FSF_CTRL6, "scene mode BANK + = CTRL 6");

    /* scenes */
    const struct preset_scenes *sc = &q.scenes;
    CHECK(rep.scenes == 4 && sc->nparams == 2 && rep.params == 2 && !rep.params_dropped,
          "4 scenes, 2 scene parameters (%d / %d)", rep.scenes, sc->nparams);
    CHECK(rep.volume_dropped, "scene 6's preset volume reported");
    CHECK(sc->active == 0, "scene 1 (the image) active: %d", sc->active);
    CHECK(sc->on[1] == (uint16_t)(now & ~(1u << s0)) && sc->on[0] == now && sc->on[2] == now && sc->on[5] == now,
          "blocks on per scene");
    int k0 = knob_of(s0, 0), k1 = knob_of(s1, 1);
    int i0 = find_param(sc, s0, k0), i1 = find_param(sc, s1, k1);
    CHECK(i0 >= 0 && i1 >= 0, "parameters by knob position (%d, %d)", k0, k1);
    if (i0 >= 0 && i1 >= 0) {
        float img0 = p.slot[s0].knobs[k0], img1 = p.slot[s1].knobs[k1];
        CHECK(sc->param[i0].value[1] == 7.0f && sc->param[i0].value[0] == img0 && sc->param[i0].value[3] == img0,
              "slot %d: scene 2 at 7, the others at the image's %g", s0, img0);
        CHECK(sc->param[i1].value[1] == 3.5f && sc->param[i1].value[4] == -200.0f && sc->param[i1].value[5] == img1,
              "slot %d: scene 2 at 3.5 (float), scene 5 at -200 (s16)", s1);
    }

    /* paths */
    CHECK(rep.route == 1 && q.route.mode == ROUTE_PARALLEL && q.route.stored, "parallel routing (%d)", rep.route);
    CHECK(q.route.split == 2 && q.route.merge == 5, "split %d, merge %d", q.route.split, q.route.merge);
    CHECK(q.route.joint[JOINT_LEVEL_A] == 100 && q.route.joint[JOINT_LEVEL_B] == 80 &&
          q.route.joint[JOINT_PAN_A] == 20 && q.route.joint[JOINT_PAN_B] == 80 && q.route.joint[JOINT_MIX] == 50,
          "levels and pans");
    int lanes_ok = 1;
    for (int i = 0; i < p.count; i++) {
        int want = i < 2 ? i : i < 5 ? i : ROUTE_COLS + (i - 5);
        lanes_ok &= q.route.cell[p.order[i]] == want;
    }
    CHECK(lanes_ok && q.count == p.count, "cells: PRE in row 1, %d in lane A, %d in lane B", na, nb);
    uint8_t counts[ROUTE_LANES];
    route_counts(&q, counts);
    CHECK(counts[ROUTE_PRE] == 2 && counts[ROUTE_A] == 3 && counts[ROUTE_B] == nb && counts[ROUTE_POST] == 0,
          "the engine's lanes %d / %d / %d / %d", counts[0], counts[1], counts[2], counts[3]);

    /* the masks go through waveod's format (the fork's chunk 32) */
    {
        static uint8_t buf[WVP_MAX];
        static struct preset back;
        int n = wvp_encode(&q, buf, sizeof buf);
        CHECK(n > 0 && wvp_decode(buf, (unsigned)n, &back) == 0 && back.ctrl56[0] == q.ctrl56[0] &&
              back.ctrl56[1] == q.ctrl56[1], "CTRL 5 / 6 masks kept by waveod's format");
    }

    /* a damaged blob is ignored; the record alone is the original's preset with CTRL 5 / 6 */
    b[20] ^= 1;
    CHECK(preset_decode(rec, &q) == 0, "decoded again");
    lab8_import(rec, REC_SIZE, &q, &rep);
    CHECK(rep.scenes == 0 && rep.route == 0 && rep.ctrl56 == 1 && !preset_scenes_used(&q),
          "a broken SCN3 is skipped, CTL1 still read");

    /* a factory preset (no extras) stays as it is */
    presets_read(&src, 0, rec);
    memset(rec + PRESET_RECORD_SIZE, 0xFF, REC_SIZE - PRESET_RECORD_SIZE);
    preset_decode(rec, &q);
    CHECK(lab8_import(rec, REC_SIZE, &q, &rep) == 0, "nothing taken from a plain record");
}
