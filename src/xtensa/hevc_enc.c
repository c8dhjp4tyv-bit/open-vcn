// SPDX-License-Identifier: GPL-2.0-only
/* HEVC encoder, 8 and 10 bit.  Several stages work on
 * different 64x64 blocks at the same time.  The firmware moves them on by one
 * block in each step.  "?" as in engine.c. */
#include "enc_engine.h"

/* Weight of a bit against distortion for each QP, divided by 4, in key pictures:
 * 3/4 of qp_weights. */
static const u32 key_weights[52] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 3, 3, 3,
    4, 4, 5, 5, 6, 7, 8, 9, 10, 11, 12, 14, 15, 17, 19, 22, 24, 27, 30, 34, 38, 43, 48, 54, 61, 68,
};
static const u32 *const weights[2] = { key_weights, qp_weights };

/* Kinds of blocks to try (?), see plan_merge(). */
#define MERGE           0xfff0f0ffu
#define NO_MERGE        0xfff1f1ffu     /* bit 16 for 16x16, bit 8 for 32x32 */
#define DETAIL_BITS     320u
#define FULL_PICTURES   16u

struct shape {
    u32 w, h, cols, rows, blocks, p;
    u32 per_slice;
    u32 sao, slots;                     /* blocks that fit into the engine at once */
    u32 seen_w, seen_h;                 /* without the padding */
    u32 qp;                             /* without the QP map */
    u32 ten, rgb;                       /* 10 bit output, RGB input */
    u32 thorough;                       /* search longer */
    u32 amp, steps;                     /* asymmetric halves; which parts of a pixel motion may have */
    u32 v22;                            /* see encoder_is_22() */
    u32 activity;                       /* busy blocks get a higher QP */
    u32 refresh, from, to;              /* stripe of intra blocks: 1 rows, 2 columns */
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
    static const u32 last[6] = { 0x55555, 0x6b836, 0x87755, 0xaaaab, 0xd706d, 0x10eeaa };       /* QP 46 to 51 */
    u32 n = 51u - qp, shift = 2u * (n / 6u), v = last[5u - n % 6u];

    return shift ? (v + (1u << (shift - 1u)) - 1u) >> shift : v;
}

static u32 lines(u32 n) { return (n << 4) | 6u; }

static void place(u32 r, u32 limit_r, u32 start, u32 count)
{
    wr(r, start);
    wr(limit_r, lines(count));
}

