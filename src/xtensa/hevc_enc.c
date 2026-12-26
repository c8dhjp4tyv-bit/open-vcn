// SPDX-License-Identifier: GPL-2.0-only
/* HEVC encoder, 8 and 10 bit.  Several stages work on
 * different 64x64 blocks at the same time.  The firmware moves them on by one
 * block in each step.  "?" as in engine.c. */
#include "enc_engine.h"

/* Weight of a bit against distortion for each QP, divided by 4, in key pictures:
 * 3/4 of qp_weights. */
static const u32 key_weights[52] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  2,  2,  2,  2,  2,  3,  3,  3,
    4, 4, 5, 5, 6, 7, 8, 9, 10, 11, 12, 14, 15, 17, 19, 22, 24, 27, 30, 34, 38, 43, 48, 54, 61, 68,
};
static const u32 *const weights[2] = { key_weights, qp_weights };

/* Kinds of blocks to try (?), see plan_merge(). */
#define MERGE         0xfff0f0ffu
#define NO_MERGE      0xfff1f1ffu /* bit 16 for 16x16, bit 8 for 32x32 */
#define DETAIL_BITS   320u
#define FULL_PICTURES 16u

struct shape {
    u32 w, h, cols, rows, blocks, p;
    u32 per_slice;
    u32 sao, slots;        /* blocks that fit into the engine at once */
    u32 seen_w, seen_h;    /* without the padding */
    u32 qp;                /* without the QP map */
    u32 ten, rgb;          /* 10 bit output, RGB input */
    u32 thorough;          /* search longer */
    u32 amp, steps;        /* asymmetric halves; which parts of a pixel motion may have */
    u32 v22;               /* see encoder_is_22() */
    u32 activity;          /* busy blocks get a higher QP */
    u32 refresh, from, to; /* stripe of intra blocks: 1 rows, 2 columns */
};

static u32 weight_of(u32 qp, u32 p)
{
    u32 w = weights[p][qp];

    return 16u * w * w;
}

/* The last stage has a table of its own for 10 bit. */
static u32 weight_10bit(u32 qp)
{
    u32 w = weights[1][qp], f = qp < 42u ? 128u : qp < 45u ? 112u : qp < 47u ? 96u : 80u;

    if (qp < 23u)
        return 256u * w * w;
    if (qp < 27u)
        return 3200u;
    if (qp > 47u)
        return 16383u * 16u;
    return w * w * f + (qp == 43u ? 16u : 0u);
}

/* Grows by the factor 4 every 6 QPs. */
static u32 skip_limit(u32 qp)
{
    static const u32 last[6] = {
        0x55555, 0x6b836, 0x87755, 0xaaaab, 0xd706d, 0x10eeaa
    }; /* QP 46 to 51 */
    u32 n = 51u - qp, shift = 2u * (n / 6u), v = last[5u - n % 6u];

    return shift ? (v + (1u << (shift - 1u)) - 1u) >> shift : v;
}

static void place(u32 r, u32 limit_r, u32 start, u32 count)
{
    wr(r, start);
    wr(limit_r, lines(count));
}

