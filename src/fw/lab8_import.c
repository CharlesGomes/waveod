#include "fw/lab8_import.h"
#include "fw/bytes.h"
#include "fw/crc32.h"
#include "fw/flash_map.h"
#include "fw/library.h"
#include "platform/flash.h"
#include "platform/sdram.h"
#include <string.h>

#define CTL1_AT       0x3E2u
#define SCN3_MAGIC    0x334E4353u       /* "SCN3" */
#define SCN3_HDR      18u
#define LAB8_SCENES   6u
#define LAB8_PARAMS   15u               /* a slot's parameters in the SCN3 index (slot * 15 + parameter) */
#define PAR_BYTES     8u                /* slot_route.h SR_PACK_BYTES */
#define ROLE_BLOCK    0x10u
#define ROLE_CTRL     0x20u

/* ---------------------------------------------------------------- CTRL 5 / 6 */

static int ctl1_masks(const uint8_t *rec, uint16_t mask[2])
{
    const uint8_t *c = rec + CTL1_AT;
    if (memcmp(c, "CTL1", 4) != 0 || (uint8_t)(0xA5 ^ c[4] ^ c[5] ^ c[6]) != c[7])
        return 0;
    uint32_t m = (uint32_t)c[4] | (uint32_t)c[5] << 8 | (uint32_t)c[6] << 16;
    mask[0] = (uint16_t)(m & 0xFFF);
    mask[1] = (uint16_t)(m >> 12 & 0xFFF);
    return 1;
}

/* every link of CTRL 5 / 6 (a function waveod does not have) -> a block link per member, same key and mode */
static int convert_ctrl56(struct preset *p, const uint16_t mask[2])
{
    struct preset_controls *c = &p->controls;
    int done = 0;
    for (int i = c->count - 1; i >= 0; i--) {
        struct control l = c->c[i];
        if (l.action != CA_FN || (l.arg != LAB8_FSF_CTRL5 && l.arg != LAB8_FSF_CTRL6))
            continue;
        preset_control_remove(c, i);
        uint16_t m = mask[l.arg - LAB8_FSF_CTRL5];
        for (int pos = 0; pos < p->count; pos++) {
            int slot = p->order[pos];
            if (slot < 0 || slot >= PRESET_SLOTS || p->slot[slot].menu < 0 || !(m >> slot & 1))
                continue;
            struct control b = l;
            b.action = CA_BLOCK;
            b.slot = (int8_t)slot;
            b.arg = 0;
            b.off = b.on = 0.0f;
            preset_control_add(c, &b);
        }
        done++;
    }
    return done;
}

/* ---------------------------------------------------------------- scenes */

/* knob position of parameter `k` (library order) of a slot, or -1 */
static int knob_of(const struct library *lib, const struct preset_slot *s, int k)
{
    int menu = s->menu, index = 0;
    if (menu == MENU_CAB || menu == MENU_IR || menu == MENU_CLONE)
        index = 0;                      /* the engine's entry holds the parameters of every item */
    else if (lib_locate(lib, s->id, &menu, &index) != 0)
        return -1;
    struct lib_entry e;
    struct lib_param prm;
    if (lib_entry(lib, menu, index, &e) != 0 || k >= e.nparams || lib_param(&e, k, &prm) != 0)
        return -1;
    return prm.idx < PRESET_KNOBS ? prm.idx : -1;
}

static float bits_float(uint32_t u)
{
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}

/* one value of the blob (scenes.c encode_value); its length, 0 = broken */
static unsigned value_at(const uint8_t *b, unsigned left, float *out)
{
    if (left < 1)
        return 0;
    if (b[0] < 0x80) {
        *out = (float)b[0];
        return 1;
    }
    if (b[0] == 0x80 && left >= 3) {
        *out = (float)rds16(b + 1);
        return 3;
    }
    if (b[0] == 0x81 && left >= 5) {
        *out = bits_float(rd32(b + 1));
        return 5;
    }
    return 0;
}

struct lab8_scenes {
    uint8_t valid;
    uint16_t on[LAB8_SCENES];
    uint8_t vol[LAB8_SCENES];
    uint8_t has[LAB8_SCENES][PRESET_SLOTS][LAB8_PARAMS];
    float value[LAB8_SCENES][PRESET_SLOTS][LAB8_PARAMS];
    uint8_t roles[LAB8_SCENES];
    uint8_t has_roles;
    uint8_t par[PAR_BYTES];
    uint8_t has_par;
};

