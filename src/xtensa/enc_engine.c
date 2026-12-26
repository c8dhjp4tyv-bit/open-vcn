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
    wr(VCN_BUFFER_INDEX, index);
    wr(VCN_BUFFER_DATA, value);
}

void buffers(const struct setting *s, u32 count)
{
    for (; count; count--, s++)
        buffer(s->r, s->value);
}

/* The usual weight of a bit for each QP: 2 to the power of (QP - 12) / 6, rounded. */
const u32 qp_weights[52] = {
    1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  2,  2,
    2,  2,  3,  3,  3,  4,  4,  4,  5,  6,  6,  7,  8,  9,  10, 11, 13, 14,
    16, 18, 20, 23, 25, 29, 32, 36, 40, 45, 51, 57, 64, 72, 81, 91,
};

/* VCN 2.2 keeps more of the older picture.  The PS5 has a number of its own, but
 * its encoder is of this kind: with the settings of VCN 2.0 it takes the colours
 * of the older picture from the wrong places. */
int encoder_is_22(void)
{
    u32 version = rd(UVD_VERSION);

    return version == VERSION_2_2 || version == VERSION_PS5;
}

/* The old decoder units, which the encoder does not need. */
#define UNUSED                                                                                     \
    (CGC_GATE_SYS | CGC_GATE_UDEC | CGC_GATE_MPEG2 | CGC_GATE_IDCT | CGC_GATE_MPRD |               \
     CGC_GATE_MPC | CGC_GATE_LBSI | CGC_GATE_UDEC_RE | CGC_GATE_UDEC_CM | CGC_GATE_UDEC_IT |       \
     CGC_GATE_UDEC_DB | CGC_GATE_UDEC_MP | CGC_GATE_WCB | CGC_GATE_SCPU)

static void field(u32 r, u32 mask, u32 value) { wr(r, (rd(r) & ~mask) | value); }

/* Clocks and units. */
void encoder_begin(u32 codec, u32 suvd_gate, u32 kind)
{
    static const struct setting surfaces[] = {
        { VCN_SOURCE_LUMA_OFFSET, 0 },
        { VCN_SOURCE_CHROMA_OFFSET, 0 },
        { VCN_UNKNOWN_3B0, 0 },
    };
    static const struct setting windows[] = {
        { VCN_LINE_H(0), 0 }, { VCN_LINE_H_SIZE(0), 0x5000006 },
        { VCN_LINE_H(1), 0 }, { VCN_LINE_H_SIZE(1), 0x5000006 },
        { VCN_LINE_H(2), 0 }, { VCN_LINE_H_SIZE(2), 0x5000006 },
    };

    u32 unit = codec & 15u;

    wr(UVD_LMI_CTRL, rd(UVD_LMI_CTRL) & ~LMI_DATA_COHERENCY_EN);
    ctx_wr(ixVCN_UNKNOWN(0x190), 0x37087u);
    wr(VCN_UNKNOWN_3BA, 3);
    wr(VCN_UNKNOWN_2CE, 0x5555u);
    buffer(VCN_BUFFER_CREDITS(5), 0x33cb1c13u); /* ? */
    wr(VCN_UNKNOWN_2CF, 0x12450410u);
    wr(UVD_TOP_CTRL, codec);

    wr(UVD_CGC_CTRL, 0);
    field(UVD_LCM_CGC_CNTRL, LCM_CGC_FORCE_OFF | LCM_CGC_FORCE_ON, LCM_CGC_FORCE_ON);
    (void)wait_set(UVD_CGC_STATUS, CGC_ALL_DEC_ACTIVE);
    ctx_wr(ixVCN_UNKNOWN(0xc3), 0x3feu);
    wr(UVD_CGC_CTRL, CGC_DYN_CLOCK_MODE);
    field(UVD_LCM_CGC_CNTRL, LCM_CGC_FORCE_OFF | LCM_CGC_FORCE_ON, LCM_CGC_FORCE_OFF);
    wr(UVD_CGC_GATE, 0xffe00000u | UNUSED);
    wr(UVD_SUVD_CGC_GATE, suvd_gate);
    wr(UVD_CGC_CTRL, CGC_CLK_GATE_DLY_TIMER(3u) | CGC_CLK_OFF_DELAY(6u) | CGC_DYN_CLOCK_MODE);
    wr(UVD_SUVD_CGC_CTRL, 0);
    field(UVD_LCM_CGC_CNTRL, LCM_CGC_FORCE_OFF | LCM_CGC_FORCE_ON, LCM_CGC_FORCE_ON);
    wr(VCN_UNKNOWN_350, 0xfu);
    wr(UVD_CGC_CTRL, CGC_CLK_GATE_DLY_TIMER(3u) | CGC_CLK_OFF_DELAY(6u));
    (void)memory_idle();
    reset_units();
    (void)memory_idle();
    soft_reset(SOFT_RESET_MIF);
    wr(VCN_UNKNOWN_3BA, 3);
    ctx_wr(ixVCN_UNKNOWN(0x190), 0x37087u);
    wr(VCN_SEARCH_CTRL, codec);
    wr(VCN_INTER_CTRL, 0x40400u | unit);
    wr(VCN_RESIDUAL_CTRL, 0x1e1000u | unit);
    wr(VCN_DEBLOCK_CTRL, 0x20100u | kind | unit); /* CABAC in H.264, 10 bit */
    wr(VCN_ENTROPY_CTRL, codec << 1);
    wr(VCN_UNKNOWN_6D2, 0);
    wr(VCN_MV_CTRL, 0x40100u | unit);
    wr(UVD_LCM_CGC_CNTRL, LCM_CGC_FORCE_ON);
    wr(UVD_CGC_CTRL, CGC_CLK_GATE_DLY_TIMER(3u) | CGC_CLK_OFF_DELAY(6u) | CGC_DYN_CLOCK_MODE);
    SET(surfaces);
    BUFFERS(windows);
    wr(VCN_UNKNOWN_343, 0);
    wr(MDM_DMA_CTL, MDM_ENCODE_MODE | MDM_FOUR_CMD);
}

