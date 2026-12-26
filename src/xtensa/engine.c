// SPDX-License-Identifier: GPL-2.0-only
/* Engine setup shared by the codecs.  "?" marks values seen on the hardware
 * whose meaning is unknown. */
#include "engine.h"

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

/* A line buffer: tag and start in one register, its size in another. */
void line_buffer(u32 r, u32 size_r, u32 tag, u32 start, u32 count)
{
    wr(r, (tag << 24) | start);
    wr(size_r, lines(count));
}

void indexed_line_buffer(u32 index, u32 size_index, u32 tag, u32 start, u32 count)
{
    buffer(index, (tag << 24) | start);
    buffer(size_index, lines(count));
}

void clocks_ready(void)
{
    wr(UVD_CGC_CTRL, 0);
    (void)wait_set(UVD_CGC_STATUS, CGC_ALL_DEC_ACTIVE);
    wr(UVD_CGC_CTRL, CGC_DYN_CLOCK_MODE);
}

/* Each request bit is answered by one or more status bits further up. */
void soft_reset(u32 units)
{
    static const u32 answers[][2] = {
        { SOFT_RESET_LBSI, SOFT_RESET_LBSI_DONE }, { SOFT_RESET_MPC, SOFT_RESET_MPC_DONE },
        { SOFT_RESET_MPRD, SOFT_RESET_MPRD_DONE }, { SOFT_RESET_IDCT, SOFT_RESET_IDCT_DONE },
        { SOFT_RESET_MIF, SOFT_RESET_MIF_DONE },   { SOFT_RESET_SUVD, SOFT_RESET_SUVD_DONE },
    };
    u32 n, done = 0;

    for (n = 0; n < sizeof(answers) / sizeof(answers[0]); n++)
        done |= units & answers[n][0] ? answers[n][1] : 0u;
    wr(UVD_SOFT_RESET, units);
    for (n = 0; n < 1000u && (rd(UVD_SOFT_RESET) & done) != done; n++)
        ;
    if (units & (SOFT_RESET_MIF | SOFT_RESET_MPC | SOFT_RESET_LBSI)) /* these use memory */
        (void)memory_idle();
    wr(UVD_SOFT_RESET, rd(UVD_SOFT_RESET) & ~(units | 0xffffu));
    for (n = 0; n < 64u; n++)
        (void)rd(UVD_SOFT_RESET);
}

void reset_units(void)
{
    wr(VCN_UNKNOWN_33A, 0x000fff3fu);
    soft_reset(SOFT_RESET_MPC | SOFT_RESET_SUVD);
    wr(VCN_UNKNOWN_2CE, 0x1515u);
    wr(VCN_UNKNOWN_33A, 0);
    /* parser, prediction, transform and deblocking units */
    wr(VCN_PARSER_RESET, 0x21u);
    wr(VCN_RESIDUAL_CTRL, 0x100000u);
    wr(VCN_INTER_CTRL, 0x40000u);
    wr(VCN_DEBLOCK_CTRL, 0x20000u);
    wr(VCN_MV_CTRL, 0x8040000u);
}

/* The memory clients check addresses against the range of their surface. */
struct client {
    u32 range, high;
};

static void allow_range(const struct client *c, u32 count, u32 lo, u32 hi, u32 size)
{
    u32 first = (lo >> 8) | (hi << 24), last = first + (size >> 8) - 1u, high = (hi >> 8) & 0xffffu;

    high |= (high + (last < first)) << 16;
    for (; count; count--, c++) {
        ctx_wr(c->range, first);
        ctx_wr(c->range + 1u, last);
        ctx_wr(c->high, high);
    }
}

