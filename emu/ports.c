// SPDX-License-Identifier: GPL-2.0-only
/* Stand-in for the engine: the core ports read the real bits of the stream, and
 * every unit is done at once.  Nothing is decoded, but the firmware goes through
 * the whole picture, so two builds can be compared by what they write. */
#include "ports.h"
#include "regs.h"
#include <string.h>

static struct {
    uint32_t codec, len, at; /* bytes of the picture, position in it */
    const uint8_t *data;
    const uint32_t *hevc; /* rvcn_dec_message_hevc_t */
    uint32_t width, height;
    uint8_t nal[4096]; /* start of the current one, without escapes */
    uint32_t nal_len, bit;
    uint32_t x, y;        /* last HEVC block */
    uint32_t end_at, end; /* where the slice at end_at ends, see slice_end() */
    struct {
        uint32_t value, range, end, at;
        int count;
    } b; /* bool decoder of VP9 */
} s;

void ports_picture(uint32_t codec, const uint8_t *data, uint32_t len, uint32_t width,
                   uint32_t height, const uint32_t *hevc)
{
    memset(&s, 0, sizeof(s));
    s.codec = codec;
    s.data = data;
    s.len = len;
    s.width = width;
    s.height = height;
    s.hevc = hevc;
}

/* Copy the next NAL unit.  Returns the position behind its start code, 0 at the end. */
static uint32_t next_nal(uint32_t at, uint8_t *to, uint32_t *len)
{
    uint32_t zeros = 0;

    for (; at + 3 < s.len && (s.data[at] || s.data[at + 1] || s.data[at + 2] != 1); at++)
        ;
    if (at + 3 >= s.len)
        return 0;
    at += 3;
    *len = 0;
    for (uint32_t i = at; i < s.len && *len < sizeof(s.nal) - 8; i++) {
        if (zeros >= 2 && s.data[i] == 3) {
            zeros = 0;
            continue;
        }
        if (zeros >= 2 && s.data[i] == 1)
            break;
        zeros = s.data[i] ? 0 : zeros + 1;
        to[(*len)++] = s.data[i];
    }
    memset(to + *len, 0, 8);
    return at;
}

static uint32_t get(const uint8_t *p, uint32_t *bit, uint32_t n)
{
    uint32_t v = 0;

    for (; n; n--, (*bit)++)
        v = v << 1 | (*bit < 8 * sizeof(s.nal) ? p[*bit >> 3] >> (7 - (*bit & 7)) & 1 : 0);
    return v;
}

static uint32_t get_ue(const uint8_t *p, uint32_t *bit)
{
    uint32_t n = 0;

    while (n < 32 && !get(p, bit, 1))
        n++;
    return n > 31 ? 0xffffffffu : (1u << n) - 1 + get(p, bit, n);
}

/* Offsets in rvcn_dec_message_hevc_t, as in hevc.c of the firmware. */
enum { TILE_COLS = 33, TILE_ROWS = 34, COL_WIDTH = 36, ROW_HEIGHT = 74 };
#define PPS_TILES   0x800
#define PPS_UNIFORM 0x2000

static uint32_t hevc8(uint32_t n) { return s.hevc[n >> 2] >> ((n & 3) * 8) & 255; }
static uint32_t hevc16(uint32_t n) { return hevc8(n) | hevc8(n + 1) << 8; }

/* Where the next slice begins, or the number of blocks when there is none. */
static uint32_t next_slice(uint32_t blocks)
{
    static uint8_t nal[sizeof(s.nal)];
    uint32_t at = s.at, len, bit, type, n = 0;

    while ((at = next_nal(at, nal, &len))) {
        if (s.codec == JOB_H264) {
            type = nal[0] & 31;
            bit = 8;
            if (type == 1 || type == 5)
                return get_ue(nal, &bit);
            continue;
        }
        type = nal[0] >> 1 & 63;
        bit = 16;
        if (type > 21)
            continue;
        if (get(nal, &bit, 1))
            return blocks;
        if (type >= 16)
            (void)get(nal, &bit, 1);
        (void)get_ue(nal, &bit);
        if (s.hevc[1] & 1)
            (void)get(nal, &bit, 1);
        while ((1u << n) < blocks)
            n++;
        return get(nal, &bit, n);
    }
    return blocks;
}

/* The tile row or column that holds `at`: its first block and the one behind its last. */
static void find_tile(uint32_t at, uint32_t total, uint32_t tiles, uint32_t sizes, uint32_t *from,
                      uint32_t *to)
{
    uint32_t i;

    *from = 0;
    for (i = 1;; i++, *from = *to) {
        if (i >= tiles)
            *to = total;
        else if (s.hevc[1] & PPS_UNIFORM)
            *to = i * total / tiles;
        else
            *to = *from + hevc16(sizes + 2 * (i - 1)) + 1;
        if (at < *to || i >= tiles)
            return;
    }
}

/* Position of a block in the order of decoding, which goes tile by tile. */
static uint32_t tile_scan(uint32_t x, uint32_t y, uint32_t cols, uint32_t rows)
{
    uint32_t tiles = s.hevc[1] & PPS_TILES, left, right, top, bottom;

    find_tile(x, cols, tiles ? hevc8(TILE_COLS) + 1 : 1, COL_WIDTH, &left, &right);
    find_tile(y, rows, tiles ? hevc8(TILE_ROWS) + 1 : 1, ROW_HEIGHT, &top, &bottom);
    return top * cols + left * (bottom - top) + (y - top) * (right - left) + x - left;
}