static void line_buffers(volatile struct encoder *e, const struct shape *s)
{
    static const struct setting fixed_a[] = {
        { 0x30b, 0x810000 }, { 0x317, 0x400 }, { 0x31d, 0x10000000 },
    };
    static const struct setting fixed_b[] = {
        { 0x2ef, 0x14000000 }, { 0x2ff, 0x3206 }, { 0x2f0, 0x14000320 }, { 0x300, 0x1e06 },
    };
    u32 half = s->w / 2u, a = half + 3u * s->cols, eighth = 0x10u + s->w / 8u;
    u32 start = s->rgb ? 0x100u : 0x80u, b = start + 2u * eighth + s->cols;
    u32 c = 0x500u + s->w + s->w / 4u, more = (s->slots << 9) + (s->rgb ? 0xff0u : 0u);

    SET(fixed_a);
    wr(0x325u, lines(half));
    place(0x31f, 0x327, 0x1800000u | half, 3u * s->cols);
    wr(0x31cu, (s->slots << 26) | a);
    wr(0x324u, (s->slots << 13) | 4u);
    wr(0x32eu, s->slots << 25);
    wr(0x332u, (s->slots << 11) | 4u);
    wr(0x32fu, (s->slots << 25) | (s->slots << 7));
    wr(0x333u, (s->slots << 11) | 4u);
    if (s->rgb)
        color_buffers(e, (s->slots << 9) + a);
    SET(fixed_b);
    wr(0x304u, 0x4000000u | start);
    wr(0x310u, lines(eighth));
    place(0x305, 0x311, 0x4000000u + start + eighth, eighth);
    place(0x306, 0x312, (s->cols << 23) | (start + 2u * eighth), s->cols);
    wr(0x30cu, 0x2000000u | b);
    wr(0x318u, 0x2007u);
    wr(0x308u, 0x20010200u + b);
    wr(0x314u, 0x4006u);
    wr(0x31eu, 0x10010000u + more + a);
    wr(0x326u, 0x1006u);
    wr(0x30au, 0x10010a00u + b);
    wr(0x316u, 0x1006u);
    wr(0x321u, 0x10010200u + more + a);
    wr(0x329u, 0x2006u);
    wr(0x322u, 0x8010600u + more + a);
    wr(0x32au, 0x806u);
    buffer(0x21, 0x8010000u | (s->slots << 8));
    buffer(0x2d, 0x806u);
    place(0x2e4, 0x2f4, 0xa000500u, s->w + s->w / 4u);
    if (s->p) {
        u32 set = s->v22 ? 0x18u : 0u;

        wr(0x32cu, 0x18000100u + (s->slots << 8));
        wr(0x330u, 0x1e002u);
        /* windows to the older picture */
        wr(0x2e7u, 0xc000000u | c);
        wr(0x2f7u, 0x7803u);
        wr(0x307u, 0xc000c00u + b);
        wr(0x313u, 0x7803u);
        buffer(0x38 + set, 0xc000000u);
        buffer(0x40 + set, 0x7803u);
        buffer(0x39 + set, 0x6000780u);
        buffer(0x41 + set, 0x1e03u);
        buffer(0x48, 0xc000000u);
        buffer(0x4c, s->v22 ? 0x6007803u : 0x4007803u);
        wr(0x2eau, 0x80020780u + c);
        wr(0x2fau, 0x1006u);
        wr(0x2e8u, 0x10000a80u + c);
        wr(0x2f8u, 0x2006u);
        buffer(0x3a + set, 0x10010960u);
        buffer(0x42 + set, 0x1006u);
        buffer(0x20, 0x8021f00u + (s->slots << 8));
        buffer(0x2c, 0x806u);
        wr(0x309u, 0x20011380u + b);
        wr(0x315u, 0x4006u);
    }
    wr(0x338u, 0x400530edu + (s->w << 14));
}

static void motion_search(const struct shape *s)
{
    static const struct setting speed[] = {
        { 0x69d, 4 }, { 0x69e, 4 },
        { 0x69d, 5 }, { 0x69e, 0 }, { 0x694, 0x10 }, { 0x693, 0x805 },
    };

    wr(0x688u, 0x98000000u | (s->h >> 2 << 16) | s->w);
    wr(0x696u, s->ten ? 0x2251cu : 0x51cu);
    wr(0x68bu, 0x4042020u);
    wr(0x68au, s->thorough ? 0x4042424u : 0x4041010u);
    wr(0x689u, s->thorough ? 0x10102424u : 0x4041010u);
    wr(0x695u, 0xe6801u | (s->amp ? 0x800000u : 0u));
    wr(0x68cu, 0x100000u);
    SET(speed);
    wr(0x4c8u, (s->h >> 3 << 16) | s->w);
    wr(0x4cbu, 0xa0000000u + (s->h >> 2 << 16) + s->w);
    wr(0x4c9u, 4);
    wr(0x4cau, s->ten ? 0xaa10400u : 0xa10400u);
    wr(0x4feu, 0x54u);
    wr(0x4ffu, MERGE);                  /* the rest of the value has to be the same as in 0x692 */
}