void setup_ranges(void)
{
    static const struct client target[] = { { ixVCN_RANGE(6), ixVCN_RANGE_HIGH(12) },
                                            { ixVCN_RANGE(13), ixVCN_RANGE_HIGH(1) } };
    static const struct client dpb[] = {
        { ixVCN_RANGE(5), ixVCN_RANGE_HIGH(10) },  { ixVCN_RANGE(22), ixVCN_RANGE_HIGH(18) },
        { ixVCN_RANGE(9), ixVCN_RANGE_HIGH(11) },  { ixVCN_RANGE(20), ixVCN_RANGE_HIGH(16) },
        { ixVCN_RANGE(25), ixVCN_RANGE_HIGH(21) }, { ixVCN_RANGE(1), ixVCN_RANGE_HIGH(6) },
        { ixVCN_RANGE(21), ixVCN_RANGE_HIGH(17) }, { ixVCN_RANGE(7), ixVCN_RANGE_HIGH(0) }
    };
    static const struct client motion[] = { { ixVCN_RANGE(14), ixVCN_RANGE_HIGH(2) } };

    ctx_wr(ixVCN_UNKNOWN(0x11f), 0x100378u); /* ? */
    allow_range(target, 2, job.target.lo, job.target.hi, job.target_size);
    allow_range(dpb, 8, job.dpb.lo, job.dpb.hi, job.dpb_size);
    /* Which clients are checked.  Vulkan gives no buffer for motion data when
     * the session has only key pictures; a buffer that is too small ends here. */
    if (job.ctx_size >> 8)
        allow_range(motion, 1, job.ctx.lo, job.ctx.hi, job.ctx_size);
    ctx_wr(ixVCN_RANGE_ENABLE, job.ctx_size >> 8 ? 0x11837au : 0x11817au);
    /* One VMID per client.  The two low digits of 0x99 are the VCPU's own
     * uncached windows, which stay on VMID 0. */
    ctx_wr(ixUVD_LMI_VMID_INTERNAL, job.vmid * 0x111100u);
    ctx_wr(ixUVD_LMI_VMID_INTERNAL2, job.vmid * 0x1111111u);
    ctx_wr(ixUVD_LMI_VMID_INTERNAL3, job.vmid * 0x111111u);
}

void setup_memory(u32 codec)
{
    u32 i;
    static const u32 arbiter[] = { 0x020425eeu, 0x062291acu, 0x2303996au };
    const u32 lmi = LMI_WRITE_CLEAN_TIMER(0x40u) | LMI_WRITE_CLEAN_TIMER_EN | LMI_REQ_MODE |
                    LMI_MASK_MC_URGENT | LMI_DATA_COHERENCY_EN | LMI_VCPU_DATA_COHERENCY_EN |
                    0x1d0000u;

    wr(VCN_UNKNOWN_21E, 0x1000000u);  /* ? */
    wr(VCN_UNKNOWN_2B4, 0xf0000000u); /* ? */
    for (i = 0; i < 3u; i++) {
        buffer(VCN_BUFFER_CREDITS(i), arbiter[i]);
    }
    wr(UVD_LMI_CTRL, lmi);
    wr(VCN_UNKNOWN_589, 0);
    wr(UVD_VCPU_CNTL,
       VCPU_PRB_TIMEOUT_VAL(255u) | VCPU_SUVD_EN | VCPU_CLK_EN); /* as the driver left it */
    wr(UVD_MPC_SET_MUXA0, 0x1c6144u);
    wr(UVD_MPC_SET_ALU, 1);
    ctx_wr(ixVCN_UNKNOWN(0x70), 8u);
    ctx_wr(ixVCN_UNKNOWN(0x79), 0x1000000u); /* ? */
    ctx_wr(ixVCN_UNKNOWN(0x70), 0);
    wr(VCN_UNKNOWN_21D, 0x20009u);
    wr(UVD_TOP_CTRL, codec);
    ctx_wr(ixVCN_UNKNOWN(0x98), 0x800u);
    wr(VCN_UNKNOWN_587, 0);
    wr(UVD_LMI_CTRL, lmi | LMI_CRC_RESET);
    wr(UVD_LMI_CTRL, lmi);
    wr(UVD_LMI_PERFMON_CTRL, 1);
}

/* Base addresses: the high half is in the register before the low half. */
void set_base(u32 r, u32 lo, u32 hi)
{
    wr(r, lo);
    wr(r - 1u, hi);
}

void setup_bitstream(void)
{
    set_base(VCN_BASE_BITSTREAM, job.bs.lo, job.bs.hi);
    wr(VCN_UNKNOWN_21A, 0x8000000u);
    wr(VCN_READER_POSITION, 0); /* read position */
    wr(VCN_READER_SIZE, job.bs_size);
    wr(VCN_READER_START_CODE, 0x400000ddu); /* start codes */
}