static void line_buffers(volatile struct encoder *e, const struct shape *s)
{
    static const struct setting fixed_a[] = {
        { VCN_LINE_B(7), 0x810000 },
        { VCN_LINE_B_SIZE(7), 0x400 },
        { VCN_LINE_C(1), 0x10000000 },
    };
    static const struct setting fixed_b[] = {
        { VCN_LINE_A(11), 0x14000000 },
        { VCN_LINE_A_SIZE(11), 0x3206 },
        { VCN_LINE_A(12), 0x14000320 },
        { VCN_LINE_A_SIZE(12), 0x1e06 },
    };
    u32 half = s->w / 2u, a = half + 3u * s->cols, eighth = 0x10u + s->w / 8u;
    u32 start = s->rgb ? 0x100u : 0x80u, b = start + 2u * eighth + s->cols;
    u32 c = 0x500u + s->w + s->w / 4u, more = (s->slots << 9) + (s->rgb ? 0xff0u : 0u);

    SET(fixed_a);
    wr(VCN_LINE_C_SIZE(1), lines(half));
    place(VCN_LINE_C(3), VCN_LINE_C_SIZE(3), 0x1800000u | half, 3u * s->cols);
    wr(VCN_LINE_C(0), (s->slots << 26) | a);
    wr(VCN_LINE_C_SIZE(0), (s->slots << 13) | 4u);
    wr(VCN_LINE_D(2), s->slots << 25);
    wr(VCN_LINE_D_SIZE(2), (s->slots << 11) | 4u);
    wr(VCN_LINE_D(3), (s->slots << 25) | (s->slots << 7));
    wr(VCN_LINE_D_SIZE(3), (s->slots << 11) | 4u);
    if (s->rgb)
        color_buffers(e, (s->slots << 9) + a);
    SET(fixed_b);
    wr(VCN_LINE_B(0), 0x4000000u | start);
    wr(VCN_LINE_B_SIZE(0), lines(eighth));
    place(VCN_LINE_B(1), VCN_LINE_B_SIZE(1), 0x4000000u + start + eighth, eighth);
    place(VCN_LINE_B(2), VCN_LINE_B_SIZE(2), (s->cols << 23) | (start + 2u * eighth), s->cols);
    wr(VCN_LINE_B(8), 0x2000000u | b);
    wr(VCN_LINE_B_SIZE(8), 0x2007u);
    wr(VCN_LINE_B(4), 0x20010200u + b);
    wr(VCN_LINE_B_SIZE(4), 0x4006u);
    wr(VCN_LINE_C(2), 0x10010000u + more + a);
    wr(VCN_LINE_C_SIZE(2), 0x1006u);
    wr(VCN_LINE_B(6), 0x10010a00u + b);
    wr(VCN_LINE_B_SIZE(6), 0x1006u);
    wr(VCN_LINE_C(5), 0x10010200u + more + a);
    wr(VCN_LINE_C_SIZE(5), 0x2006u);
    wr(VCN_LINE_C(6), 0x8010600u + more + a);
    wr(VCN_LINE_C_SIZE(6), 0x806u);
    buffer(VCN_LINE_F(1), 0x8010000u | (s->slots << 8));
    buffer(VCN_LINE_F_SIZE(1), 0x806u);
    place(VCN_LINE_A(0), VCN_LINE_A_SIZE(0), 0xa000500u, s->w + s->w / 4u);
    if (s->p) {
        u32 set = s->v22 ? 0x18u : 0u;

        wr(VCN_LINE_D(0), 0x18000100u + (s->slots << 8));
        wr(VCN_LINE_D_SIZE(0), 0x1e002u);
        /* windows to the older picture */
        wr(VCN_LINE_A(3), 0xc000000u | c);
        wr(VCN_LINE_A_SIZE(3), 0x7803u);
        wr(VCN_LINE_B(3), 0xc000c00u + b);
        wr(VCN_LINE_B_SIZE(3), 0x7803u);
        buffer(VCN_LINE_G(0) + set, 0xc000000u);
        buffer(VCN_LINE_G_SIZE(0) + set, 0x7803u);
        buffer(VCN_LINE_G(1) + set, 0x6000780u);
        buffer(VCN_LINE_G_SIZE(1) + set, 0x1e03u);
        buffer(VCN_LINE_H(0), 0xc000000u);
        buffer(VCN_LINE_H_SIZE(0), s->v22 ? 0x6007803u : 0x4007803u);
        wr(VCN_LINE_A(6), 0x80020780u + c);
        wr(VCN_LINE_A_SIZE(6), 0x1006u);
        wr(VCN_LINE_A(4), 0x10000a80u + c);
        wr(VCN_LINE_A_SIZE(4), 0x2006u);
        buffer(VCN_LINE_G(2) + set, 0x10010960u);
        buffer(VCN_LINE_G_SIZE(2) + set, 0x1006u);
        buffer(VCN_LINE_F(0), 0x8021f00u + (s->slots << 8));
        buffer(VCN_LINE_F_SIZE(0), 0x806u);
        wr(VCN_LINE_B(5), 0x20011380u + b);
        wr(VCN_LINE_B_SIZE(5), 0x4006u);
    }
    wr(VCN_UNKNOWN_338, 0x400530edu + (s->w << 14));
}

static void motion_search(const struct shape *s)
{
    static const struct setting speed[] = {
        { VCN_SEARCH_TABLE_INDEX, 4 }, { VCN_SEARCH_TABLE_DATA, 4 }, { VCN_SEARCH_TABLE_INDEX, 5 },
        { VCN_SEARCH_TABLE_DATA, 0 },  { VCN_UNKNOWN_694, 0x10 },    { VCN_UNKNOWN_693, 0x805 },
    };

    wr(VCN_SEARCH_SIZE, 0x98000000u | (s->h >> 2 << 16) | s->w);
    wr(VCN_SEARCH_CTRL, s->ten ? 0x2251cu : 0x51cu);
    wr(VCN_SEARCH_DEPTH_68B, 0x4042020u);
    wr(VCN_SEARCH_DEPTH_68A, s->thorough ? 0x4042424u : 0x4041010u);
    wr(VCN_SEARCH_DEPTH_689, s->thorough ? 0x10102424u : 0x4041010u);
    wr(VCN_SEARCH_SHAPES, 0xe6801u | (s->amp ? 0x800000u : 0u));
    wr(VCN_UNKNOWN_68C, 0x100000u);
    SET(speed);
    wr(VCN_INTER_SIZE, (s->h >> 3 << 16) | s->w);
    wr(VCN_INTER_BLOCKS, 0xa0000000u + (s->h >> 2 << 16) + s->w);
    wr(VCN_INTER_LISTS, 4);
    wr(VCN_INTER_MODE, s->ten ? 0xaa10400u : 0xa10400u);
    wr(VCN_SEARCH_LIMIT_INDEX, 0x54u);
    wr(VCN_SEARCH_LIMIT_DATA, MERGE); /* the rest of the value has to be the same as in 0x692 */
}

