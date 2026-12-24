// SPDX-License-Identifier: GPL-2.0-only
/* What the H.264 and the HEVC encoder share: clocks, surfaces and the bit
 * writer.  "?" as in engine.c. */
#include "enc_engine.h"

void set_all(const struct setting *s, u32 count)
{
    for (; count; count--, s++)
        wr(s->r, s->value);
}

/* Line buffers and their limits, behind an index and a data register. */
void buffer(u32 index, u32 value)
{
    wr(0x33cu, index);
    wr(0x33du, value);
}

void buffers(const struct setting *s, u32 count)
{
    for (; count; count--, s++)
        buffer(s->r, s->value);
}

/* The usual weight of a bit for each QP: 2 to the power of (QP - 12) / 6, rounded. */
const u32 qp_weights[52] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4,
    5, 6, 6, 7, 8, 9, 10, 11, 13, 14, 16, 18, 20, 23, 25, 29, 32, 36, 40, 45, 51, 57, 64, 72, 81, 91,
};

/* VCN 2.2 keeps more of the older picture.  The PS5 has a number of its own, but
 * its encoder is of this kind: with the settings of VCN 2.0 it takes the colours
 * of the older picture from the wrong places. */
int encoder_is_22(void)
{
    u32 version = rd(R_VERSION);

    return version == VERSION_2_2 || version == VERSION_PS5;
}

static void field(u32 r, u32 mask, u32 value)
{
    wr(r, (rd(r) & ~mask) | value);
}

/* Clocks and units.  R=0x2e3 bits 18 and 19 pick the slow or the fast clock (?). */
void encoder_begin(u32 codec, u32 clocks, u32 kind)
{
    static const struct setting surfaces[] = {
        { 0x358, 0 }, { 0x359, 0 }, { 0x3b0, 0 },
    };
    static const struct setting windows[] = {
        { 0x48, 0 }, { 0x4c, 0x5000006 }, { 0x49, 0 }, { 0x4d, 0x5000006 }, { 0x4a, 0 }, { 0x4e, 0x5000006 },
    };

    u32 unit = codec & 15u;

    wr(R_LMI_CTRL, rd(R_LMI_CTRL) & ~0x2000u);
    ctx_wr(0x190u, 0x37087u);
    wr(0x3bau, 3);
    wr(0x2ceu, 0x5555u);
    buffer(5, 0x33cb1c13u);             /* ? */
    wr(0x2cfu, 0x12450410u);
    wr(0x207u, codec);

    wr(R_CGC_CTRL, 0);
    field(0x2e3u, 0xc0000u, 0x80000u);
    (void)wait_set(R_CGC_STATUS, 0x80000000u);
    ctx_wr(0xc3u, 0x3feu);
    wr(R_CGC_CTRL, 1);
    field(0x2e3u, 0xc0000u, 0x40000u);
    wr(R_CGC_GATE, 0xffebf787u);
    wr(R_SUVD_CGC_GATE, clocks);
    wr(R_CGC_CTRL, 0x18du);
    wr(0x5a6u, 0);
    field(0x2e3u, 0xc0000u, 0x80000u);
    wr(0x350u, 0xfu);
    wr(R_CGC_CTRL, 0x18cu);
    (void)memory_idle();
    reset_units();
    (void)memory_idle();
    soft_reset(0x8000u);
    wr(0x3bau, 3);
    ctx_wr(0x190u, 0x37087u);
    wr(0x696u, codec);
    wr(0x4c2u, 0x40400u | unit);
    wr(0x482u, 0x1e1000u | unit);
    wr(0x542u, 0x20100u | kind | unit);   /* CABAC in H.264, 10 bit */
    wr(0x6d1u, codec << 1);
    wr(0x6d2u, 0);
    wr(0x502u, 0x40100u | unit);
    wr(0x2e3u, 0x80000u);
    wr(R_CGC_CTRL, 0x18du);
    SET(surfaces);
    BUFFERS(windows);
    wr(0x343u, 0);
    wr(0x5c2u, 6);
}

static void finish(void)
{
    /* HEVC decoding uses the same unit.  It cannot reset the encoder's part, which has
     * no clock then, and would hang at its first block. */
    (void)memory_idle();
    soft_reset(0x20000u);
    wr(0x218u, 0);
    wr(0x2c0u, 0);
    wr(R_CGC_CTRL, 0x18cu);
    field(0x2e3u, 0xc0000u, 0x80000u);
    (void)wait_set(R_CGC_STATUS, 0x80000000u);
    ctx_wr(0xc3u, 0x33feu);
    wr(R_CGC_CTRL, 0x18du);
    field(0x2e3u, 0xc0000u, 0x80000u);
    wr(R_CGC_CTRL, 1);
    wr(R_CGC_GATE, 0xbf787u);
    wr(R_SUVD_CGC_GATE, 0xdffffffu);
    field(0x2e3u, 0xc0000u, 0x40000u);
    wr(0x350u, 0x3c00u);
    ctx_wr(0x190u, 0x37086u);
    wr(0x3bau, 0);
}