/* Tiling of the target. */
u32 layout(void)
{
    return (job.swizzle << 13) | (job.swizzle << 8) |
           ((0x05a0u >> ((job.swizzle & 3u) << 2)) & 15u);
}

/* A table behind an index and a data register. */
void table(u32 index, u32 value)
{
    wr(VCN_SURFACE_INDEX, index);
    wr(VCN_SURFACE_DATA, value);
}

void start_reader(void)
{
    wr(VCN_READER_RESET, 0xdfffffffu);
    wr(VCN_READER_RESET, 0x9fffffffu);
    wr(VCN_READER_RESET, 0x1fffffffu);
    wr(VCN_READER_CTRL, 0x8000016u);
    wr(VCN_READER_CTRL, 0x8000017u);
}

void clear_events(void)
{
    static const u32 units[] = {
        VCN_PARSER_EVENT, VCN_RESIDUAL_EVENT, VCN_INTER_EVENT, VCN_DEBLOCK_EVENT, VCN_MV_EVENT,
    };
    u32 i;

    for (i = 0; i < 5u; i++)
        wr(units[i], 0xffffffffu);
}

void end_picture(void)
{
    clocks_ready();
    (void)memory_idle(); /* a reset would drop pending writes */
    soft_reset(SOFT_RESET_LBSI);
    clear_events();
    /* Stop the reader too.  It would go on with an old address when VCN is
     * powered up the next time, and that memory may be gone by then. */
    reset_units();
    soft_reset(SOFT_RESET_MPRD | SOFT_RESET_IDCT | SOFT_RESET_MIF);
    ctx_wr(ixVCN_RANGE_ENABLE, 0); /* range checks off */
    wr(UVD_JOB_DONE, 1);
}

int wait_clear(u32 r)
{
    u32 n;

    for (n = 0; n < 200000u; n++) {
        if (rd(r) == 0u)
            return 1;
    }
    return 0;
}

/* All picture data has reached memory. */
int memory_idle(void)
{
    u32 n;

    wr(UVD_CTX_INDEX, ixVCN_LMI_IDLE);
    for (n = 0; n < 200000u; n++) {
        if ((rd(UVD_LMI_STATUS) & LMI_READ_CLEAN) &&
            (rd(UVD_CTX_DATA) & LMI_ALL_IDLE) == LMI_ALL_IDLE)
            return 1;
    }
    return 0;
}

/* The units still work on the previous slice after its bits are parsed.
 * Their registers must not change before they are idle. */
int units_idle(void)
{
    u32 n;

    for (n = 0; n < 200000u; n++) {
        if (((rd(VCN_PARSER_STATUS) & 0x13ffu) | (rd(VCN_RESIDUAL_STATUS) & 0x8001u) |
             (rd(VCN_MV_STATUS) & 2u) | rd(VCN_DEBLOCK_STATUS) | (rd(VCN_INTER_STATUS) & 0xfu)) ==
            0u)
            return 1;
    }
    return 0;
}

void begin_common(u32 codec, u32 suvd_gate)
{
    wr(UVD_CGC_GATE, CGC_GATE_UDEC | CGC_GATE_MPEG2 | CGC_GATE_IDCT | CGC_GATE_MPRD |
                         CGC_GATE_UDEC_RE | CGC_GATE_UDEC_CM | CGC_GATE_UDEC_IT | CGC_GATE_UDEC_DB |
                         CGC_GATE_UDEC_MP | CGC_GATE_WCB | CGC_GATE_MMSCH);
    wr(UVD_SUVD_CGC_GATE, suvd_gate);
    wr(UVD_LCM_CGC_CNTRL, LCM_CGC_ON_DELAY(10u) | LCM_CGC_OFF_DELAY(15u) | LCM_CGC_FORCE_ON);
    wr(VCN_UNKNOWN_350, 0xfu);
    reset_units();
    soft_reset(SOFT_RESET_MIF);
    soft_reset(SOFT_RESET_MPRD | SOFT_RESET_IDCT);
    soft_reset(SOFT_RESET_MPC);
    ctx_wr(ixVCN_UNKNOWN(0x80), 0);
    soft_reset(SOFT_RESET_LBSI);
    wr(UVD_CGC_CTRL, CGC_DYN_CLOCK_MODE);
    wr(VCN_EVENT_ACK, EVENT_SLICE_DONE); /* a damaged picture can leave its end event behind */
    setup_ranges();
    setup_memory(codec);
    setup_bitstream();
}