static void picture(volatile struct encoder *e, const struct shape *s)
{
    static const struct setting modes[] = {
        { VCN_BUFFER_MAP_703, 0x333220 },
        { VCN_BUFFER_MAP_704, 0x352625 },
        { VCN_BUFFER_MAP_705, 0x1110 },
        { VCN_UNKNOWN_708, 0x3fa },
    };
    /* memory credits and time limits (?) */
    static const struct setting credits_a[] = {
        { VCN_SAMPLE_FORMAT_3A7, 0x1300c30 },
        { VCN_SAMPLE_FORMAT_3AA, 0x300b },
        { VCN_SAMPLE_FORMAT_39F, 0x300b },
    };
    static const struct setting credits_ten[] = {
        { VCN_SAMPLE_FORMAT_3A7, 0x313c0f30 },
        { VCN_SAMPLE_FORMAT_3AA, 0xc330b },
        { VCN_SAMPLE_FORMAT_39F, 0xc330b },
    };
    static const struct setting credits_p[] = {
        { VCN_UNKNOWN_4F9, 0x2006 },
        { VCN_BUFFER_MAP_4FA, 0x130330 },
    };
    static const struct setting credits_b[] = {
        { VCN_BUFFER_MAP_48B, 0x6263525 },  { VCN_BUFFER_MAP_494, 0x16221415 },
        { VCN_BUFFER_MAP_495, 0x33322018 }, { VCN_BUFFER_MAP_49B, 0x34 },
        { VCN_BUFFER_MAP_6CF, 0x16221415 }, { VCN_BUFFER_MAP_6D0, 0x341718 },
        { VCN_UNKNOWN_54E, 0x60b },         { VCN_UNKNOWN_54F, 0x4299aa5 },
    };
    static const struct setting clear[] = {
        { VCN_SEARCH_TABLE_INDEX, 0 }, { VCN_SEARCH_TABLE_DATA, 0 },  { VCN_UNKNOWN_6D8, 0 },
        { VCN_UNKNOWN_4A3, 0 },        { VCN_SEARCH_LIMIT_INDEX, 0 }, { VCN_SEARCH_LIMIT_DATA, 0 },
        { VCN_UNKNOWN_552, 0 },
    };
    u32 size = (s->h << 16) | s->w, no_filter = e->hevc.deblock.off != 0u;

    wr(VCN_ACTIVITY_SIZE, (s->rows << 21) | (s->cols << 12) | (s->activity ? 0x111u : 0u));
    if (!s->ten)
        table(VCN_SURFACE_UNKNOWN(8), 0x8020010u);
    wr(VCN_MV_SIZE, (s->rows << 15) | s->w);
    wr(VCN_MV_TILES, 0x12u);
    wr(VCN_MV_SLICE_START, 0);
    wr(VCN_MV_COL_SOURCE, s->p ? 0u : 0x20u);
    wr(VCN_MV_CTRL, s->sao ? 0x4110cu : 0x4010cu);
    wr(VCN_RESIDUAL_SIZE, 0x80000000u | size);
    wr(VCN_RESIDUAL_FORMAT,
       (s->ten ? 0x22u : 0u) | (s->amp ? 0x200u : 0u)); /* bits above 8: luma, chroma */
    wr(VCN_INTRA_MODE, HEVC_INTRA_CTB(6) | (e->hevc.misc.smoothing ? HEVC_INTRA_SMOOTHING : 0u) |
                           (e->hevc.misc.constrained_intra ? INTRA_CONSTRAINED : 0u));
    wr(VCN_RESIDUAL_SLICE, s->p ? 0x50010042u : 0x50010044u);
    wr(VCN_UNKNOWN_49C, s->slots << 16);
    wr(VCN_WRITER_SIZE, size);
    wr(VCN_HEVC_ENC_SPS, (s->ten ? 0x2400122u : 0x2400100u) | (s->amp ? 0x80000u : 0u));
    wr(VCN_UNKNOWN_6C9, 0x803033u);
    wr(VCN_HEVC_ENC_PPS, e->hevc.misc.qp_per_block ? 0x1cu : 0x18u);
    wr(VCN_ENC_SLICE_TYPE, (s->p ? 0x14001u : 0x14002u) | (s->sao ? 12u : 0u));
    wr(VCN_UNKNOWN_6C6, 1);
    wr(VCN_WRITER_MODE, 0x380u);
    wr(VCN_DEBLOCK_BLOCKS, 0x200000u | DEBLOCK_LOG2_TBS(4u) | DEBLOCK_LOG2_CTB(2u) |
                               DEBLOCK_ROWS(s->rows) | DEBLOCK_COLS(s->cols));
    wr(VCN_HEVC_DEBLOCK, (e->hevc.deblock.across_slices ? DEBLOCK_ACROSS_SLICES : 0u) |
                             (no_filter ? DEBLOCK_OFF : 0u) | DEBLOCK_TC(e->hevc.deblock.tc) |
                             DEBLOCK_BETA(e->hevc.deblock.beta) |
                             DEBLOCK_CR_OFFSET(e->hevc.deblock.cr_offset) |
                             DEBLOCK_CB_OFFSET(e->hevc.deblock.cb_offset));
    wr(VCN_DEBLOCK_SLICE, 0);
    wr(VCN_DEBLOCK_MODE, (no_filter ? 0x10u : 0u) | (s->sao ? 0u : 0x20u));
    set_filter_size(s->w >> 3, s->h >> 2);
    wr(VCN_OUTPUT_SIZE, size);
    wr(VCN_OUTPUT_MODE, (s->sao ? 0x1e000u : 0x12000u) | (s->ten ? 10u : 0u));
    SET(modes);
    if (s->p)
        motion_search(s);

    wr(VCN_BUFFER_CTRL, s->v22 ? 0xc0100u : 0x40100u);
    buffer(VCN_BUFFER_CREDITS(0), 0x00f215c8u); /* ? */
    buffer(VCN_BUFFER_CREDITS(1), 0x0ea30c41u);
    buffer(VCN_BUFFER_CREDITS(2), 0x13182dacu);
    wr(VCN_UNKNOWN_339, s->v22 ? 0x18460u : 0x10440u);
    wr(VCN_UNKNOWN_2CF, 0x600017u);
    encoder_input(e, 0x330c820u);
    if (s->ten)
        SET(credits_ten);
    else
        SET(credits_a);
    wr(VCN_SAMPLE_FORMAT_3AC, (s->ten ? 0xd0740u : 0x10440u) + (s->v22 ? 0x8020u : 0u));
    wr(VCN_BUFFER_MAP_50E, 0x2321u);
    if (s->p) {
        wr(VCN_UNKNOWN_686, s->v22 ? 0xc341820u : 0x8341820u);
        wr(VCN_UNKNOWN_687, s->v22 ? 0x3006u : 0x2006u);
        wr(VCN_BUFFER_MAP_4C7, s->v22 ? 0x346204u : 0x344204u);
        SET(credits_p);
    }
    wr(VCN_BUFFER_MAP_489, 0x12111000u);
    wr(VCN_BUFFER_MAP_48A, s->v22 ? 0x620004u : 0x420004u);
    SET(credits_b);
    line_buffers(e, s);
    if (s->rgb) {
        color_begin(e);
        wr(VCN_ACTIVITY_CTRL, 0x20fc4200u | (((s->h >> 4) - 1u) & 3u) << 15);
        wr(VCN_ACTIVITY_RULE, s->activity ? ACTIVITY_RULE(s->ten) : 0u);
        wr(VCN_ACTIVITY_SIZE, (s->rows << 21) | (s->cols << 12) | (s->activity ? 0x111u : 0u));
    }
    SET(clear);
    encoder_timers();
}