/* The same for the end of the current slice.  It is asked for after every block. */
static uint32_t slice_end(uint32_t cols, uint32_t rows)
{
    uint32_t next;

    if (s.end_at != s.at) {
        next = next_slice(cols * rows);
        s.end = next < cols * rows ? tile_scan(next % cols, next / cols, cols, rows) : cols * rows;
        s.end_at = s.at;
    }
    return s.end;
}

static uint32_t get_bool(uint32_t p)
{
    uint32_t split = 1 + (((s.b.range - 1) * p) >> 8), v = s.b.value >= split << 8;

    if (v) {
        s.b.range -= split;
        s.b.value -= split << 8;
    } else
        s.b.range = split;
    for (; s.b.range < 128; s.b.range <<= 1) {
        s.b.value <<= 1;
        if (++s.b.count == 8) {
            s.b.count = 0;
            if (s.b.at < s.b.end)
                s.b.value |= s.data[s.b.at];
            s.b.at++;
        }
    }
    return v;
}

static uint32_t vp9_port(uint32_t p)
{
    uint32_t n = p >> 6;

    if (p == 0x800)
        return s.at < s.len ? s.data[s.at++] : 0;
    if ((p & 0xff) == 0xc)
        return get_bool(p >> 8);
    if ((p & 63) != 4)
        return 0;
    s.b.at = s.at; /* the next n bytes */
    s.at = n > s.len - s.at ? s.len : s.at + n;
    s.b.end = s.at;
    s.b.value = (s.b.at < s.len ? (uint32_t)s.data[s.b.at] << 8 : 0) |
                (s.b.at + 1 < s.len ? s.data[s.b.at + 1] : 0);
    s.b.at += 2;
    s.b.range = 255;
    s.b.count = 0;
    return 0;
}

uint32_t ports_move(struct vcn *c, uint32_t p, uint32_t in)
{
    uint32_t v, cols, rows, size;

    (void)in;
    if (s.codec == JOB_VP9)
        return vp9_port(p);
    if (p == 0)
        return get_ue(s.nal, &s.bit);
    if (p == 1) {
        v = get_ue(s.nal, &s.bit);
        return v & 1 ? (v + 1) / 2 : -(v / 2);
    }
    if ((p & 0xff) == 2)
        return get(s.nal, &s.bit, p >> 8);
    if (p == 4) {
        v = next_nal(s.at, s.nal, &s.nal_len);
        if (v) {
            s.at = v;
            s.bit = 0;
        }
        return v != 0;
    }
    if (s.codec == JOB_H264 && (p & 0x100ff) == 0x1000c) { /* end of the slice */
        v = c->mmio[VCN_MV_BLOCKS] >> (c->mmio[VCN_RECON_FIELD] != 0);
        size = next_slice(v);
        return (size == v ? v : size << (p >> 8 & 1)) << 13 | (((p >> 12) + 1) & 31) << 8;
    }
    if (s.codec == JOB_HEVC && (p & 0xff) == 9) {
        s.x = p >> 8 & 255;
        s.y = p >> 16 & 255;
    }
    if (s.codec == JOB_HEVC && (p & 0xff) == 0xa) {
        size = 8u << (hevc8(13) + hevc8(14));
        cols = (s.width + size - 1) / size;
        rows = (s.height + size - 1) / size;
        return tile_scan(s.x, s.y, cols, rows) + 1 == slice_end(cols, rows);
    }
    return 0;
}

int ports_rd(struct vcn *c, uint32_t r, uint32_t *v)
{
    switch (r) {
    case UVD_CGC_STATUS: *v = 0xffffffffu; return 1;              /* clocks run */
    case UVD_LMI_STATUS: *v = 0x7f; return 1;                     /* memory is idle */
    case UVD_SOFT_RESET: *v = c->mmio[r] | 0xfffc0000u; return 1; /* reset done */
    case VCN_READER_STATUS: *v = 0x3fc00000; return 1;            /* the reader has data */
    case VCN_PARSER_DONE: *v = 1; return 1;
    case VCN_RESIDUAL_STATUS: *v = 0x800; return 1;  /* scaling lists in use */
    case VCN_EVENT_STATUS: *v = 0x1000000; return 1; /* slice done */
    case VCN_WRITER_STATUS: *v = 2; return 1;        /* header written */
    case VCN_MEM_BUSY:
    case VCN_PARSER_STATUS:
    case VCN_PARSER_PENDING:
    case VCN_RESIDUAL_EVENT:
    case VCN_INTER_EVENT:
    case VCN_INTER_STATUS:
    case VCN_MV_EVENT:
    case VCN_MV_STATUS:
    case VCN_DEBLOCK_STATUS:
    case MDM_DMA_STATUS:
    case MDM_ENC_PIPE_BUSY: *v = 0; return 1; /* units are idle */
    case UVD_CTX_DATA:
        if (c->mmio[UVD_CTX_INDEX] != 0xa5)
            return 0;
        *v = 0x4cf0000;
        return 1;
    }
    return 0;
}