void setup_surfaces(void)
{
    static const u32 dpb_users[] = {
        VCN_BASE_REF_639, VCN_BASE_REF_63D, VCN_BASE_REF_63B,
        VCN_BASE_REF_637, VCN_BASE_REF_62B, VCN_BASE_REF_60D,
    };
    static const u32 unused[] = {
        VCN_UNKNOWN_343,
        MDM_DMA_CTL,
        UVD_MIF_REF_ADDR_CONFIG,
        VCN_UNKNOWN_356,
        UVD_MIF_REF_UV_ADDR_CONFIG,
        VCN_UNKNOWN_357,
        VCN_RECON_LUMA_OFFSET,
        VCN_UNKNOWN_382,
        VCN_UNKNOWN_383,
        VCN_UNKNOWN_5A8,
        VCN_UNKNOWN_5A9,
        VCN_UNKNOWN_5EC,
        VCN_UNKNOWN_5ED,
        VCN_SOURCE_LUMA_OFFSET,
        VCN_UNKNOWN_28F,
    };
    static const u32 address_config[] = {
        UVD_MIF_RECON1_ADDR_CONFIG,
        UVD_MIF_RECON1_UV_ADDR_CONFIG,
    };
    static const u32 unused_entries[] = { 3, 0, 1, 16, 17 };
    /* The memory layout differs from card to card; the driver leaves it here.
     * Most units take only pipes, interleave, banks and shader engines. */
    u32 config = rd(UVD_GFX10_ADDR_CONFIG), simple = config & 0x18703fu, i;

    for (i = 0; i < sizeof(dpb_users) / 4u; i++)
        set_base(dpb_users[i], job.dpb.lo, job.dpb.hi);
    set_base(VCN_BASE_RECON_635, job.target.lo, job.target.hi);
    set_base(VCN_BASE_RECON_60B, job.target.lo, job.target.hi);
    set_base(VCN_BASE_MOTION_613, job.ctx.lo, job.ctx.hi);
    set_base(VCN_BASE_MOTION_609, job.ctx.lo, job.ctx.hi);
    set_base(VCN_BASE_TABLES, job.scaling.lo, job.scaling.hi);
    for (i = 0; i < sizeof(unused) / 4u; i++)
        wr(unused[i], 0);
    for (i = 0; i < 2u; i++)
        wr(address_config[i], simple);
    wr(VCN_ADDR_CONFIG_977, config);
    table(VCN_SURFACE_ADDR_CONFIG4, simple);
    table(VCN_SURFACE_ADDR_CONFIG14, simple);
    for (i = 0; i < sizeof(unused_entries) / 4u; i++)
        table(unused_entries[i], 0);

    wr(VCN_TARGET_CHROMA_OFFSET, job.chroma_offset);
    wr(VCN_RECON_CHROMA_OFFSET, job.chroma_offset);
    wr(VCN_TARGET_PITCH, (job.uv_pitch << 17) | job.pitch);
    wr(VCN_RECON_PITCH, ((job.uv_pitch - 1u) << 16) | (job.pitch - 1u));
    wr(UVD_MPC_PITCH, job.width);
    wr(VCN_SWIZZLE_975, job.swizzle);
    wr(VCN_SWIZZLE_976, job.swizzle);
    wr(VCN_SWIZZLE_978, 0x12u | ((0x08c0u >> ((job.swizzle & 3u) << 2)) & 15u));
    wr(VCN_RECON_LAYOUT, layout());

    wr(VCN_UNKNOWN_973, 2); /* ? from here on */
    wr(VCN_UNKNOWN_974, 2);
    wr(VCN_SOURCE_LAYOUT, 0x1080050u);
    table(VCN_SURFACE_UNKNOWN(2), 0x3fff3fffu);
    table(VCN_SURFACE_UNKNOWN(18), 0x00ff00ffu);
    table(VCN_SURFACE_UNKNOWN(19), 0x1c0du);
    table(VCN_SURFACE_SAMPLE_FORMAT, 0x380du);
}