void encoder_surfaces(volatile struct encoder *e, u32 p_picture, u32 limit)
{
    static const u32 configs[] = { 0x385, 0x346, 0x352, 0x344, 0x353, 0x345 };
    u32 config = rd(R_ADDR_CONFIG) & 0x18703fu, tiling = e->picture[8], i;
    u32 align = tiling > 8u ? 0xffffu : tiling ? 0xfffu : 0u, luma = e->picture[3], chroma = e->picture[5];
    u32 ten = e->output[3];
    u32 input_pitches = ((e->picture[7] - 1u) << 16) | (e->picture[6] - 1u);
    u32 pitches = (((e->context[4] >> 1) - 1u) << 16) | (e->context[3] - 1u);

    wr(0x358u, luma & align);
    wr(0x359u, chroma & align);
    wr(0x351u, 0x8400a0u | (ten ? 0x50u : 0u) | (tiling << 13) | (tiling << 8) | (((0x05a0u >> ((tiling & 3u) << 2)) & 15u)));
    for (i = 0; i < 6u; i++)
        wr(configs[i], config);
    set_base(0x611u, luma & ~align, e->picture[2]);
    set_base(0x60fu, chroma & ~align, e->picture[4]);
    wr(0x360u, input_pitches);
    set_base(0x60du, e->context[1], e->context[0]);
    wr(R_LAYOUT, 0x100210au | (ten ? 5u : 0u));           /* the pictures of the encoder use 256-byte tiles */
    set_base(0x60bu, e->context[1], e->context[0]);
    wr(0x388u, e->context[6u + 2u * e->picture[10]]);
    wr(0x389u, e->context[7u + 2u * e->picture[10]]);
    wr(0x38au, pitches);
    if (p_picture) {
        if (e->init[0] == STANDARD_H264) {
            table(0x14, 1);
            wr(0x35cu, 0);
            wr(0x35du, 0);
        }
        wr(0x35au, e->context[6u + 2u * e->picture[9]]);
        wr(0x35bu, e->context[7u + 2u * e->picture[9]]);
        wr(0x361u, pitches);
    }
    wr(0x2e2u, 0);
    set_base(0x607u, e->stream[2], e->stream[1]);
    wr(0x2c7u, 0);
    (void)rd(0x2c7u);
    wr(0x2d1u, 0);
    wr(0x2d2u, e->stream[4] >> 3);      /* write position */
    wr(0x2d0u, rd(0x2d0u));
    wr(0x2c0u, 0x8000000u | limit);
    wr(0x19du, 0x4000u);
    wr(0x19eu, e->quality[0] ? ACTIVITY_RULE(e->output[3]) : 0u);
}

/* Order of the colours in memory. */
void input_layout(volatile struct encoder *e)
{
    table(0x18, e->input[6] >= 7u ? 0x5au : 0x52u);
}

/* Samples of 10 bit come in 16 bits, in the upper ones. */
void encoder_input(volatile struct encoder *e, u32 convert)
{
    u32 wide = e->input[6] == PACKING_P010;

    if (input_is_rgb(e)) {
        if (e->input[5])
            convert += 0x20080200u;
        wr(0x3a6u, convert);
        input_layout(e);
        table(0x25, 0x100u);
        if (e->init[0] == STANDARD_HEVC) {
            table(0x16, 0x4000000u | ((((e->init[1] - e->init[3] + 7u) >> 3) & 7u) << 27) | (e->output[2] ? 0x1000000u : 0u));
            table(0x25, 0x100u);
            wr(0x3bcu, 0x32u);
            table(0x22, 0x2c2b2au);
            wr(0x796u, 0x333220u);
            wr(0x794u, 0x2c2b2au);
        } else {
            u32 units = rd(R_VERSION) == VERSION_PS5 ? 0x2a4140u : 0x424140u;       /* one per colour */

            wr(0x3bcu, 0x11u);
            table(0x22, units);
            wr(0x794u, units);
            wr(0x796u, 0x232230u);
        }
        return;
    }
    if (wide)
        convert += e->output[3] ? 0x20080200u : 0xa0080200u;
    wr(0x3a6u, convert);
    table(0x18, wide ? 0x200u : 0x100u);
    table(0x25, 0x100u);
}

/* The application can ask for a better or worse picture in some blocks. */
#define MAP_BLOCKS 2048u                /* that the memory window shows at once */
static struct { u32 on, lo, hi, first, window; } map;

void start_qp_map(volatile struct encoder *e)
{
    map.on = e->qp_map[0] != 0u && (e->qp_map[1] | e->qp_map[2]) != 0u;
    map.hi = e->qp_map[1];
    map.lo = e->qp_map[2] & ~3u;
    map.first = 0x80000000u;            /* nothing in the window yet */
}

u32 block_qp(u32 qp, u32 n, int least)
{
    int v = (int)qp;

    if (!map.on)
        return qp;
    if (n - map.first >= MAP_BLOCKS) {
        u32 at;

        map.first = n & ~(MAP_BLOCKS / 2u - 1u);
        at = map.lo + (map.first << 2);
        map.window = map_data(at, map.hi + (at < map.lo));
    }
    v += (int)MEM32(map.window + ((n - map.first) << 2));
    return v < least ? (u32)least : v > 51 ? 51u : (u32)v;
}