static u32 starts_slice(const struct shape *s, u32 n) { return n % s->per_slice == 0u; }
static u32 ends_slice(const struct shape *s, u32 n)
{
    return n + 1u == s->blocks || starts_slice(s, n + 1u);
}

/* Blocks of the same slice around block n, which can be predicted from:
 * 1 above, 2 above right, 4 above left, 8 left. */
static u32 around(const struct shape *s, u32 n)
{
    u32 x = n % s->cols, before = n % s->per_slice, a = 0; /* blocks of this slice before n */

    if (before >= s->cols)
        a = 1u;
    if (x + 1u < s->cols && before + 1u >= s->cols)
        a |= 2u;
    if (x && before > s->cols)
        a |= 4u;
    return a | (x && before ? 8u : 0u);
}

static u32 at(const struct shape *s, u32 n) { return ((n / s->cols) << 8) | (n % s->cols); }

/* The stages keep what they know of one row of blocks in rings. */
static u32 ring(const struct shape *s, u32 n) { return n % (s->cols + 2u); }
static u32 above(const struct shape *s, u32 n) { return n < s->cols ? 0u : ring(s, n - s->cols); }
static u32 above_right(const struct shape *s, u32 n)
{
    return n < s->cols ? 0u : ring(s, n - s->cols + 1u);
}

static u32 intra_bits(const struct shape *s, u32 n)
{
    u32 k = s->refresh == 2u ? n % s->cols : n / s->cols;

    if (!s->refresh || k < s->from || k >= s->to)
        return 0;
    return 0x20000000u | (k + 1u != s->to ? 0u : s->refresh == 2u ? 0x8000000u : 0x2000000u);
}

/* Blocks before the stripe are clean and must stay so: up to 3 blocks away the
 * search may not reach into it.  4 bits each for right and below, times 16. */
static u32 search_range(const struct shape *s, u32 n)
{
    u32 k = s->refresh == 2u ? n % s->cols : n / s->cols, near = s->from - k;

    if (!s->refresh || k >= s->from || near > 3u)
        return 0xffffu;
    return s->refresh == 2u ? 0xff0fu | (near << 6) : 0x0fffu | (near << 14);
}

static void copy_block(u32 slot, u32 from, u32 to, u32 how)
{
    wr(VCN_DMA_SLOT, slot);
    wr(MDM_DMA_CMD, from);
    wr(MDM_DMA_CMD, to);
    wr(MDM_DMA_CMD, how);
}

static u32 at_most(u32 n, u32 most) { return n < most ? n : most; }

/* An RGB block needs its neighbours: 2 lines above and below and 8 pixels at the
 * right.  What the block before has loaded is still there. */
static void load_colours(const struct shape *s, u32 n)
{
    u32 x = n % s->cols, y = n / s->cols, end = x + 1u == s->cols, bottom = y + 1u == s->rows,
        slot = (n & 1u) << 21;
    u32 wide = at_most((s->seen_w - 64u * x + 7u) & ~7u, 64u), high = at_most(s->h - 64u * y, 64u);
    u32 real = at_most(s->seen_h - 64u * y, high), missing = high - real, size;

    if (n > s->blocks)
        return;
    if (n == s->blocks) { /* the last ones out of the unit */
        copy_block(0x100000u, 0, 0, 0x8000u);
        return;
    }
    size = x == 0u ? 8u : !end ? 7u : wide > 16u ? (wide >> 3) - 2u : 0u;
    if (x == 0u)
        slot |= 0x80380u;
    if (end)
        slot |= ((74u - wide) << 6) | (wide == 8u ? 0x80000000u : 0u);
    if (high < 64u)
        slot |= 0x40000u;
    wr(VCN_DMA_SLOT, slot);
    wr(MDM_DMA_CMD, (s->ten ? 0x44000000u : 0x64000000u) | (y ? 64u * y - 2u : 0u) << 11 |
                        (x ? 8u * x + 1u : 0u));
    wr(MDM_DMA_CMD, 0x1000000u | (size << 8) | (real + (y ? 2u : 0u) + (bottom ? 0u : 2u)));
    wr(VCN_EFC_BLOCK_SIZE, (missing << 18) | ((64u - wide) >> 3 << 14) | (real << 7) | wide |
                               ((n & 1u) << 2) | (x == 0u));
    wr(VCN_UNKNOWN_39A, 0);
    wr(MDM_DMA_CMD, ((y ? 0u : 2u) + (bottom ? missing + 2u : 0u)) << 24 | (y ? 0u : 0xc00000u) |
                        (bottom ? 0x400000u : 0u) | 0x8802au);
    if (n + 1u == s->blocks) {
        wr(VCN_EFC_BLOCK_SIZE, 0);
        wr(VCN_UNKNOWN_39A, 0);
    }
}