static void finish(void)
{
    /* HEVC decoding uses the same unit.  It cannot reset the encoder's part, which has
     * no clock then, and would hang at its first block. */
    (void)memory_idle();
    soft_reset(SOFT_RESET_SUVD);
    wr(VCN_UNKNOWN_218, 0);
    wr(VCN_STREAM_LIMIT, 0);
    wr(UVD_CGC_CTRL, CGC_CLK_GATE_DLY_TIMER(3u) | CGC_CLK_OFF_DELAY(6u));
    field(UVD_LCM_CGC_CNTRL, LCM_CGC_FORCE_OFF | LCM_CGC_FORCE_ON, LCM_CGC_FORCE_ON);
    (void)wait_set(UVD_CGC_STATUS, CGC_ALL_DEC_ACTIVE);
    ctx_wr(ixVCN_UNKNOWN(0xc3), 0x33feu);
    wr(UVD_CGC_CTRL, CGC_CLK_GATE_DLY_TIMER(3u) | CGC_CLK_OFF_DELAY(6u) | CGC_DYN_CLOCK_MODE);
    field(UVD_LCM_CGC_CNTRL, LCM_CGC_FORCE_OFF | LCM_CGC_FORCE_ON, LCM_CGC_FORCE_ON);
    wr(UVD_CGC_CTRL, CGC_DYN_CLOCK_MODE);
    wr(UVD_CGC_GATE, UNUSED);
    wr(UVD_SUVD_CGC_GATE, 0xc000000u | SUVD_ALL);
    field(UVD_LCM_CGC_CNTRL, LCM_CGC_FORCE_OFF | LCM_CGC_FORCE_ON, LCM_CGC_FORCE_OFF);
    wr(VCN_UNKNOWN_350, 0x3c00u);
    ctx_wr(ixVCN_UNKNOWN(0x190), 0x37086u);
    wr(VCN_UNKNOWN_3BA, 0);
}