/* the SCN3 blob after the image; 0 = none (or not this image's) */
static int scn3_parse(const uint8_t *rec, unsigned len, struct lab8_scenes *out)
{
    memset(out, 0, sizeof *out);
    if (len < PRESET_RECORD_SIZE + SCN3_HDR)
        return 0;
    const uint8_t *b = rec + PRESET_RECORD_SIZE;
    unsigned room = len - PRESET_RECORD_SIZE, total = rd16(b + 6);
    if (rd32(b) != SCN3_MAGIC || b[4] != 1 || b[5] != LAB8_SCENES || total < SCN3_HDR || total > room)
        return 0;
    if (rd32(b + 8) != crc32(0, rec, PRESET_RECORD_SIZE) || rd32(b + 12) != crc32(0, b + 16, total - 16))
        return 0;
    unsigned flags = b[17], pos = SCN3_HDR, end = total;
    if (flags & 4) {                    /* the parallel config: the blob's last bytes */
        if (end < SCN3_HDR + PAR_BYTES)
            return 0;
        end -= PAR_BYTES;
        memcpy(out->par, b + end, PAR_BYTES);
        out->has_par = 1;
    }
    out->valid = b[16] & ((1u << LAB8_SCENES) - 1);
    for (unsigned s = 0; s < LAB8_SCENES; s++) {
        if (!(out->valid >> s & 1))
            continue;
        if (pos + 4 > end)
            return 0;
        out->on[s] = rd16(b + pos);
        out->vol[s] = b[pos + 2];
        unsigned n = b[pos + 3];
        pos += 4;
        while (n--) {
            if (pos + 2 > end)
                return 0;
            unsigned idx = b[pos++];
            float v;
            unsigned k = value_at(b + pos, end - pos, &v);
            if (!k)
                return 0;
            pos += k;
            unsigned slot = idx / LAB8_PARAMS, prm = idx % LAB8_PARAMS;
            if (slot < PRESET_SLOTS) {
                out->has[s][slot][prm] = 1;
                out->value[s][slot][prm] = v;
            }
        }
    }
    if ((flags & 1) && pos + LAB8_SCENES / 2 <= end)
        pos += LAB8_SCENES / 2;         /* the LED colours: waveod lights the key of the active scene */
    if ((flags & 2) && pos + LAB8_SCENES + 1 <= end) {
        memcpy(out->roles, b + pos, LAB8_SCENES);
        out->has_roles = 1;
    }
    return 1;
}