static void picture(volatile struct encoder *e, const struct shape *s)
{
    static const struct setting modes[] = {
        { 0x703, 0x333220 }, { 0x704, 0x352625 }, { 0x705, 0x1110 }, { 0x708, 0x3fa },
    };
    /* memory credits and time limits (?) */
    static const struct setting credits_a[] = {
        { 0x3a7, 0x1300c30 }, { 0x3aa, 0x300b }, { 0x39f, 0x300b },
    };
    static const struct setting credits_ten[] = {
        { 0x3a7, 0x313c0f30 }, { 0x3aa, 0xc330b }, { 0x39f, 0xc330b },
    };
    static const struct setting credits_p[] = {
        { 0x4f9, 0x2006 }, { 0x4fa, 0x130330 },
    };
    static const struct setting credits_b[] = {
        { 0x48b, 0x6263525 }, { 0x494, 0x16221415 }, { 0x495, 0x33322018 },
        { 0x49b, 0x34 }, { 0x6cf, 0x16221415 }, { 0x6d0, 0x341718 }, { 0x54e, 0x60b }, { 0x54f, 0x4299aa5 },
    };
    static const struct setting clear[] = {
        { 0x69d, 0 }, { 0x69e, 0 }, { 0x6d8, 0 }, { 0x4a3, 0 }, { 0x4fe, 0 }, { 0x4ff, 0 }, { 0x552, 0 },
    };
    u32 size = (s->h << 16) | s->w, no_filter = e->deblock[1] != 0u;

    wr(0x19fu, (s->rows << 21) | (s->cols << 12) | (s->activity ? 0x111u : 0u));
    if (!s->ten)
        table(8, 0x8020010u);
    wr(0x513u, (s->rows << 15) | s->w);
    wr(0x511u, 0x12u);
    wr(0x510u, 0);
    wr(0x514u, s->p ? 0u : 0x20u);
    wr(0x502u, s->sao ? 0x4110cu : 0x4010cu);
    wr(0x486u, 0x80000000u | size);
    wr(0x485u, (s->ten ? 0x22u : 0u) | (s->amp ? 0x200u : 0u));    /* bits above 8: luma, chroma */
    wr(0x487u, 0x80u | (e->misc[2] ? 0x100u : 0u) | (e->misc[3] ? 1u : 0u));
    wr(0x488u, s->p ? 0x50010042u : 0x50010044u);
    wr(0x49cu, s->slots << 16);
    wr(0x6c7u, size);
    wr(0x6c8u, (s->ten ? 0x2400122u : 0x2400100u) | (s->amp ? 0x80000u : 0u));
    wr(0x6c9u, 0x803033u);
    wr(0x6cau, e->misc[7] ? 0x1cu : 0x18u);
    wr(0x6cbu, (s->p ? 0x14001u : 0x14002u) | (s->sao ? 12u : 0u));
    wr(0x6c6u, 1);
    wr(WRITER_MODE, 0x380u);
    wr(0x549u, 0x4a00000u | ((s->rows - 1u) << 12) | ((s->cols - 1u) << 4));
    wr(0x550u, (e->deblock[0] ? 0x100000u : 0u) | (no_filter ? 0x40000u : 0u) | ((e->deblock[3] & 15u) << 14) |
               ((e->deblock[2] & 15u) << 10) | ((e->deblock[5] & 31u) << 5) | (e->deblock[4] & 31u));
    wr(0x54au, 0);
    wr(0x554u, (no_filter ? 0x10u : 0u) | (s->sao ? 0u : 0x20u));
    set_filter_size(s->w >> 3, s->h >> 2);
    wr(0x707u, size);
    wr(0x706u, (s->sao ? 0x1e000u : 0x12000u) | (s->ten ? 10u : 0u));
    SET(modes);
    if (s->p)
        motion_search(s);

    wr(0x33fu, s->v22 ? 0xc0100u : 0x40100u);
    buffer(0, 0x00f215c8u);             /* ? */
    buffer(1, 0x0ea30c41u);
    buffer(2, 0x13182dacu);
    wr(0x339u, s->v22 ? 0x18460u : 0x10440u);
    wr(0x2cfu, 0x600017u);
    encoder_input(e, 0x330c820u);
    if (s->ten)
        SET(credits_ten);
    else
        SET(credits_a);
    wr(0x3acu, (s->ten ? 0xd0740u : 0x10440u) + (s->v22 ? 0x8020u : 0u));
    wr(0x50eu, 0x2321u);
    if (s->p) {
        wr(0x686u, s->v22 ? 0xc341820u : 0x8341820u);
        wr(0x687u, s->v22 ? 0x3006u : 0x2006u);
        wr(0x4c7u, s->v22 ? 0x346204u : 0x344204u);
        SET(credits_p);
    }
    wr(0x489u, 0x12111000u);
    wr(0x48au, s->v22 ? 0x620004u : 0x420004u);
    SET(credits_b);
    line_buffers(e, s);
    if (s->rgb) {
        color_begin(e);
        wr(0x19du, 0x20fc4200u | (((s->h >> 4) - 1u) & 3u) << 15);
        wr(0x19eu, s->activity ? ACTIVITY_RULE(s->ten) : 0u);
        wr(0x19fu, (s->rows << 21) | (s->cols << 12) | (s->activity ? 0x111u : 0u));
    }
    SET(clear);
    encoder_timers();
}

