#include "editor/lzo.h"
#include "platform/sdram.h"
#include <string.h>
#include "platform/sdram_code.h"           /* main-loop code: SDRAM, not ITCM */

/* lzo1x_decompress_safe's state machine (also tools/htmidi.py): literal runs and matches with 1-, 2- and
   3-byte distances; the end marker is a 16..23 match of distance 0 */
int lzo1x_decompress(const uint8_t *src, uint32_t n, uint8_t *dst, uint32_t *out_len)
{
    const uint8_t *ip = src, *end = src + n;
    uint8_t *op = dst, *const out_end = dst + *out_len;
    uint32_t t;
    enum { LOOP, FIRST_LITERAL, MATCH, MATCH_DONE, MATCH_NEXT } st = LOOP;

#define NEED_IN(k)  do { if ((uint32_t)(end - ip) < (uint32_t)(k)) return -1; } while (0)
#define NEED_OUT(k) do { if ((uint32_t)(out_end - op) < (uint32_t)(k)) return -1; } while (0)

    NEED_IN(1);
    if (*ip > 17) {
        t = *ip++ - 17u;
        NEED_IN(t);
        NEED_OUT(t);
        memcpy(op, ip, t);
        op += t;
        ip += t;
        st = t < 4 ? MATCH_NEXT : FIRST_LITERAL;
    }
    for (;;) {
        const uint8_t *m;
        switch (st) {
        case LOOP:
            NEED_IN(1);
            t = *ip++;
            if (t >= 16) {
                st = MATCH;
                break;
            }
            if (t == 0) {
                while (1) {
                    NEED_IN(1);
                    if (*ip)
                        break;
                    t += 255;
                    ip++;
                }
                t += 15u + *ip++;
            }
            NEED_IN(t + 3);
            NEED_OUT(t + 3);
            memcpy(op, ip, t + 3);
            op += t + 3;
            ip += t + 3;
            st = FIRST_LITERAL;
            break;
        case FIRST_LITERAL:
            NEED_IN(1);
            t = *ip++;
            if (t >= 16) {
                st = MATCH;
                break;
            }
            NEED_IN(1);
            m = op - (1 + 0x0800) - (t >> 2) - ((uint32_t)*ip++ << 2);
            if (m < dst)
                return -1;
            NEED_OUT(3);
            for (int k = 0; k < 3; k++)
                *op++ = m[k];
            st = MATCH_DONE;
            break;
        case MATCH:
            if (t >= 64) {
                NEED_IN(1);
                m = op - 1 - ((t >> 2) & 7) - ((uint32_t)*ip++ << 3);
                t = (t >> 5) - 1 + 2;
            } else if (t >= 32) {
                t &= 31;
                if (t == 0) {
                    while (1) {
                        NEED_IN(1);
                        if (*ip)
                            break;
                        t += 255;
                        ip++;
                    }
                    t += 31u + *ip++;
                }
                NEED_IN(2);
                m = op - 1 - ((uint32_t)(ip[0] | ip[1] << 8) >> 2);
                ip += 2;
                t += 2;
            } else if (t >= 16) {
                m = op - ((t & 8) << 11);
                t &= 7;
                if (t == 0) {
                    while (1) {
                        NEED_IN(1);
                        if (*ip)
                            break;
                        t += 255;
                        ip++;
                    }
                    t += 7u + *ip++;
                }
                NEED_IN(2);
                m -= (uint32_t)(ip[0] | ip[1] << 8) >> 2;
                ip += 2;
                if (m == op) {                  /* end of stream */
                    *out_len = (uint32_t)(op - dst);
                    return 0;
                }
                m -= 0x4000;
                t += 2;
            } else {
                NEED_IN(1);
                m = op - 1 - (t >> 2) - ((uint32_t)*ip++ << 2);
                t = 2;
            }
            if (m < dst)
                return -1;
            NEED_OUT(t);
            while (t--)
                *op++ = *m++;
            st = MATCH_DONE;
            break;
        case MATCH_DONE:
            t = ip[-2] & 3u;
            if (t == 0) {
                st = LOOP;
                break;
            }
            NEED_IN(t);
            NEED_OUT(t);
            memcpy(op, ip, t);
            op += t;
            ip += t;
            st = MATCH_NEXT;
            break;
        case MATCH_NEXT:
            NEED_IN(1);
            t = *ip++;
            st = MATCH;
            break;
        }
    }
#undef NEED_IN
#undef NEED_OUT
}

uint32_t lzo1x_store(const uint8_t *src, uint32_t n, uint8_t *dst)
{
    uint8_t *op = dst;
    if (n == 0) {
    } else if (n <= 238) {                  /* first byte > 17: a run of (byte - 17) literals */
        *op++ = (uint8_t)(n + 17);
        memcpy(op, src, n);
        op += n;
    } else {                                /* 0, k zero bytes, r: a run of 18 + 255 k + r literals */
        uint32_t k = (n - 18) / 255, r = (n - 18) % 255;
        if (r == 0) {
            k--;
            r = 255;
        }
        *op++ = 0;
        memset(op, 0, k);
        op += k;
        *op++ = (uint8_t)r;
        memcpy(op, src, n);
        op += n;
    }
    *op++ = 0x11;                           /* end of stream */
    *op++ = 0;
    *op++ = 0;
    return (uint32_t)(op - dst);
}