static int apply_scenes(struct preset *p, const struct lab8_scenes *ls, struct lab8_report *rep)
{
    static struct library lib SDRAM_BSS;
    if (lib_open(&lib, flash_ptr(FLASH_LIBRARY, 0x18), FLASH_LIBRARY_MAX) != 0)
        return 0;
    struct preset_scenes *sc = &p->scenes;
    memset(sc, 0, sizeof *sc);
    uint16_t used = 0, now = 0;
    for (int i = 0; i < PRESET_SLOTS; i++)
        if (p->slot[i].menu >= 0) {
            used |= (uint16_t)(1u << i);
            now |= (uint16_t)(p->slot[i].on ? 1u << i : 0);
        }
    int count = SCENE_COUNT < (int)LAB8_SCENES ? SCENE_COUNT : (int)LAB8_SCENES;
    for (int s = 0; s < SCENE_COUNT; s++)
        sc->on[s] = s < count && (ls->valid >> s & 1) ? (uint16_t)(ls->on[s] & used) : now;
    for (int s = 0; s < count; s++)
        if ((ls->valid >> s & 1) && ls->vol[s] != p->volume && rep)
            rep->volume_dropped = 1;

    /* the parameters some scene changes, every scene at its value (the image's where it has none) */
    for (int slot = 0; slot < PRESET_SLOTS; slot++) {
        if (p->slot[slot].menu < 0)
            continue;
        for (int k = 0; k < (int)LAB8_PARAMS; k++) {
            int any = 0;
            for (int s = 0; s < count; s++)
                any |= (ls->valid >> s & 1) && ls->has[s][slot][k];
            if (!any)
                continue;
            int knob = knob_of(&lib, &p->slot[slot], k);
            if (knob < 0)
                continue;
            if (sc->nparams >= SCENE_PARAMS) {
                if (rep)
                    rep->params_dropped++;
                continue;
            }
            struct scene_param *sp = &sc->param[sc->nparams++];
            sp->slot = (int8_t)slot;
            sp->knob = (int8_t)knob;
            for (int s = 0; s < SCENE_COUNT; s++)
                sp->value[s] = s < count && (ls->valid >> s & 1) && ls->has[s][slot][k] ?
                               ls->value[s][slot][k] : p->slot[slot].knobs[knob];
        }
    }

    /* the slots hold the active scene: the first one that is the saved image, else scene 1 played as it is */
    int active = -1;
    for (int s = 0; s < count && active < 0; s++) {
        int same = sc->on[s] == now;
        for (int i = 0; i < sc->nparams && same; i++)
            same = sc->param[i].value[s] == p->slot[sc->param[i].slot].knobs[sc->param[i].knob];
        if (same)
            active = s;
    }
    if (active < 0) {
        active = 0;
        for (int i = 0; i < PRESET_SLOTS; i++)
            if (used >> i & 1)
                p->slot[i].on = (uint8_t)(sc->on[0] >> i & 1);
        for (int i = 0; i < sc->nparams; i++)
            p->slot[sc->param[i].slot].knobs[sc->param[i].knob] = sc->param[i].value[0];
    }
    sc->active = (uint8_t)active;
    if (rep) {
        for (int s = 0; s < count; s++)
            rep->scenes += ls->valid >> s & 1;
        rep->params = sc->nparams;
    }
    return 1;
}

/* the function of each scene key that is not its scene: its links in scene mode instead of the scene */
static int apply_roles(struct preset *p, const struct lab8_scenes *ls)
{
    int done = 0;
    for (int s = 0; s < (int)LAB8_SCENES && s < CK_KEYS; s++) {
        unsigned r = ls->roles[s];
        int fn;
        if (r >= ROLE_BLOCK && r < ROLE_BLOCK + PRESET_SLOTS)
            fn = FSF_SLOT1 + (int)(r - ROLE_BLOCK);
        else if (r >= ROLE_CTRL && r < ROLE_CTRL + 4)
            fn = FSF_CTRL1 + (int)(r - ROLE_CTRL);
        else if (r == ROLE_CTRL + 4 || r == ROLE_CTRL + 5)
            fn = LAB8_FSF_CTRL5 + (int)(r - ROLE_CTRL - 4);
        else
            continue;
        struct preset_controls *c = &p->controls;
        for (int i = c->count - 1; i >= 0; i--)          /* the key's own scene-mode links go */
            if (c->c[i].key == s && (c->c[i].modes & CM_SCENE) && c->c[i].when == CW_PRESS) {
                c->c[i].modes &= (uint8_t)~CM_SCENE;
                if (!c->c[i].modes)
                    preset_control_remove(c, i);
            }
        int before = c->count;
        preset_controls_fn(p, c, fn, s, CM_SCENE, CW_PRESS);
        if (c->count == before) {                       /* nothing in it (an empty CTRL): the key stays silent */
            struct control none = { .key = (uint8_t)s, .modes = CM_SCENE, .when = CW_PRESS, .action = CA_NOTHING,
                                    .slot = -1 };
            preset_control_add(c, &none);
        }
        done++;
    }
    return done;
}

/* ---------------------------------------------------------------- parallel paths */