/* Load block n of the source.  At the right and at the bottom the engine
 * repeats the last pixels. */
static void load_source(const struct shape *s, u32 n)
{
    u32 x = n % s->cols, y = n / s->cols, wide, high, real, how = y ? 0x88000u : 0x888000u,
        slot = x ? 0u : 0x100u;

    if (s->rgb) {
        load_colours(s, n);
        return;
    }
    if (n >= s->blocks)
        return;
    wide = at_most((s->seen_w - 64u * x + 7u) & ~7u, 64u);
    high = at_most(s->h - 64u * y, 64u);
    real = at_most(s->seen_h - 64u * y, high);
    if (wide < 64u)
        slot |= ((64u - wide) << 6) | 0x80u;
    if (high < 64u)
        slot |= 0x40000u;
    if (real < high)
        how |= ((high - real) << 24) | 0x400000u;
    copy_block(slot, (s->ten ? 0x44000000u : 0x64000000u) | (y << 17) | (x << 3),
               0x1000000u | ((n % s->slots) << 28) | (((wide >> 3) - 1u) << 8) | real, how);
}

/* The older picture.  Each row of blocks sees 48 lines more above and below.
 * They are loaded in pieces 64 wide that lie 32 to the right of the blocks. */
struct window {
    u32 row, x, slot;
};

static void load_piece(const struct shape *s, struct window *v, u32 width)
{
    u32 top = v->row ? 0u : 48u, y = v->row ? 64u * v->row - 48u : 0u, bottom = 64u * v->row + 112u;

    bottom = bottom > s->h ? bottom - s->h : 0u;
    copy_block(v->slot, 0x4c000000u | (y << 11) | (v->x >> 3),
               (v->slot << 27) | 0x1000000u | (((width >> 3) - 1u) << 8) | (160u - top - bottom),
               ((top + bottom) << 24) | (v->row ? 0u : 0xc00000u) | (bottom ? 0x400000u : 0u) |
                   (s->v22 ? 0x293030u : 0x292030u));
    v->slot = (v->slot + (width >> 5)) % 12u;
    v->x += width;
}

static void load_reference(const struct shape *s, struct window *v)
{
    u32 left = s->w - v->x;

    if (v->row >= s->rows)
        return;
    load_piece(s, v, left < 64u ? left : 64u);
    if (v->x < s->w)
        return;
    v->row++;
    v->x = 0;
    if (v->row < s->rows)
        load_piece(s, v, 32);
}

/* What the engine suggests to add to the QP, for the blocks under way. */
static volatile int extra_qp[4];

static int read_activity(const struct shape *s, u32 n)
{
    u32 i;
    int ok, extra;

    if (!s->activity || n >= s->blocks)
        return 1;
    ok = wait_idle(MDM_ENC_PIPE_BUSY, BUSY_EFC | BUSY_MIF_RD_CUR);
    (void)rd(VCN_UNKNOWN_197);
    extra = (int)rd(VCN_ACTIVITY_QP) >> 22;
    for (i = VCN_UNKNOWN_199; i <= VCN_UNKNOWN_19B; i++)
        (void)rd(i);
    extra_qp[n & 3u] = starts_slice(s, n) ? 0 : extra; /* the header already has the first QP */
    return ok;
}

static u32 qp_of(const struct shape *s, u32 n)
{
    int qp = (int)block_qp(s->qp, n, 1);

    if (!s->activity)
        return (u32)qp;
    qp += extra_qp[n & 3u];
    return qp < 1 ? 1u : qp > 51 ? 51u : (u32)qp;
}
static u32 slice_qp(const struct shape *s, u32 n)
{
    return block_qp(s->qp, n - n % s->per_slice, 1);
}

/* Stage 1 for P pictures: motion search. */
static void prepare_search(const struct shape *s, u32 n)
{
    u32 next = n + 1u < s->blocks ? n + 1u : 0u, qp = qp_of(s, n);

    wr(VCN_SEARCH_NEIGHBORS,
       (above(s, n) << 8) | above_right(s, n) | (s->h - 64u * (n / s->cols) < 64u ? 0x10000u : 0u));
    wr(VCN_SEARCH_SKIP, ((n % 6u) * 0x20800000u) | skip_limit(qp));
    wr(VCN_SEARCH_RANGE, ((next % s->cols) << 24) | 0x80000u | search_range(s, n) |
                             (starts_slice(s, n) ? 0x200000u : 0u) |
                             (next >= s->cols ? 0x800000u : 0u) |
                             (ends_slice(s, n) ? 0x400000u : 0u));
    /* Half the weight: at full weight more edges go wrong. */
    wr(VCN_SEARCH_BLOCK, (intra_bits(s, n) ? 0x40000000u : 0u) | ((n & 1u) << 25) | (qp << 18) |
                             ((weight_of(qp, s->p) >> 1) & ~15u) | around(s, n));
}