void encoder_surfaces(volatile struct encoder *e, u32 p_picture, u32 limit)
{
    static const u32 configs[] = {
        UVD_MIF_RECON1_ADDR_CONFIG,  UVD_MIF_RECON1_UV_ADDR_CONFIG, UVD_MIF_CURR_ADDR_CONFIG,
        UVD_MIF_CURR_UV_ADDR_CONFIG, UVD_MIF_REF_ADDR_CONFIG,       UVD_MIF_REF_UV_ADDR_CONFIG,
    };
    u32 config = rd(UVD_GFX10_ADDR_CONFIG) & 0x18703fu, tiling = e->picture[8], i;
    u32 align = tiling > 8u ? 0xffffu
                : tiling    ? 0xfffu
                            : 0u,
        luma = e->picture[3], chroma = e->picture[5];
    u32 ten = e->output[3];
    u32 input_pitches = ((e->picture[7] - 1u) << 16) | (e->picture[6] - 1u);
    u32 pitches = (((e->context[4] >> 1) - 1u) << 16) | (e->context[3] - 1u);

    wr(VCN_SOURCE_LUMA_OFFSET, luma & align);
    wr(VCN_SOURCE_CHROMA_OFFSET, chroma & align);
    wr(VCN_SOURCE_LAYOUT, 0x8400a0u | (ten ? 0x50u : 0u) | (tiling << 13) | (tiling << 8) |
                              (((0x05a0u >> ((tiling & 3u) << 2)) & 15u)));
    for (i = 0; i < 6u; i++)
        wr(configs[i], config);
    set_base(VCN_BASE_TABLES, luma & ~align, e->picture[2]);
    set_base(VCN_BASE_SOURCE_CHROMA, chroma & ~align, e->picture[4]);
    wr(VCN_SOURCE_PITCH, input_pitches);
    set_base(VCN_BASE_REF_60D, e->context[1], e->context[0]);
    wr(VCN_RECON_LAYOUT,
       0x100210au | (ten ? 5u : 0u)); /* the pictures of the encoder use 256-byte tiles */
    set_base(VCN_BASE_RECON_60B, e->context[1], e->context[0]);
    wr(VCN_RECON_LUMA_OFFSET, e->context[6u + 2u * e->picture[10]]);
    wr(VCN_RECON_CHROMA_OFFSET, e->context[7u + 2u * e->picture[10]]);
    wr(VCN_RECON_PITCH, pitches);
    if (p_picture) {
        if (e->init[0] == STANDARD_H264) {
            table(VCN_SURFACE_UNKNOWN(0x14), 1);
            wr(VCN_UNKNOWN_35C, 0);
            wr(VCN_UNKNOWN_35D, 0);
        }
        wr(VCN_REF_LUMA_OFFSET, e->context[6u + 2u * e->picture[9]]);
        wr(VCN_REF_CHROMA_OFFSET, e->context[7u + 2u * e->picture[9]]);
        wr(VCN_REF_PITCH, pitches);
    }
    wr(VCN_UNKNOWN_2E2, 0);
    set_base(VCN_BASE_STREAM, e->stream[2], e->stream[1]);
    wr(VCN_UNKNOWN_2C7, 0);
    (void)rd(VCN_UNKNOWN_2C7);
    wr(VCN_UNKNOWN_2D1, 0);
    wr(VCN_STREAM_POSITION, e->stream[4] >> 3); /* write position */
    wr(VCN_UNKNOWN_2D0, rd(VCN_UNKNOWN_2D0));
    wr(VCN_STREAM_LIMIT, 0x8000000u | limit);
    wr(VCN_ACTIVITY_CTRL, 0x4000u);
    wr(VCN_ACTIVITY_RULE, e->quality[0] ? ACTIVITY_RULE(e->output[3]) : 0u);
}

/* Order of the colours in memory. */
void input_layout(volatile struct encoder *e)
{
    table(VCN_SURFACE_INPUT_ORDER, e->input[6] >= 7u ? 0x5au : 0x52u);
}

/* Samples of 10 bit come in 16 bits, in the upper ones. */
void encoder_input(volatile struct encoder *e, u32 convert)
{
    u32 wide = e->input[6] == PACKING_P010;

    if (input_is_rgb(e)) {
        if (e->input[5])
            convert += 0x20080200u;
        wr(VCN_INPUT_FORMAT, convert);
        input_layout(e);
        table(VCN_SURFACE_UNKNOWN(0x25), 0x100u);
        if (e->init[0] == STANDARD_HEVC) {
            table(VCN_SURFACE_ENC_SIZE, 0x4000000u |
                                            ((((e->init[1] - e->init[3] + 7u) >> 3) & 7u) << 27) |
                                            (e->output[2] ? 0x1000000u : 0u));
            table(VCN_SURFACE_UNKNOWN(0x25), 0x100u);
            wr(VCN_UNKNOWN_3BC, 0x32u);
            table(VCN_SURFACE_EFC_UNITS, 0x2c2b2au);
            wr(VCN_UNKNOWN_796, 0x333220u);
            wr(VCN_EFC_UNITS, 0x2c2b2au);
        } else {
            u32 units = rd(UVD_VERSION) == VERSION_PS5 ? 0x2a4140u : 0x424140u; /* one per colour */

            wr(VCN_UNKNOWN_3BC, 0x11u);
            table(VCN_SURFACE_EFC_UNITS, units);
            wr(VCN_EFC_UNITS, units);
            wr(VCN_UNKNOWN_796, 0x232230u);
        }
        return;
    }
    if (wide)
        convert += e->output[3] ? 0x20080200u : 0xa0080200u;
    wr(VCN_INPUT_FORMAT, convert);
    table(VCN_SURFACE_INPUT_ORDER, wide ? 0x200u : 0x100u);
    table(VCN_SURFACE_UNKNOWN(0x25), 0x100u);
}

