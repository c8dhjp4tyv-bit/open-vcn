// SPDX-License-Identifier: GPL-2.0-only
/* Stand-in for the engine: the core ports read the real bits of the stream, and
 * every unit is done at once.  Nothing is decoded, but the firmware goes through
 * the whole picture, so two builds can be compared by what they write. */
#include "ports.h"
#include <string.h>

enum { H264 = 7, HEVC = 0x10, VP9 = 0x11 };

static struct {
    uint32_t codec, len, at;            /* bytes of the picture, position in it */
    const uint8_t *data;
    const uint32_t *hevc;               /* rvcn_dec_message_hevc_t */
    uint32_t width, height;
    uint8_t nal[4096];                  /* start of the current one, without escapes */
    uint32_t nal_len, bit;
    uint32_t x, y;                      /* last HEVC block */
    struct { uint32_t value, range, end, at; int count; } b;    /* bool decoder of VP9 */
} s;

void ports_picture(uint32_t codec, const uint8_t *data, uint32_t len, uint32_t width, uint32_t height, const uint32_t *hevc)
{
    memset(&s, 0, sizeof(s));
    s.codec = codec; s.data = data; s.len = len; s.width = width; s.height = height; s.hevc = hevc;
}

/* Copy the next NAL unit.  Returns the position behind its start code, 0 at the end. */
static uint32_t next_nal(uint32_t at, uint8_t *to, uint32_t *len)
{
    uint32_t zeros = 0;

    for (; at + 3 < s.len && (s.data[at] || s.data[at + 1] || s.data[at + 2] != 1); at++) ;
    if (at + 3 >= s.len) return 0;
    at += 3;
    *len = 0;
    for (uint32_t i = at; i < s.len && *len < sizeof(s.nal) - 8; i++) {
        if (zeros >= 2 && s.data[i] == 3) { zeros = 0; continue; }
        if (zeros >= 2 && s.data[i] == 1) break;
        zeros = s.data[i] ? 0 : zeros + 1;
        to[(*len)++] = s.data[i];
    }
    memset(to + *len, 0, 8);
    return at;
}

static uint32_t get(const uint8_t *p, uint32_t *bit, uint32_t n)
{
    uint32_t v = 0;

    for (; n; n--, (*bit)++) v = v << 1 | (*bit < 8 * sizeof(s.nal) ? p[*bit >> 3] >> (7 - (*bit & 7)) & 1 : 0);
    return v;
}

static uint32_t get_ue(const uint8_t *p, uint32_t *bit)
{
    uint32_t n = 0;

    while (n < 32 && !get(p, bit, 1)) n++;
    return n > 31 ? 0xffffffffu : (1u << n) - 1 + get(p, bit, n);
}

static uint32_t hevc8(uint32_t n) { return s.hevc[n >> 2] >> ((n & 3) * 8) & 255; }

/* Where the next slice begins, or the number of blocks when there is none. */
static uint32_t next_slice(uint32_t blocks)
{
    static uint8_t nal[sizeof(s.nal)];
    uint32_t at = s.at, len, bit, type, n = 0;

    while ((at = next_nal(at, nal, &len))) {
        if (s.codec == H264) {
            type = nal[0] & 31; bit = 8;
            if (type == 1 || type == 5) return get_ue(nal, &bit);
            continue;
        }
        type = nal[0] >> 1 & 63; bit = 16;
        if (type > 21) continue;
        if (get(nal, &bit, 1)) return blocks;
        if (type >= 16) (void)get(nal, &bit, 1);
        (void)get_ue(nal, &bit);
        if (s.hevc[1] & 1) (void)get(nal, &bit, 1);
        while ((1u << n) < blocks) n++;
        return get(nal, &bit, n);
    }
    return blocks;
}

static uint32_t get_bool(uint32_t p)
{
    uint32_t split = 1 + (((s.b.range - 1) * p) >> 8), v = s.b.value >= split << 8;

    if (v) { s.b.range -= split; s.b.value -= split << 8; } else s.b.range = split;
    for (; s.b.range < 128; s.b.range <<= 1) {
        s.b.value <<= 1;
        if (++s.b.count == 8) { s.b.count = 0; if (s.b.at < s.b.end) s.b.value |= s.data[s.b.at]; s.b.at++; }
    }
    return v;
}

static uint32_t vp9_port(uint32_t p)
{
    uint32_t n = p >> 6;

    if (p == 0x800) return s.at < s.len ? s.data[s.at++] : 0;
    if ((p & 0xff) == 0xc) return get_bool(p >> 8);
    if ((p & 63) != 4) return 0;
    s.b.at = s.at;                                           /* the next n bytes */
    s.at = n > s.len - s.at ? s.len : s.at + n;
    s.b.end = s.at;
    s.b.value = (s.b.at < s.len ? (uint32_t)s.data[s.b.at] << 8 : 0) | (s.b.at + 1 < s.len ? s.data[s.b.at + 1] : 0);
    s.b.at += 2; s.b.range = 255; s.b.count = 0;
    return 0;
}

uint32_t ports_move(struct vcn *c, uint32_t p, uint32_t in)
{
    uint32_t v, cols, size;

    (void)in;
    if (s.codec == VP9) return vp9_port(p);
    if (p == 0) return get_ue(s.nal, &s.bit);
    if (p == 1) { v = get_ue(s.nal, &s.bit); return v & 1 ? (v + 1) / 2 : -(v / 2); }
    if ((p & 0xff) == 2) return get(s.nal, &s.bit, p >> 8);
    if (p == 4) {
        v = next_nal(s.at, s.nal, &s.nal_len);
        if (v) { s.at = v; s.bit = 0; }
        return v != 0;
    }
    if (s.codec == H264 && (p & 0x100ff) == 0x1000c) {       /* end of the slice */
        v = c->mmio[0x527] >> (c->mmio[0x380] != 0);
        size = next_slice(v);
        return (size == v ? v : size << (p >> 8 & 1)) << 13 | (((p >> 12) + 1) & 31) << 8;
    }
    if (s.codec == HEVC && (p & 0xff) == 9) { s.x = p >> 8 & 255; s.y = p >> 16 & 255; }
    if (s.codec == HEVC && (p & 0xff) == 0xa) {
        size = 8u << (hevc8(13) + hevc8(14));
        cols = (s.width + size - 1) / size;
        return s.y * cols + s.x + 1 == next_slice(cols * ((s.height + size - 1) / size));
    }
    return 0;
}

int ports_rd(struct vcn *c, uint32_t r, uint32_t *v)
{
    switch (r) {
    case 0x1eb: *v = 0xffffffffu; return 1;                  /* clocks run */
    case 0x227: *v = 0x7f; return 1;                         /* memory is idle */
    case 0x260: *v = c->mmio[r] | 0xfffc0000u; return 1;     /* reset done */
    case 0x406: *v = 0x3fc00000u; return 1;                  /* the reader has data */
    case 0x407: *v = 1; return 1;
    case 0x483: *v = 0x800; return 1;                        /* scaling lists in use */
    case 0x5a2: *v = 0x1000000; return 1;                    /* slice done */
    case 0x6d7: *v = 2; return 1;                            /* header written */
    case 0x38c: case 0x403: case 0x409: case 0x481: case 0x4c1: case 0x4c3: case 0x501: case 0x503: case 0x543:
    case 0x5c1: case 0x5c3: *v = 0; return 1;                /* units are idle */
    case 0x1e9:
        if (c->mmio[0x1e8] != 0xa5) return 0;
        *v = 0x4cf0000; return 1;
    }
    return 0;
}