/* The engine has a fault: in blocks that take their motion from a neighbour ("merge")
 * it never codes the luma that is left over, only the chroma.  New detail in such a
 * block gets lost.  Without them there are no such marks, but a still background costs
 * more, 18 bits for 64x64 pixels.  So they are only allowed where the last picture took
 * few bits, and nowhere after a key picture and in every 16th. */
static u32 careful[64][2];

static void plan_merge(volatile struct encoder *e, const struct shape *s)
{
    u32 all = e->since_full == 0u, y;

    for (y = 0; y < s->rows; y++) {
        u32 a = e->detail[y][0], b = e->detail[y][1];

        if (y) {
            a |= e->detail[y - 1u][0];
            b |= e->detail[y - 1u][1];
        }
        if (y + 1u < s->rows) {
            a |= e->detail[y + 1u][0];
            b |= e->detail[y + 1u][1];
        }
        careful[y][0] = all ? ~0u : a | a << 1 | a >> 1 | b << 31;
        careful[y][1] = all ? ~0u : b | b << 1 | b >> 1 | a >> 31;
    }
    for (y = 0; y < 64u; y++)
        e->detail[y][0] = e->detail[y][1] = 0;
    e->since_full = s->p ? (e->since_full + 1u) % FULL_PICTURES : 0u;
}

/* The bits of block n - 1 are written, those of n not yet begun. */
static void note_bits(volatile struct encoder *e, const struct shape *s, u32 n)
{
    static u32 before;
    u32 bits = rd(VCN_WRITER_TOTAL), x = (n - 1u) % s->cols, y = (n - 1u) / s->cols;

    if (n && bits - before > DETAIL_BITS)
        e->detail[y][x >> 5] |= 1u << (x & 31u);
    before = bits;
}

static void start_search(const struct shape *s, u32 n)
{
    u32 x = n % s->cols, y = n / s->cols;

    wr(VCN_SEARCH_MERGE, careful[y][x >> 5] >> (x & 31u) & 1u ? NO_MERGE : MERGE);
    wr(VCN_SEARCH_START, ((n % 3u) << 28) | ((n % s->slots) << 25) | ((n % 6u) << 18) | at(s, n));
}

/* Stage 2: choose modes, transform. */
static void prepare_modes(const struct shape *s, u32 n)
{
    u32 qp = qp_of(s, n), weight = weight_of(qp, s->p) | 1u;

    wr(VCN_MODES_WEIGHT_4B8, weight);
    wr(VCN_MODES_WEIGHT_4B7, weight);
    wr(VCN_MODES_NEIGHBORS,
       (slice_qp(s, n) << 24) | (ring(s, n) << 16) | (above(s, n) << 8) | above_right(s, n));
    wr(VCN_MODES_WEIGHT_49D, (weight << 12) | 1u | (16u * weights[s->p][qp]));
    wr(VCN_MODES_BLOCK, (qp << 18) | intra_bits(s, n) | ((n % 3u) << 4) | around(s, n));
}

static void prepare_prediction(const struct shape *s, u32 n)
{
    static const u32 turn[6] = { 0, 3, 4, 1, 2, 5 };
    u32 a = around(s, n);

    wr(VCN_PREDICTION_BLOCK, ((n % 3u) << 24) | (weight_of(qp_of(s, n), s->p) << 6) |
                                 ((a & 8u) << 3) | ((a & 4u) << 3) | ((a & 2u) << 3) |
                                 ((a & 1u) << 3) | turn[n % 6u] | s->steps);
}

static void start_prediction(const struct shape *s, u32 n)
{
    wr(VCN_PREDICTION_START, (starts_slice(s, n) ? 0x80000000u : 0u) | ((n & 1u) << 28) |
                                 ((n % s->slots) << 25) | ((n % 6u) << 18) | at(s, n));
}

static void start_modes(const struct shape *s, u32 n)
{
    wr(VCN_MODES_START, ((n % s->slots) << 27) | ((n & 1u) * 0x120000u) |
                            (starts_slice(s, n) ? 0x10000u : 0u) |
                            (ends_slice(s, n) ? 0x40000000u : 0u) | at(s, n));
}

/* Stage 3: write the bits, filter. */
static void prepare_output(const struct shape *s, u32 n)
{
    u32 qp = qp_of(s, n);

    wr(VCN_OUTPUT_BLOCK, ((s->ten ? weight_10bit(slice_qp(s, n)) : weight_of(qp, s->p)) << 11) |
                             ((n & 1u) << 12) | (above(s, n) << 4) | around(s, n));
    wr(VCN_BITS_SLICE_QP, slice_qp(s, n) << 24);
    wr(VCN_BITS_BLOCK, ((n % 3u) << 18) | (qp << 12) | around(s, n));
}

static u32 output_word(const struct shape *s, u32 n)
{
    return ((n & 1u) << 20) | (starts_slice(s, n) ? 0x10000u : 0u) | at(s, n);
}

/* The CABAC state of the SAO flags goes from block to block. */
static void pass_sao_state(const struct shape *s, u32 n)
{
    if (s->sao)
        wr(VCN_SAO_STATE_IN, n ? rd(VCN_SAO_STATE_OUT) : 0x8080u);
}

static void start_filter(const struct shape *s, u32 n)
{
    u32 last = ends_slice(s, n);

    wr(VCN_FILTER_START, output_word(s, n) | (n % s->cols ? 0u : 0x1000000u) |
                             (n < s->cols ? 0x2000000u : 0u) | (last ? 0x4000000u : 0u));
}