/* Picture size for the deblocking unit, width in units of 8 and height of 4.
 * Above 4096 the top bits do not fit and have places of their own. */
void set_filter_size(u32 w8, u32 h4)
{
    u32 x = w8 - 1u, y = h4 - 2u;

    wr(VCN_DEBLOCK_SIZE, (y << 22) | ((x & 0x1ffu) << 14) | (x >> 9 << 8) | (y >> 10 << 10));
}

/* VCN 2.2 has two more line buffers and wants the picture size.  Untested. */
static void setup_vcn22(void)
{
    static const u32 buffers[][2] = {
        { VCN_LINE_I(0), 0x18000000 },
        { VCN_LINE_I_SIZE(0), 0x18006 },
        { VCN_LINE_I(1), 0x8001800 },
        { VCN_LINE_I_SIZE(1), 0x8006 },
    };
    u32 i;

    for (i = 0; i < sizeof(buffers) / sizeof(buffers[0]); i++) {
        wr(VCN_BUFFER_INDEX, buffers[i][0]);
        wr(VCN_BUFFER_DATA, buffers[i][1]);
    }
    table(VCN_SURFACE_UNKNOWN(0x2c), 0x185805u);
    table(VCN_SURFACE_HEIGHT, job.height);
    table(VCN_SURFACE_WIDTH, job.width);
}

/* Switch on the units behind the parser. */
void enable_picture_units(u32 mode, u32 residual_mode, u32 output_mode)
{
    u32 v22 = rd(UVD_VERSION) == VERSION_2_2;

    wr(VCN_RESIDUAL_CTRL, residual_mode | (v22 ? 0x100000u : 0u));
    wr(VCN_INTER_CTRL, mode | (v22 ? 0x40000u : 0u));
    wr(VCN_DEBLOCK_CTRL, output_mode | (v22 ? 0x20000u : 0u));
    wr(VCN_MV_CTRL, mode | (v22 ? 0x40000u : 0u));
    if (v22)
        setup_vcn22();
}

/* Linear, and the standard, display and render tilings. */
int layout_supported(u32 flags)
{
    /* bit 0 dynamic store, 7 low latency, 8 store was resized: no difference here */
    if ((job.flags & ~0x181u) != flags || job.dpb_swizzle || job.luma_offset ||
        job.dpb_mode != job.mode)
        return 0;
    if (job.target_size < 256u || job.dpb_size < 256u || job.dpb_pitch > 16384u ||
        job.pitch > 16384u || job.uv_pitch > 16384u)
        return 0;
    if (job.swizzle == 0u)
        return job.mode <= 1u; /* GFX10 or GFX9 addressing */
    return job.swizzle < 28u && ((0x0f200e22u >> job.swizzle) & 1u) && job.mode == 0u;
}

/* Tables of the prediction unit: values follow in VCN_REF_TABLE_DATA. */
void ref_table(u32 which, u32 index)
{
    wr(VCN_REF_TABLE, which);
    wr(VCN_REF_TABLE_INDEX, index);
}

/* Load a table from VCN_BASE_TABLES into the engine, as one line. */
void load_table(u32 bytes, u32 how)
{
    wr(MDM_DMA_CMD, 0x40000000u);
    wr(MDM_DMA_CMD, 0x01000001u | (((bytes >> 3) - 1u) << 8));
    wr(MDM_DMA_CMD, how);
}

/* The parser and the picture units take the next block when the registers
 * with the state of the last one are 0. */
int block_taken(void)
{
    u32 n;

    for (n = 0; n < 200000u; n++) {
        if (!(rd(VCN_PARSER_PENDING) | rd(VCN_RESIDUAL_EVENT) | rd(VCN_INTER_EVENT) |
              rd(VCN_MV_EVENT)))
            return 1;
    }
    return 0;
}