/* ---------------------------------------------------------------- compression (the fork's)
 *
 * Instructions written (the decompressor's names):
 *   first literals  17 + run (run 1..238), else a literal run below
 *   literal run     run - 3 (run 4..18), else 0, k zero bytes, r: 18 + 255 k + r (r 1..255); only where the
 *                   state before it is 0 (the stream's start or a match whose low bits are 0)
 *   M2              (len - 1) << 5 | ((dist - 1) & 7) << 2 | state, (dist - 1) >> 3       len 3..8, dist <= 0x800
 *   M3              32 | (len - 2), or 32, zeros, r for len - 2 > 31; then u16 (dist - 1) << 2 | state
 *                                                                                    dist <= 0x4000
 *   M4              16 | (d >> 11 & 8) | (len - 2), extended past 7; then u16 (d & 0x3FFF) << 2 | state,
 *                   d = dist - 0x4000 (1..0x7FFF)
 *   end             M4 with d = 0: 0x11 0 0
 * state = the literals copied after the match (1..3); a longer run is a literal run after a state-0 match.
 */
#define HASH_BITS 12
#define MIN_MATCH 3
#define MAX_DIST  0xBFFFu

static uint16_t lz_table[1u << HASH_BITS] SDRAM_BSS;

static uint32_t hash3(const uint8_t *p)
{
    uint32_t v = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16;
    return (v * 2654435761u) >> (32 - HASH_BITS);
}

struct lz_out {
    uint8_t *p, *end;
    int full;
};

static void out1(struct lz_out *o, uint32_t b)
{
    if (o->p < o->end)
        *o->p++ = (uint8_t)b;
    else
        o->full = 1;
}

/* a length past the field's own bits: zeros of 255, then the remainder (1..255) */
static void out_ext(struct lz_out *o, uint32_t rest)
{
    while (rest > 255) {
        out1(o, 0);
        rest -= 255;
    }
    out1(o, rest);
}

/* the literals before a match (or the end): `run` bytes at lit; `state` the last match's low bits to patch */
static void out_literals(struct lz_out *o, const uint8_t *lit, uint32_t run, uint8_t *state, int first)
{
    if (!run)
        return;
    if (first && run <= 238) {
        out1(o, 17 + run);
    } else if (!first && run <= 3) {
        *state |= (uint8_t)run;             /* in the last match's low bits */
    } else if (run <= 18) {
        out1(o, run - 3);
    } else {
        out1(o, 0);
        out_ext(o, run - 18);
    }
    for (uint32_t i = 0; i < run; i++)
        out1(o, lit[i]);
}

/* a match; its byte that holds the state (the following literals) goes to *state */
static void out_match(struct lz_out *o, uint32_t len, uint32_t dist, uint8_t **state)
{
    if (len <= 8 && dist <= 0x800) {
        out1(o, (len - 1) << 5 | ((dist - 1) & 7) << 2);
        *state = o->p - 1;
        out1(o, (dist - 1) >> 3);
        return;
    }
    if (dist <= 0x4000) {
        if (len - 2 <= 31) {
            out1(o, 32 | (len - 2));
        } else {
            out1(o, 32);
            out_ext(o, len - 2 - 31);
        }
        out1(o, ((dist - 1) << 2) & 0xFF);
        *state = o->p - 1;
        out1(o, (dist - 1) >> 6);
        return;
    }
    uint32_t d = dist - 0x4000;
    if (len - 2 <= 7) {
        out1(o, 16 | (d >> 11 & 8) | (len - 2));
    } else {
        out1(o, 16 | (d >> 11 & 8));
        out_ext(o, len - 2 - 7);
    }
    out1(o, ((d & 0x3FFF) << 2) & 0xFF);
    *state = o->p - 1;
    out1(o, (d & 0x3FFF) >> 6);
}

uint32_t lzo1x_compress(const uint8_t *src, uint32_t n, uint8_t *dst, uint32_t max)
{
    struct lz_out o = { dst, dst + max, 0 };
    uint8_t dummy = 0, *state = &dummy;
    uint32_t i = 0, lit = 0;
    int first = 1;
    memset(lz_table, 0xFF, sizeof lz_table);
    while (i + MIN_MATCH <= n) {
        uint32_t h = hash3(src + i), cand = lz_table[h];
        lz_table[h] = (uint16_t)i;
        uint32_t len = 0, dist = i - cand;
        if (cand != 0xFFFFu && cand < i && dist <= MAX_DIST) {
            while (i + len < n && src[cand + len] == src[i + len])
                len++;
        }
        /* worth it: 2 bytes for a short M2, 3 or more for the others */
        int ok = len >= MIN_MATCH && (len >= 4 || dist <= 0x800);
        if (!ok) {
            i++;
            continue;
        }
        out_literals(&o, src + lit, i - lit, state, first);
        first = 0;
        state = &dummy;
        out_match(&o, len, dist, &state);
        for (uint32_t k = 1; k < len && i + k + MIN_MATCH <= n; k++)
            lz_table[hash3(src + i + k)] = (uint16_t)(i + k);
        i += len;
        lit = i;
    }
    out_literals(&o, src + lit, n - lit, state, first);
    out1(&o, 0x11);
    out1(&o, 0);
    out1(&o, 0);
    return o.full ? 0 : (uint32_t)(o.p - dst);
}