static void start_output(const struct shape *s, u32 n)
{
    wr(VCN_OUTPUT_START,
       output_word(s, n) | ((n % s->slots) << 27) | (ends_slice(s, n) ? 0x40000u : 0u));
}

static void start_bits(const struct shape *s, u32 n)
{
    wr(VCN_BITS_START, output_word(s, n) | (ends_slice(s, n) ? 0x40000u : 0u));
}

static void header_gap(volatile struct encoder *e, u32 what, u32 first, int qp_delta)
{
    enum {
        FIRST_SLICE = 0x10001,
        SEGMENT = 0x10002,
        QP_DELTA = 0x10003,
        SAO = 0x10004,
        ACROSS = 0x10005,
        ADDRESS = 0x10006,
        DEPENDENT = 0x10007
    };
    u32 blocks = (e->init.width >> 6) * ((e->init.height + 63u) >> 6), bits = 0;

    if (what == FIRST_SLICE)
        push(first ? 0u : 1u, 1);
    if (first && (what == SEGMENT || what == DEPENDENT))
        push(0, 1);
    if (first && (what == SEGMENT || what == ADDRESS)) {
        while (blocks > 1u << bits)
            bits++;
        push(first, bits);
    }
    if (what == QP_DELTA)
        push_ue(qp_delta > 0 ? 2u * (u32)qp_delta - 1u : 2u * (u32)-qp_delta);
    if (what == SAO) /* luma, chroma */
        push(e->hevc.deblock.no_sao ? 0u : 3u, 2);
    if (what == ACROSS && !(e->hevc.deblock.off && e->hevc.deblock.no_sao))
        push(e->hevc.deblock.across_slices ? 1u : 0u, 1);
}

#define BUSY_COLOURS (BUSY_RD_CUR | BUSY_EFC)
#define BUSY_SEARCH  (BUSY_IME | BUSY_FETCH | BUSY_EFC)
#define BUSY_MODES   (BUSY_SIT | BUSY_WRITER | BUSY_COLOURS)
#define BUSY_ALL     (BUSY_SEARCH | BUSY_MODES)

static void start_slice(const struct shape *s, u32 n)
{
    wr(VCN_ENC_SLICE_QP, (slice_qp(s, n) << 22) | 0x2d983u);
}

/* The header of the slice that begins with block n.  The slice before is complete. */
static int slice_header(volatile struct encoder *e, const struct shape *s, u32 n)
{
    if (n) {
        fill_byte();
        wr(VCN_WRITER_CMD, WRITER_PUSH);
    }
    return write_header(e, header_gap, n, (int)slice_qp(s, n) - 26);
}

/* Fill the first stages. */
static int start_stages(const struct shape *s, struct window *v)
{
    int ok = 1;

    if (s->p) {
        if (s->rgb) {
            ok &= wait_idle(MDM_ENC_PIPE_BUSY, BUSY_COLOURS);
            load_source(s, 1);
        }
        load_piece(s, v, 160);
    } else {
        if (s->rgb)
            ok &= wait_idle(MDM_ENC_PIPE_BUSY, BUSY_COLOURS);
        load_source(s, 1);
        if (s->rgb) {
            ok &= wait_idle(MDM_ENC_PIPE_BUSY, BUSY_COLOURS);
            load_source(s, 2);
        }
    }
    wr(VCN_UNKNOWN_506, 0);
    start_slice(s, 0);
    if (!s->p)
        return ok;
    ok &= read_activity(s, 0);
    prepare_search(s, 0);
    ok &= wait_idle(MDM_ENC_PIPE_BUSY, BUSY_SEARCH);
    start_search(s, 0);
    ok &= wait_idle(MDM_ENC_PIPE_BUSY, BUSY_MODES);
    load_source(s, s->rgb ? 2u : 1u);
    load_reference(s, v);
    ok &= read_activity(s, 1);
    if (starts_slice(s, 1))
        start_slice(s, 1);
    prepare_search(s, 1);
    return ok;
}

/* All stages move on by one block: n + 1 is searched, n gets its modes, n - 1 is written. */
static int step_stages(volatile struct encoder *e, const struct shape *s, struct window *v, u32 n)
{
    u32 ahead = s->p ? n + 1u : n; /* the block that enters */
    int ok = 1;

    if (!s->p || n)
        ok &= read_activity(s, ahead);
    if (n && starts_slice(s, ahead))
        start_slice(s, ahead);
    prepare_modes(s, n);
    if (n)
        prepare_output(s, n - 1u);
    if (s->p) {
        prepare_prediction(s, n);
        if (n)
            prepare_search(s, n + 1u);
    }
    if (n && starts_slice(s, n - 1u))
        ok &= slice_header(e, s, n - 1u);
    if (s->p) {
        ok &= wait_idle(MDM_ENC_PIPE_BUSY, BUSY_SEARCH);
        start_search(s, n + 1u);
        start_prediction(s, n);
    }
    ok &= wait_idle(MDM_ENC_PIPE_BUSY, BUSY_MODES);
    if (n) {
        if (s->p)
            note_bits(e, s, n - 1u);
        pass_sao_state(s, n - 1u);
        start_filter(s, n - 1u);
    }
    start_modes(s, n);
    if (n) {
        start_output(s, n - 1u);
        start_bits(s, n - 1u);
    }
    load_source(s, n + (s->rgb ? 3u : 2u));
    if (s->p)
        load_reference(s, v);
    return ok;
}