/* The application can ask for a better or worse picture in some blocks. */
#define MAP_BLOCKS 2048u /* that the memory window shows at once */
static struct {
    u32 on, lo, hi, first, window;
} map;

void start_qp_map(volatile struct encoder *e)
{
    map.on = e->qp_map[0] != 0u && (e->qp_map[1] | e->qp_map[2]) != 0u;
    map.hi = e->qp_map[1];
    map.lo = e->qp_map[2] & ~3u;
    map.first = 0x80000000u; /* nothing in the window yet */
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

void encoder_timers(void) /* ? */
{
    ctx_wr(ixVCN_UNKNOWN(0x19a), 0x3e801f4u);
    ctx_wr(ixVCN_UNKNOWN(0x19b), 0x7d005dcu);
    ctx_wr(ixVCN_UNKNOWN(0x199), 2);
    ctx_wr(ixVCN_UNKNOWN(0x199), 1);
    ctx_wr(ixVCN_UNKNOWN(0x199), 0);
    ctx_wr(ixVCN_UNKNOWN(0x182), 3);
    ctx_wr(ixVCN_UNKNOWN(0x182), 1);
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
    wr(VCN_WRITER_DATA, bits < 32u ? value & ((1u << bits) - 1u) : value);
    wr(VCN_WRITER_BITS, bits);
    wr(VCN_WRITER_CMD, WRITER_PUSH);
    (void)rd(VCN_WRITER_CMD);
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
    wr(VCN_WRITER_DATA, 0);
    wr(VCN_WRITER_BITS, 0);
    wr(VCN_WRITER_CMD, WRITER_FILL);
    (void)rd(VCN_WRITER_CMD);
}

/* The driver sends the slice header as pieces of bits to copy, with gaps for
 * what only the firmware knows; `gap` writes those. */
int write_header(volatile struct encoder *e, void (*gap)(volatile struct encoder *, u32, u32, int),
                 u32 first, int qp_delta)
{
    enum { STEP_END = 0, STEP_COPY = 1 };
    u32 step, at = 0;

    wr(VCN_WRITER_MODE, 0x180u);
    push(1, 32);
    wr(VCN_WRITER_MODE, 0x380u);
    for (step = 0; step < HEADER_STEPS; step++) {
        u32 what = e->header[HEADER_DWORDS + 2u * step],
            bits = e->header[HEADER_DWORDS + 2u * step + 1u];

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
        wr(VCN_WRITER_MODE, 0xffu); /* H.264 with CABAC fills the last byte with ones */
    if (e->init[0] != STANDARD_H264 || e->misc[1]) {
        fill_byte();
    }
    if (e->init[0] == STANDARD_H264 && e->misc[1])
        wr(VCN_WRITER_MODE, 0x380u);
    return e->init[0] != STANDARD_H264 ||
           wait_set(VCN_WRITER_STATUS, 2u); /* the blocks may only follow when this is written */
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

    ok = wait_idle(MDM_ENC_PIPE_BUSY, BUSY_WRITER);
    bits = rd(VCN_WRITER_TOTAL);
    wr(VCN_WRITER_MODE, 0);
    wr(VCN_WRITER_CMD, WRITER_CLOSE);
    ok &= wait_idle(MDM_ENC_PIPE_BUSY, BUSY_WRITER);
    total = rd(VCN_WRITER_TOTAL);
    wr(VCN_UNKNOWN_2DF, 1);
    ok &= memory_idle();
    if (!ok)
        return give_up();
    wr(VCN_ACTIVITY_CTRL, rd(VCN_ACTIVITY_CTRL) & ~1u);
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

    return (e->picture[0] == PICTURE_P || e->picture[0] == PICTURE_I) && e->picture[10] < 34u &&
           (e->picture[0] == PICTURE_I || e->picture[9] < 34u) &&
           e->context[2] == (e->output[3] ? 0x10000001u : 1u) && tiling < 28u &&
           ((0x0f200e23u >> tiling) & 1u) && !(e->stream[4] & 7u) && e->stream[4] < limit;
}