static u32 starts_slice(const struct shape *s, u32 n) { return n % s->per_slice == 0u; }
static u32 ends_slice(const struct shape *s, u32 n) { return n + 1u == s->blocks || starts_slice(s, n + 1u); }

/* Blocks of the same slice around block n, which can be predicted from:
 * 1 above, 2 above right, 4 above left, 8 left. */
static u32 around(const struct shape *s, u32 n)
{
    u32 x = n % s->cols, before = n % s->per_slice, a = 0;     /* blocks of this slice before n */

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
static u32 above_right(const struct shape *s, u32 n) { return n < s->cols ? 0u : ring(s, n - s->cols + 1u); }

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
    wr(0x5abu, slot);
    wr(0x5c0u, from);
    wr(0x5c0u, to);
    wr(0x5c0u, how);
}

static u32 at_most(u32 n, u32 most) { return n < most ? n : most; }

/* An RGB block needs its neighbours: 2 lines above and below and 8 pixels at the
 * right.  What the block before has loaded is still there. */
static void load_colours(const struct shape *s, u32 n)
{
    u32 x = n % s->cols, y = n / s->cols, end = x + 1u == s->cols, bottom = y + 1u == s->rows, slot = (n & 1u) << 21;
    u32 wide = at_most((s->seen_w - 64u * x + 7u) & ~7u, 64u), high = at_most(s->h - 64u * y, 64u);
    u32 real = at_most(s->seen_h - 64u * y, high), missing = high - real, size;

    if (n > s->blocks)
        return;
    if (n == s->blocks) {               /* the last ones out of the unit */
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
    wr(0x5abu, slot);
    wr(0x5c0u, (s->ten ? 0x44000000u : 0x64000000u) | (y ? 64u * y - 2u : 0u) << 11 | (x ? 8u * x + 1u : 0u));
    wr(0x5c0u, 0x1000000u | (size << 8) | (real + (y ? 2u : 0u) + (bottom ? 0u : 2u)));
    wr(0x399u, (missing << 18) | ((64u - wide) >> 3 << 14) | (real << 7) | wide | ((n & 1u) << 2) | (x == 0u));
    wr(0x39au, 0);
    wr(0x5c0u, ((y ? 0u : 2u) + (bottom ? missing + 2u : 0u)) << 24 | (y ? 0u : 0xc00000u) | (bottom ? 0x400000u : 0u) | 0x8802au);
    if (n + 1u == s->blocks) {
        wr(0x399u, 0);
        wr(0x39au, 0);
    }
}

/* Load block n of the source.  At the right and at the bottom the engine
 * repeats the last pixels. */
static void load_source(const struct shape *s, u32 n)
{
    u32 x = n % s->cols, y = n / s->cols, wide, high, real, how = y ? 0x88000u : 0x888000u, slot = x ? 0u : 0x100u;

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
    copy_block(slot, (s->ten ? 0x44000000u : 0x64000000u) | (y << 17) | (x << 3), 0x1000000u | ((n % s->slots) << 28) | (((wide >> 3) - 1u) << 8) | real, how);
}

/* The older picture.  Each row of blocks sees 48 lines more above and below.
 * They are loaded in pieces 64 wide that lie 32 to the right of the blocks. */
struct window { u32 row, x, slot; };

static void load_piece(const struct shape *s, struct window *v, u32 width)
{
    u32 top = v->row ? 0u : 48u, y = v->row ? 64u * v->row - 48u : 0u, bottom = 64u * v->row + 112u;

    bottom = bottom > s->h ? bottom - s->h : 0u;
    copy_block(v->slot, 0x4c000000u | (y << 11) | (v->x >> 3),
               (v->slot << 27) | 0x1000000u | (((width >> 3) - 1u) << 8) | (160u - top - bottom),
               ((top + bottom) << 24) | (v->row ? 0u : 0xc00000u) | (bottom ? 0x400000u : 0u) | (s->v22 ? 0x293030u : 0x292030u));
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
    ok = wait_idle(R_BUSY, 0x11000u);
    (void)rd(0x197u);
    extra = (int)rd(0x198u) >> 22;
    for (i = 0x199u; i <= 0x19bu; i++)
        (void)rd(i);
    extra_qp[n & 3u] = starts_slice(s, n) ? 0 : extra;   /* the header already has the first QP */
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
static u32 slice_qp(const struct shape *s, u32 n) { return block_qp(s->qp, n - n % s->per_slice, 1); }

/* Stage 1 for P pictures: motion search. */
static void prepare_search(const struct shape *s, u32 n)
{
    u32 next = n + 1u < s->blocks ? n + 1u : 0u, qp = qp_of(s, n);

    wr(0x685u, (above(s, n) << 8) | above_right(s, n) | (s->h - 64u * (n / s->cols) < 64u ? 0x10000u : 0u));
    wr(0x683u, ((n % 6u) * 0x20800000u) | skip_limit(qp));
    wr(0x682u, ((next % s->cols) << 24) | 0x80000u | search_range(s, n) | (starts_slice(s, n) ? 0x200000u : 0u) |
               (next >= s->cols ? 0x800000u : 0u) | (ends_slice(s, n) ? 0x400000u : 0u));
    /* Half the weight: at full weight more edges go wrong. */
    wr(0x681u, (intra_bits(s, n) ? 0x40000000u : 0u) | ((n & 1u) << 25) | (qp << 18) | ((weight_of(qp, s->p) >> 1) & ~15u) | around(s, n));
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
    u32 bits = rd(0x6c5u), x = (n - 1u) % s->cols, y = (n - 1u) / s->cols;

    if (n && bits - before > DETAIL_BITS)
        e->detail[y][x >> 5] |= 1u << (x & 31u);
    before = bits;
}

static void start_search(const struct shape *s, u32 n)
{
    u32 x = n % s->cols, y = n / s->cols;

    wr(0x692u, careful[y][x >> 5] >> (x & 31u) & 1u ? NO_MERGE : MERGE);
    wr(0x680u, ((n % 3u) << 28) | ((n % s->slots) << 25) | ((n % 6u) << 18) | at(s, n));
}

/* Stage 2: choose modes, transform. */
static void prepare_modes(const struct shape *s, u32 n)
{
    u32 qp = qp_of(s, n), weight = weight_of(qp, s->p) | 1u;

    wr(0x4b8u, weight);
    wr(0x4b7u, weight);
    wr(0x49fu, (slice_qp(s, n) << 24) | (ring(s, n) << 16) | (above(s, n) << 8) | above_right(s, n));
    wr(0x49du, (weight << 12) | 1u | (16u * weights[s->p][qp]));
    wr(0x491u, (qp << 18) | intra_bits(s, n) | ((n % 3u) << 4) | around(s, n));
}

static void prepare_prediction(const struct shape *s, u32 n)
{
    static const u32 turn[6] = { 0, 3, 4, 1, 2, 5 };
    u32 a = around(s, n);

    wr(0x4fcu, ((n % 3u) << 24) | (weight_of(qp_of(s, n), s->p) << 6) | ((a & 8u) << 3) | ((a & 4u) << 3) | ((a & 2u) << 3) | ((a & 1u) << 3) | turn[n % 6u] | s->steps);
}

static void start_prediction(const struct shape *s, u32 n)
{
    wr(0x4fbu, (starts_slice(s, n) ? 0x80000000u : 0u) | ((n & 1u) << 28) | ((n % s->slots) << 25) | ((n % 6u) << 18) | at(s, n));
}

static void start_modes(const struct shape *s, u32 n)
{
    wr(0x490u, ((n % s->slots) << 27) | ((n & 1u) * 0x120000u) | (starts_slice(s, n) ? 0x10000u : 0u) |
               (ends_slice(s, n) ? 0x40000000u : 0u) | at(s, n));
}

/* Stage 3: write the bits, filter. */
static void prepare_output(const struct shape *s, u32 n)
{
    u32 qp = qp_of(s, n);

    wr(0x701u, ((s->ten ? weight_10bit(slice_qp(s, n)) : weight_of(qp, s->p)) << 11) | ((n & 1u) << 12) | (above(s, n) << 4) | around(s, n));
    wr(0x6ccu, slice_qp(s, n) << 24);
    wr(0x6ceu, ((n % 3u) << 18) | (qp << 12) | around(s, n));
}

static u32 output_word(const struct shape *s, u32 n)
{
    return ((n & 1u) << 20) | (starts_slice(s, n) ? 0x10000u : 0u) | at(s, n);
}

/* The CABAC state of the SAO flags goes from block to block. */
static void pass_sao_state(const struct shape *s, u32 n)
{
    if (s->sao)
        wr(0x709u, n ? rd(0x6d3u) : 0x8080u);
}

static void start_filter(const struct shape *s, u32 n)
{
    u32 last = ends_slice(s, n);

    wr(0x551u, output_word(s, n) | (n % s->cols ? 0u : 0x1000000u) | (n < s->cols ? 0x2000000u : 0u) | (last ? 0x4000000u : 0u));
}

static void start_output(const struct shape *s, u32 n)
{
    wr(0x700u, output_word(s, n) | ((n % s->slots) << 27) | (ends_slice(s, n) ? 0x40000u : 0u));
}

static void start_bits(const struct shape *s, u32 n)
{
    wr(0x6cdu, output_word(s, n) | (ends_slice(s, n) ? 0x40000u : 0u));
}

static void header_gap(volatile struct encoder *e, u32 what, u32 first, int qp_delta)
{
    enum { FIRST_SLICE = 0x10001, SEGMENT = 0x10002, QP_DELTA = 0x10003, SAO = 0x10004, ACROSS = 0x10005, ADDRESS = 0x10006,
           DEPENDENT = 0x10007 };
    u32 blocks = (e->init[1] >> 6) * ((e->init[2] + 63u) >> 6), bits = 0;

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
    if (what == SAO)                    /* luma, chroma */
        push(e->deblock[6] ? 0u : 3u, 2);
    if (what == ACROSS && !(e->deblock[1] && e->deblock[6]))
        push(e->deblock[0] ? 1u : 0u, 1);
}

#define BUSY_COLOURS    0x1080u
#define BUSY_SEARCH     0x1181u
#define BUSY_MODES      0x10bcu
#define BUSY_ALL        0x11bdu

static void start_slice(const struct shape *s, u32 n)
{
    wr(0x190u, (slice_qp(s, n) << 22) | 0x2d983u);
}

/* The header of the slice that begins with block n.  The slice before is complete. */
static int slice_header(volatile struct encoder *e, const struct shape *s, u32 n)
{
    if (n) {
        fill_byte();
        wr(0x6c0u, 1);
    }
    return write_header(e, header_gap, n, (int)slice_qp(s, n) - 26);
}

static int encode_blocks(volatile struct encoder *e, const struct shape *s)
{
    struct window v = { 0, 0, 0 };
    u32 n, last = s->blocks - 1u;
    int ok = 1;

    if (s->p) {
        if (s->rgb) {
            ok &= wait_idle(R_BUSY, BUSY_COLOURS);
            load_source(s, 1);
        }
        load_piece(s, &v, 160);
        wr(0x506u, 0);
    } else {
        if (s->rgb)
            ok &= wait_idle(R_BUSY, BUSY_COLOURS);
        load_source(s, 1);
        if (s->rgb) {
            ok &= wait_idle(R_BUSY, BUSY_COLOURS);
            load_source(s, 2);
        }
        wr(0x506u, 0);
    }
    start_slice(s, 0);
    if (s->p) {
        ok &= read_activity(s, 0);
        prepare_search(s, 0);
        ok &= wait_idle(R_BUSY, BUSY_SEARCH);
        start_search(s, 0);
        ok &= wait_idle(R_BUSY, BUSY_MODES);
        load_source(s, s->rgb ? 2u : 1u);
        load_reference(s, &v);
        ok &= read_activity(s, 1);
        if (starts_slice(s, 1))
            start_slice(s, 1);
        prepare_search(s, 1);
    }
    for (n = 0; ok && n <= last; n++) {
        if (s->p && n == last) {        /* nothing more to search: everything in one go */
            if (starts_slice(s, n - 1u))
                ok &= slice_header(e, s, n - 1u);
            ok &= wait_idle(R_BUSY, BUSY_ALL);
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
            break;
        }
        if (!s->p || n)
            ok &= read_activity(s, s->p ? n + 1u : n);
        if (n && (s->p ? starts_slice(s, n + 1u) : starts_slice(s, n)))
            start_slice(s, s->p ? n + 1u : n);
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
            ok &= wait_idle(R_BUSY, BUSY_SEARCH);
            start_search(s, n + 1u);
            start_prediction(s, n);
        }
        ok &= wait_idle(R_BUSY, BUSY_MODES);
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
            load_reference(s, &v);
    }
    ok &= wait_idle(R_BUSY, BUSY_ALL);
    if (!ok)
        return 0;
    if (starts_slice(s, last) && !slice_header(e, s, last))
        return 0;
    pass_sao_state(s, last);
    prepare_output(s, last);
    start_output(s, last);
    start_bits(s, last);
    start_filter(s, last);
    return wait_idle(R_BUSY, BUSY_ALL);
}

int hevc_encode(volatile struct encoder *e, u32 qp, struct encoder_result *r)
{
    struct shape s;
    u32 limit = encoder_limit(e);
    int ok;

    s.w = e->init[1];
    s.h = e->init[2];
    s.seen_w = s.w - e->init[3];
    s.seen_h = s.h - e->init[4];
    s.cols = s.w >> 6;
    s.rows = (s.h + 63u) >> 6;
    s.blocks = s.cols * s.rows;
    s.p = e->picture[0] == PICTURE_P;
    s.sao = !e->deblock[6];
    s.slots = s.sao ? 5u : 4u;
    s.qp = qp;
    s.ten = e->output[3];
    s.amp = e->misc[1] == 0u;
    /* A 4K picture takes 25 ms on the PS5 with it and 9 ms without. */
    s.thorough = e->preset >= 2u || (e->preset == 1u && s.w * s.h <= 2560u * 1472u);
    s.steps = (e->misc[5] ? 0u : 0x100u) | (e->misc[6] ? 0u : 0x200u);
    s.v22 = (u32)encoder_is_22();
    s.per_slice = e->slices[0] == 0u && e->slices[1] ? e->slices[1] : s.blocks;
    if (s.p && rd(R_VERSION) == VERSION_PS5)            /* as in the H.264 encoder */
        s.per_slice = s.blocks;
    s.rgb = (u32)input_is_rgb(e);
    s.activity = e->quality[0] && e->misc[7];           /* the stream must allow a QP for each block */
    /* The PS5 stops at pictures two blocks wide. */
    if (s.w < 192u || s.h < 128u || s.w > 4096u || s.h > 4096u || (s.w & 63u) || (s.h & 15u) || e->misc[0] || e->misc[4] ||
        e->init[3] > 62u || e->init[4] > 14u ||
        !encoder_accepts(e, limit))
        return 0;
    s.refresh = e->refresh[0] <= 2u && e->refresh[2] ? e->refresh[0] : 0u;
    s.from = e->refresh[1] & 0xffffu;
    s.to = s.from + (e->refresh[2] & 0xffffu);
    plan_merge(e, &s);
    start_qp_map(e);
    encoder_begin(0x1cu, s.p ? 0xfcf26ae1u : 0xfdf36ae5u, s.ten ? 0x50000000u : 0u);
    encoder_surfaces(e, s.p, limit);
    picture(e, &s);
    ok = wait_idle(R_BUSY, BUSY_ANY) & wait_idle(0x38cu, 2u);
    wr(0x19du, (s.rgb ? 0x201c4200u : 0x1c4200u) | (s.activity ? ACTIVITY_ON | 0x15u : 0u) | (((s.h >> 4) - 1u) & 3u) << 15);
    if (s.rgb)
        ok &= wait_idle(R_COLOUR_BUSY, ~0u);
    load_source(&s, 0);
    if (!ok || !encode_blocks(e, &s))
        return give_up();
    (void)rd(0x6cdu);
    (void)rd(0x70au);
    fill_byte();
    wr(0x6c0u, 1);
    return encoder_end(r);
}