/* The last block of a P picture: nothing more to search, so everything goes at once. */
static int last_step(volatile struct encoder *e, const struct shape *s, u32 n)
{
    int ok = 1;

    if (starts_slice(s, n - 1u))
        ok &= slice_header(e, s, n - 1u);
    ok &= wait_idle(MDM_ENC_PIPE_BUSY, BUSY_ALL);
    note_bits(e, s, n - 1u);
    pass_sao_state(s, n - 1u);
    prepare_modes(s, n);
    prepare_prediction(s, n);
    prepare_output(s, n - 1u);
    start_output(s, n - 1u);
    start_bits(s, n - 1u);
    start_modes(s, n);
    start_prediction(s, n);
    start_filter(s, n - 1u);
    return ok;
}

static int encode_blocks(volatile struct encoder *e, const struct shape *s)
{
    struct window v = { 0, 0, 0 };
    u32 n, last = s->blocks - 1u;
    int ok = start_stages(s, &v);

    for (n = 0; ok && n <= last; n++)
        ok = s->p && n == last ? last_step(e, s, n) : step_stages(e, s, &v, n);
    ok &= wait_idle(MDM_ENC_PIPE_BUSY, BUSY_ALL);
    if (!ok)
        return 0;
    if (starts_slice(s, last) && !slice_header(e, s, last))
        return 0;
    pass_sao_state(s, last);
    prepare_output(s, last);
    start_output(s, last);
    start_bits(s, last);
    start_filter(s, last);
    return wait_idle(MDM_ENC_PIPE_BUSY, BUSY_ALL);
}

/* Units that the encoder needs, and those for the motion search. */
#define CLOCKS                                                                                     \
    (SUVD_SIT | SUVD_SCM | SUVD_SDB | SUVD_SIT_HEVC | SUVD_SCM_HEVC | SUVD_SDB_HEVC | SUVD_ENT |   \
     SUVD_SIT_HEVC_ENC | SUVD_SITE | SUVD_EFC)
#define CLOCKS_SEARCH (SUVD_SMP | SUVD_IME | SUVD_IME_HEVC)

int hevc_encode(volatile struct encoder *e, u32 qp, struct encoder_result *r)
{
    struct shape s;
    u32 limit = encoder_limit(e);
    int ok;

    s.w = e->init.width;
    s.h = e->init.height;
    s.seen_w = s.w - e->init.padding_x;
    s.seen_h = s.h - e->init.padding_y;
    s.cols = s.w >> 6;
    s.rows = (s.h + 63u) >> 6;
    s.blocks = s.cols * s.rows;
    s.p = e->picture.type == PICTURE_P;
    s.sao = !e->hevc.deblock.no_sao;
    s.slots = s.sao ? 5u : 4u;
    s.qp = qp;
    s.ten = e->output.depth;
    s.amp = e->hevc.misc.no_amp == 0u;
    /* A 4K picture takes 25 ms on the PS5 with it and 9 ms without. */
    s.thorough = e->preset >= 2u || (e->preset == 1u && s.w * s.h <= 2560u * 1472u);
    s.steps = (e->hevc.misc.half_pel ? 0u : 0x100u) | (e->hevc.misc.quarter_pel ? 0u : 0x200u);
    s.v22 = (u32)encoder_is_22();
    s.per_slice = e->slices.mode == 0u && e->slices.blocks ? e->slices.blocks : s.blocks;
    s.rgb = (u32)input_is_rgb(e);
    s.activity = e->quality.by_activity &&
                 e->hevc.misc.qp_per_block; /* the stream must allow a QP for each block */
    /* The PS5 stops at pictures two blocks wide. */
    if (s.w < 192u || s.h < 128u || s.w > 4096u || s.h > 4096u || (s.w & 63u) || (s.h & 15u) ||
        e->hevc.misc.log2_min_cb || e->hevc.misc.cabac_init || e->init.padding_x > 62u ||
        e->init.padding_y > 14u || !encoder_accepts(e, limit))
        return 0;
    s.refresh = e->refresh.mode <= 2u && e->refresh.size ? e->refresh.mode : 0u;
    s.from = e->refresh.offset & 0xffffu;
    s.to = s.from + (e->refresh.size & 0xffffu);
    plan_merge(e, &s);
    start_qp_map(e);
    encoder_begin(CODEC_HEVC | CODEC_ENCODE, s.p ? ~(CLOCKS | CLOCKS_SEARCH) : ~CLOCKS,
                  s.ten ? 0x50000000u : 0u);
    encoder_surfaces(e, s.p, limit);
    picture(e, &s);
    ok = wait_idle(MDM_ENC_PIPE_BUSY, BUSY_ANY) & wait_idle(VCN_MEM_BUSY, 2u);
    wr(VCN_ACTIVITY_CTRL, (s.rgb ? 0x201c4200u : 0x1c4200u) |
                              (s.activity ? ACTIVITY_ON | 0x15u : 0u) |
                              (((s.h >> 4) - 1u) & 3u) << 15);
    if (s.rgb)
        ok &= wait_idle(VCN_EFC_BUSY, ~0u);
    load_source(&s, 0);
    if (!ok || !encode_blocks(e, &s))
        return give_up();
    (void)rd(VCN_BITS_START);
    (void)rd(VCN_UNKNOWN_70A);
    fill_byte();
    wr(VCN_WRITER_CMD, WRITER_PUSH);
    return encoder_end(r);
}