void encoder_timers(void)              /* ? */
{
    ctx_wr(0x19au, 0x3e801f4u);
    ctx_wr(0x19bu, 0x7d005dcu);
    ctx_wr(0x199u, 2);
    ctx_wr(0x199u, 1);
    ctx_wr(0x199u, 0);
    ctx_wr(0x182u, 3);
    ctx_wr(0x182u, 1);
}

int wait_idle(u32 r, u32 mask)
{
    u32 n;

    for (n = 0; n < 200000u; n++) {
        if ((rd(r) & mask) == 0u)
            return 1;
    }
    return 0;
}

/* The bit writer: up to 32 bits at a time, right-aligned. */

void push(u32 value, u32 bits)
{
    wr(0x6c3u, bits < 32u ? value & ((1u << bits) - 1u) : value);
    wr(0x6c2u, bits);
    wr(0x6c0u, 1);
    (void)rd(0x6c0u);
}

void push_ue(u32 value)
{
    u32 n = 0;

    value++;
    while (value >> n)
        n++;
    push(value, 2u * n - 1u);
}

/* Finish the last byte, with the fill pattern of the mode. */
void fill_byte(void)
{
    wr(0x6c3u, 0);
    wr(0x6c2u, 0);
    wr(0x6c0u, 5);
    (void)rd(0x6c0u);
}

/* The driver sends the slice header as pieces of bits to copy, with gaps for
 * what only the firmware knows; `gap` writes those. */
int write_header(volatile struct encoder *e, void (*gap)(volatile struct encoder *, u32, u32, int), u32 first, int qp_delta)
{
    enum { STEP_END = 0, STEP_COPY = 1 };
    u32 step, at = 0;

    wr(WRITER_MODE, 0x180u);
    push(1, 32);
    wr(WRITER_MODE, 0x380u);
    for (step = 0; step < HEADER_STEPS; step++) {
        u32 what = e->header[HEADER_DWORDS + 2u * step], bits = e->header[HEADER_DWORDS + 2u * step + 1u];

        if (what == STEP_END)
            break;
        if (what != STEP_COPY) {
            gap(e, what, first, qp_delta);
            continue;
        }
        while (bits && at < HEADER_DWORDS) {
            u32 n = bits > 32u ? 32u : bits;

            push(e->header[at++] >> (32u - n), n);
            bits -= n;
        }
    }
    if (e->init[0] == STANDARD_H264 && e->misc[1])
        wr(WRITER_MODE, 0xffu);         /* H.264 with CABAC fills the last byte with ones */
    if (e->init[0] != STANDARD_H264 || e->misc[1]) {
        fill_byte();
    }
    if (e->init[0] == STANDARD_H264 && e->misc[1])
        wr(WRITER_MODE, 0x380u);
    return e->init[0] != STANDARD_H264 || wait_set(0x6d7u, 2u);    /* the blocks may only follow when this is written */
}

/* Only for an engine that stopped, never for what an application did wrong. */
int give_up(void)
{
    engine_stuck();
    return 0;
}

/* Close the stream.  The engine writes nothing past the limit but still counts,
 * so the driver sees how large the buffer should have been. */
int encoder_end(struct encoder_result *r)
{
    u32 bits, total;
    int ok;

    ok = wait_idle(R_BUSY, BUSY_WRITER);
    bits = rd(0x6c5u);
    wr(WRITER_MODE, 0);
    wr(0x6c0u, 2);                      /* fill up the last memory word */
    ok &= wait_idle(R_BUSY, BUSY_WRITER);
    total = rd(0x6c5u);
    wr(0x2dfu, 1);
    ok &= memory_idle();
    if (!ok)
        return give_up();
    wr(0x19du, rd(0x19du) & ~1u);
    finish();
    r->bytes = total >> 3;
    r->padding = (total - bits) >> 3;
    return total != 0u;
}

/* How much of the buffer the picture may fill, counted from its start. */
u32 encoder_limit(volatile struct encoder *e)
{
    u32 limit = e->stream[3];

    if (e->picture[1] && e->stream[4] < limit && e->picture[1] < limit - e->stream[4])
        limit = e->stream[4] + e->picture[1];
    return limit > 0x7ffff00u ? 0x7ffff00u : limit;
}

/* What both codecs ask of the job. */
int encoder_accepts(volatile struct encoder *e, u32 limit)
{
    u32 tiling = e->picture[8];

    return (e->picture[0] == PICTURE_P || e->picture[0] == PICTURE_I) &&
           e->picture[10] < 34u && (e->picture[0] == PICTURE_I || e->picture[9] < 34u) &&
           e->context[2] == (e->output[3] ? 0x10000001u : 1u) && tiling < 28u && ((0x0f200e23u >> tiling) & 1u) &&
           !(e->stream[4] & 7u) && e->stream[4] < limit;
}
