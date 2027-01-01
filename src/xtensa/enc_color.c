// SPDX-License-Identifier: GPL-2.0-only
/* RGB pictures as input of the encoder.  A unit in front of it turns them into
 * 4:2:0.  "?" as in engine.c. */
#include "enc_engine.h"

/* Rows of the matrix from RGB to YUV, 1.0 is 0x2000, two values in a word:
 * BT.709 and BT.2020, full and limited range. */
static const u32 matrices[4][6] = {
    { 0xf1781000, 0x1000fe89, 0x16e206cd, 0x0000024f, 0xf3abfc56, 0x10001000 },
    { 0xf3490e00, 0x1000feb7, 0x139405d2, 0x020001fa, 0xf535fccb, 0x10000e00 },
    { 0xf14a1000, 0x1000feb7, 0x15b20868, 0x000001e5, 0xf478fb89, 0x10001000 },
    { 0xf31e0e03, 0x1000fee0, 0x12940732, 0x0200019f, 0xf5e7fc17, 0x10000e03 },
};
static const u32 identity[6] = { 0x2000, 0, 0x20000000, 0, 0, 0x2000 };

static void indirect(u32 index, u32 value)
{
    wr(VCN_EFC_INDEX, index);
    wr(VCN_EFC_DATA, value);
}

static void load_matrix(const u32 *m, u32 first)
{
    u32 i;

    for (i = 0; i < 6; i++)
        wr(VCN_EFC_MATRIX(i), m[i]);
    if (first)
        indirect(0x4a76, 0);
    indirect(0x4a77, 1);
    for (i = 0; i < 6; i++)
        indirect(0x4a78 + i, m[i]);
    indirect(0x4a84, 1);
    for (i = 0; i < 6; i++)
        indirect(0x4a85 + i, m[i]);
}

int input_is_rgb(struct encoder *e) { return e->input.packing >= PACKING_RGB; }

/* Buffers that the unit shares with the encoder start at `line`. */
void color_buffers(struct encoder *e, u32 line)
{
    u32 hevc = e->init.standard == STANDARD_HEVC, index = hevc ? VCN_LINE_E(2) : VCN_LINE_G(0), i;
    u32 size = hevc ? 0x2a86 : 0xc86, step = hevc ? 0x550 : 0x190;

    wr(VCN_LINE_B(9), hevc ? 0x810080 : 0x810000 | line);
    wr(VCN_LINE_B_SIZE(9), 0x401);
    for (i = 0; i < 3; i++) {
        buffer(index + i, 0x5010000 + (hevc ? line : 0x138) + i * step);
        buffer(index + 8 + i, size);
    }
    /* The PS5 has no unit 0x42 for the third colour, see encoder_input().
     * This is behind everything that the motion search uses. */
    if (!hevc && rd(UVD_VERSION) == VERSION_PS5) {
        buffer(VCN_LINE_E(2), 0x5012000);
        buffer(VCN_LINE_E_SIZE(2), size);
    }
}

void color_begin(struct encoder *e)
{
    static const struct setting curves[] = {
        /* ? */
        { 0x7bc, 0x12 }, { 0x7bd, 0x1f001 }, { 0x7be, 0 }, { 0x7bf, 0x1f001 },
        { 0x7c0, 0 },    { 0x7c1, 0x1f001 }, { 0x7c2, 0 },
    };
    static const struct setting filter[] = {
        /* between the samples */
        { 0x78a, 0x1800080 }, { 0x78b, 0x800180 },  { 0x78c, 0x1800080 }, { 0x78d, 0x800180 },
        { 0x78e, 0x1800080 }, { 0x78f, 0x800180 },  { 0x790, 0x1800080 }, { 0x791, 0x800180 },
        { 0x7a4, 0x1000040 }, { 0x7a5, 0x1000180 },
    };
    u32 hevc = e->init.standard == STANDARD_HEVC, deep = e->input.depth, ten = e->output.depth,
        round = deep && !ten;
    u32 beside = e->output.location == 0, i;

    wr(VCN_EFC_CTRL, (hevc ? 0x80012041u : 0xa0012040u) |
                         (hevc && !e->hevc.deblock.no_sao ? 0x20000000 : 0) |
                         (beside ? 0x300 : 0x900) | (deep ? 0x10 : 0) | (ten ? 0x1000000 : 0));
    SET(curves);
    load_matrix(identity, 1);
    load_matrix(matrices[(e->output.volume ? 2 : 0) | (e->output.range ? 1 : 0)], 0);
    wr(VCN_UNKNOWN_7A3, 0);
    wr(VCN_EFC_ROUND_7A0, 0x80000000u);
    wr(VCN_EFC_ROUND_7A0, round ? 0x40000412 : 0x40000400);
    for (i = 0; i < 3; i++)
        wr(VCN_EFC_INPUT_MASK(i), deep ? 0xffc : 0xff0);
    for (i = 0; i < 3; i++) /* smallest and largest value */
        wr(VCN_EFC_RANGE(i), ten ? 0x3fb0004 : 0xfe0001);
    wr(VCN_EFC_ROUND_798, round ? 0xc2 : 0xe2);
    SET(filter);
    wr(VCN_EFC_POSITION(2), beside ? 0x40 : 0x400040);
    wr(VCN_EFC_POSITION(3), beside ? 0x1800080 : 0x1000040);
    wr(VCN_EFC_POSITION(4), beside ? 0x800180 : 0x1000180);
}
