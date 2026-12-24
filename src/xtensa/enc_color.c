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
    wr(0x79cu, index);
    wr(0x79du, value);
}

static void load_matrix(const u32 *m, u32 first)
{
    u32 i;

    for (i = 0; i < 6u; i++)
        wr(0x7a9u + i, m[i]);
    if (first)
        indirect(0x4a76u, 0);
    indirect(0x4a77u, 1);
    for (i = 0; i < 6u; i++)
        indirect(0x4a78u + i, m[i]);
    indirect(0x4a84u, 1);
    for (i = 0; i < 6u; i++)
        indirect(0x4a85u + i, m[i]);
}

int input_is_rgb(volatile struct encoder *e)
{
    return e->input[6] >= PACKING_RGB;
}

/* Buffers that the unit shares with the encoder start at `line`. */
void color_buffers(volatile struct encoder *e, u32 line)
{
    u32 hevc = e->init[0] == STANDARD_HEVC, index = hevc ? 0x12u : 0x38u, i;
    u32 size = hevc ? 0x2a86u : 0xc86u, step = hevc ? 0x550u : 0x190u;

    wr(0x30du, hevc ? 0x810080u : 0x810000u | line);
    wr(0x319u, 0x401u);
    for (i = 0; i < 3u; i++) {
        buffer(index + i, 0x5010000u + (hevc ? line : 0x138u) + i * step);
        buffer(index + 8u + i, size);
    }
    /* The PS5 has no unit 0x42 for the third colour, see encoder_input().
     * This is behind everything that the motion search uses. */
    if (!hevc && rd(R_VERSION) == VERSION_PS5) {
        buffer(0x12u, 0x5012000u);
        buffer(0x1au, size);
    }
}

void color_begin(volatile struct encoder *e)
{
    static const struct setting curves[] = {                /* ? */
        { 0x7bc, 0x12 }, { 0x7bd, 0x1f001 }, { 0x7be, 0 }, { 0x7bf, 0x1f001 }, { 0x7c0, 0 }, { 0x7c1, 0x1f001 }, { 0x7c2, 0 },
    };
    static const struct setting filter[] = {                /* between the samples */
        { 0x78a, 0x1800080 }, { 0x78b, 0x800180 }, { 0x78c, 0x1800080 }, { 0x78d, 0x800180 }, { 0x78e, 0x1800080 },
        { 0x78f, 0x800180 }, { 0x790, 0x1800080 }, { 0x791, 0x800180 }, { 0x7a4, 0x1000040 }, { 0x7a5, 0x1000180 },
    };
    u32 hevc = e->init[0] == STANDARD_HEVC, deep = e->input[5], ten = e->output[3], round = deep && !ten;
    u32 beside = e->output[2] == 0u, i;

    wr(0x780u, (hevc ? 0x80012041u : 0xa0012040u) | (hevc && !e->deblock[6] ? 0x20000000u : 0u) | (beside ? 0x300u : 0x900u) | (deep ? 0x10u : 0u) | (ten ? 0x1000000u : 0u));
    SET(curves);
    load_matrix(identity, 1);
    load_matrix(matrices[(e->output[0] ? 2u : 0u) | (e->output[1] ? 1u : 0u)], 0);
    wr(0x7a3u, 0);
    wr(0x7a0u, 0x80000000u);
    wr(0x7a0u, round ? 0x40000412u : 0x40000400u);
    for (i = 0; i < 3u; i++)
        wr(0x7afu + i, deep ? 0xffcu : 0xff0u);
    for (i = 0; i < 3u; i++)            /* smallest and largest value */
        wr(0x7b6u + i, ten ? 0x3fb0004u : 0xfe0001u);
    wr(0x798u, round ? 0xc2u : 0xe2u);
    SET(filter);
    wr(0x7a6u, beside ? 0x40u : 0x400040u);
    wr(0x7a7u, beside ? 0x1800080u : 0x1000040u);
    wr(0x7a8u, beside ? 0x800180u : 0x1000180u);
}