static int apply_route(struct preset *p, const uint8_t par[PAR_BYTES], struct lab8_report *rep)
{
    uint32_t roles = (uint32_t)par[0] | (uint32_t)par[1] << 8 | (uint32_t)par[2] << 16;
    int pre[PRESET_SLOTS], a[PRESET_SLOTS], b[PRESET_SLOTS], post[PRESET_SLOTS];
    int npre = 0, na = 0, nb = 0, npost = 0, stage = 0;     /* 0 before the split, 1 in it, 2 after the merge */
    for (int pos = 0; pos < p->count; pos++) {
        int slot = p->order[pos];
        if (slot < 0 || slot >= PRESET_SLOTS || p->slot[slot].menu < 0)
            continue;
        int role = (int)(roles >> (2 * slot) & 3);
        if (role == 1 || role == 2) {
            if (stage == 2)
                goto unsupported;                       /* a second parallel section */
            stage = 1;
            if (role == 1)
                a[na++] = slot;
            else
                b[nb++] = slot;
        } else if (stage == 0) {
            pre[npre++] = slot;
        } else {
            stage = 2;
            post[npost++] = slot;
        }
    }
    if (stage == 0)
        return 0;                                       /* every slot common: no routing */
    int dual = par[3] == 0 && npost == 0;               /* L/R with nothing after the merge: the two outputs */
    int lane_a = na ? na : 1;                           /* lane A keeps a column even when empty */
    if (npre + lane_a + (dual ? 0 : npost) > ROUTE_COLS || nb > ROUTE_COLS)
        goto unsupported;

    struct preset_route *r = &p->route;
    memset(r->cell, -1, sizeof r->cell);
    int col = 0;
    for (int i = 0; i < npre; i++)
        r->cell[pre[i]] = (int8_t)col++;
    r->split = (uint8_t)col;
    for (int i = 0; i < na; i++)
        r->cell[a[i]] = (int8_t)(r->split + i);
    r->merge = (uint8_t)(dual ? ROUTE_COLS : r->split + lane_a);
    for (int i = 0; i < npost; i++)
        r->cell[post[i]] = (int8_t)(r->merge + i);
    for (int i = 0; i < nb; i++)
        r->cell[b[i]] = (int8_t)(ROUTE_COLS + i);
    r->mode = dual ? ROUTE_DUAL : ROUTE_PARALLEL;
    r->stored = 1;
    r->joint[JOINT_BALANCE] = 50;
    r->joint[JOINT_LEVEL_A] = par[4] > 100 ? 100 : par[4];
    r->joint[JOINT_LEVEL_B] = par[5] > 100 ? 100 : par[5];
    r->joint[JOINT_MIX] = 50;
    if (par[3] == 0) {                                  /* L/R: A to the left, B to the right */
        r->joint[JOINT_PAN_A] = 0;
        r->joint[JOINT_PAN_B] = 100;
    } else {
        r->joint[JOINT_PAN_A] = par[6] > 100 ? 100 : par[6];
        r->joint[JOINT_PAN_B] = par[7] > 100 ? 100 : par[7];
    }

    /* the chain in path order: PRE, lane A, lane B, POST */
    int n = 0;
    for (int i = 0; i < npre; i++)
        p->order[n++] = (int8_t)pre[i];
    for (int i = 0; i < na; i++)
        p->order[n++] = (int8_t)a[i];
    for (int i = 0; i < nb; i++)
        p->order[n++] = (int8_t)b[i];
    for (int i = 0; i < npost; i++)
        p->order[n++] = (int8_t)post[i];
    p->count = (uint8_t)n;
    if (rep)
        rep->route = dual ? 2 : 1;
    return 1;

unsupported:
    if (rep)
        rep->route_dropped = 1;
    return 0;
}

/* ---------------------------------------------------------------- all of it */

int lab8_import(const uint8_t *rec, unsigned len, struct preset *p, struct lab8_report *rep)
{
    static struct lab8_scenes ls SDRAM_BSS;
    if (rep)
        memset(rep, 0, sizeof *rep);
    int any = 0;
    if (len >= PRESET_RECORD_SIZE && scn3_parse(rec, len, &ls)) {
        if (ls.valid)
            any |= apply_scenes(p, &ls, rep);
        if (ls.has_roles) {
            int n = apply_roles(p, &ls);
            if (rep)
                rep->roles = (uint8_t)n;
            any |= n > 0;
        }
        if (ls.has_par)
            any |= apply_route(p, ls.par, rep);
    }
    uint16_t mask[2];
    if (len >= PRESET_RECORD_SIZE && ctl1_masks(rec, mask)) {
        int n = convert_ctrl56(p, mask);
        if (rep)
            rep->ctrl56 = (uint8_t)n;
        any |= n > 0;
    }
    return any;
}
