// SPDX-License-Identifier: GPL-2.0-only
/* H.264 encoder.  The engine does the work block by block; the firmware sets
 * it up, starts each block and writes the slice header.  "?" as in engine.c. */
#include "enc_engine.h"

/* Motion search: how many candidates to try and how far to refine. */
static void motion_search(volatile struct encoder *e, u32 w, u32 h)
{
    static const struct {
        u32 r[9];
    } presets[2] = {
        { { 0x404017e, 0x4041010, 0x180e6840, 0, 0x7e0000, 0x9001807e,
            1 } }, /* speed; what AMD has for balance is slower and worse */
        { { 0x4040000, 0x4042424, 0x000e6840, 0x100000, 0x700000, 0x90010070, 0 } }, /* quality */
    };
    const u32 *p = presets[e->preset >= 2u].r;

    wr(VCN_SEARCH_SIZE, (h >> 2 << 16) | w);
    wr(VCN_SEARCH_DEPTH_68B, p[0]);
    wr(VCN_SEARCH_DEPTH_68A, p[1]);
    wr(VCN_SEARCH_DEPTH_689, p[1]);
    wr(VCN_SEARCH_SHAPES, p[2]);
    wr(VCN_SEARCH_TABLE_INDEX, 4);
    wr(VCN_SEARCH_TABLE_DATA, 4);
    wr(VCN_SEARCH_TABLE_INDEX, 5);
    wr(VCN_SEARCH_TABLE_DATA, 0);
    wr(VCN_UNKNOWN_694, 0x190u);
    wr(VCN_UNKNOWN_68D, p[3]);
    wr(VCN_UNKNOWN_68F, p[3]);
    wr(VCN_UNKNOWN_691, p[3]);
    wr(VCN_SEARCH_CTRL, 0x41bu);
    wr(VCN_UNKNOWN_693, 0x200u);
    wr(VCN_SEARCH_MERGE, p[4]);
    wr(VCN_INTER_SIZE, (h >> 3 << 16) | w);
    wr(VCN_INTER_BLOCKS, 0x8000000u | (h >> 2 << 16) | w);
    wr(VCN_INTER_LISTS, 4);
    wr(VCN_INTER_MODE, 0x10400u);
    wr(VCN_SEARCH_LIMIT_INDEX, 0x38u);
    wr(VCN_SEARCH_LIMIT_DATA,
       p[5] | (e->h264.misc.half_pel ? 0u : 0x200u) | (e->h264.misc.quarter_pel ? 0u : 0x400u));
    wr(VCN_SEARCH_LIMIT_INDEX, 0x40u);
    wr(VCN_SEARCH_LIMIT_DATA, 0x11371702u);
    wr(VCN_SEARCH_LIMIT_INDEX, 0x58u);
    wr(VCN_SEARCH_LIMIT_DATA, p[6]);
}

/* The line buffers share one memory.  Most positions grow with the width. */
static void line_buffers(volatile struct encoder *e, u32 w, u32 p_picture)
{
    static const struct setting fixed_a[] = {
        { VCN_LINE_B(0), 0x810000 },
        { VCN_LINE_B_SIZE(0), 0x400 },
        { VCN_LINE_D(1), 0x1000000 },
    };
    static const struct setting fixed_b[] = {
        { VCN_LINE_D_SIZE(0), 0x2804 }, { VCN_LINE_C(2), 0xa000000 },
        { VCN_LINE_C_SIZE(2), 0xa04 },  { VCN_LINE_C(3), 0xa0000a0 },
        { VCN_LINE_C_SIZE(3), 0xa04 },
    };
    static const struct setting fixed_c[] = {
        { VCN_LINE_E(0), 0x140101c8 }, { VCN_LINE_E_SIZE(0), 0x286 }, { VCN_LINE_G(3), 0x22010000 },
        { VCN_LINE_G_SIZE(3), 0x446 }, { VCN_LINE_G(4), 0x14010088 }, { VCN_LINE_G_SIZE(4), 0x286 },
    };
    static const struct setting fixed_d[] = {
        { VCN_LINE_C(4), 0x4010218 }, { VCN_LINE_C_SIZE(4), 0x206 }, { VCN_LINE_C(5), 0x2010258 },
        { VCN_LINE_C_SIZE(5), 0x86 }, { VCN_LINE_C(6), 0x2010268 },  { VCN_LINE_C_SIZE(6), 0x86 },
    };
    static const struct setting fixed_e[] = {
        { VCN_LINE_G(5), 0x40100d8 }, { VCN_LINE_G_SIZE(5), 0x206 }, { VCN_LINE_G(6), 0x2010118 },
        { VCN_LINE_G_SIZE(6), 0x86 }, { VCN_LINE_G(7), 0x2010128 },  { VCN_LINE_G_SIZE(7), 0x86 },
    };
    static const struct setting search_a[] = {
        { VCN_LINE_A_SIZE(0), 0x1c002 }, { VCN_LINE_C(0), 0x10000278 },
        { VCN_LINE_C_SIZE(0), 0x7003 },  { VCN_LINE_C(1), 0x10000978 },
        { VCN_LINE_C_SIZE(1), 0x7003 },
    };
    static const struct setting search_b[] = {
        { VCN_LINE_H(0), 0x20000000 }, { VCN_LINE_H_SIZE(0), 0x1c002 },
        { VCN_LINE_H(1), 0x10001c00 }, { VCN_LINE_H_SIZE(1), 0x1507003 },
        { VCN_LINE_E(1), 0x15011078 }, { VCN_LINE_E_SIZE(1), 0x2a6 },
    };
    u32 mbw = w >> 4, w8 = w >> 3, w3 = 3u * w8, end;

    SET(fixed_a);
    wr(VCN_LINE_D_SIZE(1), (w8 << 4) | 6u);
    wr(VCN_LINE_B(1), 0x3000080u);
    wr(VCN_LINE_B_SIZE(1), (w3 << 4) | 6u);
    wr(VCN_LINE_D(0), 0x14000000u | w8);
    SET(fixed_b);
    wr(VCN_LINE_B(3), 0x10000080u + w3);
    wr(VCN_LINE_B_SIZE(3), 0x2806u);
    wr(VCN_LINE_B(4), 0x10000300u + w3);
    wr(VCN_LINE_B_SIZE(4), 0x1806u);
    wr(VCN_LINE_A(3), 0x2000000u);
    wr(VCN_LINE_A_SIZE(3), (w8 << 5) | 6u);
    buffer(VCN_LINE_F(2), (w8 << 22) | (0x280u + w8));
    buffer(VCN_LINE_F_SIZE(2), (mbw << 4) | 6u);
    wr(VCN_LINE_B(2), 0x1010480u + w3);
    wr(VCN_LINE_B_SIZE(2), 0x26u);
    wr(VCN_LINE_C(7), 0x22010140u);
    wr(VCN_LINE_C_SIZE(7), 0x446u);
    BUFFERS(fixed_c);
    SET(fixed_d);
    BUFFERS(fixed_e);
    wr(VCN_LINE_D(3), 0x8000280u + 3u * mbw);
    wr(VCN_LINE_D_SIZE(3), (mbw << 8) | 6u);
    if (input_is_rgb(e))
        color_buffers(e, 0x484u + w3);
    if (p_picture) {
        end = 0x280u + 19u * mbw;
        wr(VCN_LINE_A(0), 0x20000000u | (w >> 2));
        SET(search_a);
        wr(VCN_LINE_B(5), (input_is_rgb(e) ? 0x10000504u : 0x10000484u) + w3);
        wr(VCN_LINE_B_SIZE(5), 0x7003u);
        BUFFERS(search_b);
        buffer(VCN_LINE_F(0), 0x4000000u | end);
        buffer(VCN_LINE_F_SIZE(0), 0x406u);
        buffer(VCN_LINE_F(1), 0x4000000u | (end + 0x40u));
        buffer(VCN_LINE_F_SIZE(1), 0x206u);
        wr(VCN_LINE_D(2), 0x8810000u | (end + 0x60u));
        wr(VCN_LINE_D_SIZE(2), 0x116u);
    }
    wr(VCN_UNKNOWN_338, (w << 16) | 0x3c0edu);
}

/* The cost of a bit for each QP, four to a word. */
static void setup_costs(u32 p_picture)
{
    /* In 1/16.  With a lower cost P pictures spend more on motion and save it in
     * what is left over: 10 to 25 % for moving video against 16. */
    u32 value = p_picture ? 9u : 16u;
    u32 i, k, v, cost;

    for (i = 0; i < 52u; i += 4u) {
        for (k = v = 0; k < 4u; k++) {
            cost = (qp_weights[i + k] * value + 8u) >> 4;
            v |= (cost ? cost : 1u) << (8u * k);
        }
        k = i >> 2;
        wr(VCN_WEIGHT_INDEX, k < 10u ? k : k + 6u);
        wr(VCN_WEIGHT_DATA, v);
    }
}

/* Size, kind of picture and deblocking. */
static void setup_modes(volatile struct encoder *e, u32 w, u32 h, u32 p_picture)
{
    u32 mbw = w >> 4, mbh = h >> 4, cabac = e->h264.misc.cabac;

    wr(VCN_ACTIVITY_SIZE, (mbh << 21) | (mbw << 12) | 0x111u);
    wr(VCN_MV_SIZE, (((h + 63u) & ~63u) << 9) | w);
    wr(VCN_MV_TILES, 4);
    wr(VCN_MV_SLICE_START, 0);
    wr(VCN_MV_COL_SOURCE, p_picture ? 0u : 0x20u);
    wr(VCN_MV_CTRL, 0x4010bu);
    wr(VCN_RESIDUAL_SIZE, 0x80000000u | (h << 16) | w);
    wr(VCN_RESIDUAL_FORMAT, 0);
    wr(VCN_INTRA_MODE, e->h264.misc.constrained_intra ? INTRA_CONSTRAINED : 0u);
    wr(VCN_RESIDUAL_SLICE, p_picture ? 2u : 4u);
    wr(VCN_UNKNOWN_49C, p_picture ? 0x1100u : 0x100u);
    wr(VCN_WRITER_SIZE, (h << 16) | w);
    wr(VCN_ENTROPY_CTRL, (cabac ? 0x3236u : 0x3036u) | ((e->h264.misc.cabac_init & 3u) << 10));
    wr(VCN_ENC_SLICE_TYPE, p_picture ? 1u : 2u);
    wr(VCN_UNKNOWN_6C6, 1);
    wr(VCN_WRITER_MODE, 0x380u);
    wr(VCN_DEBLOCK_BLOCKS, 0x200000u | DEBLOCK_ROWS(mbh) | DEBLOCK_COLS(mbw));
    wr(VCN_H264_ENC_DEBLOCK,
       DEBLOCK_MIN_TB(1u) | DEBLOCK_ACROSS_SLICES | (e->h264.deblock.mode ? 0u : DEBLOCK_OFF) |
           DEBLOCK_TC(e->h264.deblock.beta) | DEBLOCK_BETA(e->h264.deblock.alpha) |
           DEBLOCK_CR_OFFSET(e->h264.deblock.cr_offset) |
           DEBLOCK_CB_OFFSET(e->h264.deblock.cb_offset));
    wr(VCN_DEBLOCK_MODE, e->h264.deblock.mode == 1u ? 8u : 0u);
    wr(VCN_DEBLOCK_SLICE, p_picture ? 0u : 2u);
    wr(VCN_RECON_FIELD, 0);
    wr(VCN_DEBLOCK_SIZE, 0);
}

static void picture(volatile struct encoder *e, u32 w, u32 h, u32 p_picture)
{
    /* memory credits and time limits (?) */
    static const struct setting credits_a[] = {
        { VCN_UNKNOWN_339, 0x15 },
        { VCN_UNKNOWN_2CF, 0x480000 },
        { VCN_SAMPLE_FORMAT_3A7, 0x2108000 },
        { VCN_SAMPLE_FORMAT_3AA, 0x5013 },
        { VCN_SAMPLE_FORMAT_39F, 0x5013 },
        { VCN_SAMPLE_FORMAT_3AC, 0x15 },
        { VCN_BUFFER_MAP_50E, 0x2311 },
    };
    static const struct setting credits_p[] = {
        { VCN_UNKNOWN_686, 0x146830 }, { VCN_UNKNOWN_687, 0xaa9 },
        { VCN_UNKNOWN_697, 0x44000 },  { VCN_BUFFER_MAP_4C7, 0x323534 },
        { VCN_UNKNOWN_4F9, 0x3029 },   { VCN_BUFFER_MAP_4FA, 0x212000 },
    };
    static const struct setting credits_b[] = {
        { VCN_BUFFER_MAP_489, 0x36000300 },
        { VCN_BUFFER_MAP_48A, 0x350034 },
        { VCN_BUFFER_MAP_48B, 0x29252624 },
        { VCN_BUFFER_MAP_494, 0x44282743 },
        { VCN_BUFFER_MAP_495, 0x23223012 },
        { VCN_BUFFER_MAP_49B, 0x46000032 },
        { VCN_BUFFER_MAP_4B1, 0x4745 },
        { VCN_BUFFER_MAP_6CF, 0x31282743 },
        { VCN_BUFFER_MAP_6D0, 0x44321012 },
        { VCN_UNKNOWN_569, 0x11e345 },
        { VCN_UNKNOWN_54E, 0xcca13 },
        { VCN_UNKNOWN_54F, 0x2295324 },
        { VCN_UNKNOWN_2E2, 0 },
    };
    static const struct setting clear[] = {
        { VCN_UNKNOWN_1A0, 0x2ffff },
        { VCN_UNKNOWN_1A1, 0 },
    };
    static const struct setting clear_b[] = {
        { VCN_SEARCH_TABLE_INDEX, 0 }, { VCN_SEARCH_TABLE_DATA, 0 },  { VCN_UNKNOWN_6D8, 0 },
        { VCN_UNKNOWN_4A3, 0 },        { VCN_SEARCH_LIMIT_INDEX, 0 }, { VCN_SEARCH_LIMIT_DATA, 0 },
        { VCN_UNKNOWN_552, 0 },
    };
    u32 mbw = w >> 4, mbh = h >> 4;

    setup_modes(e, w, h, p_picture);
    if (p_picture)
        motion_search(e, w, h);

    wr(VCN_BUFFER_CTRL, encoder_is_22() ? 0x80100u : 0x100u);
    buffer(VCN_BUFFER_CREDITS(0), 0x00f215c8u); /* ? */
    buffer(VCN_BUFFER_CREDITS(1), 0x0ea30c41u);
    buffer(VCN_BUFFER_CREDITS(2), 0x13182dacu);
    SET(credits_a);
    encoder_input(e, 0x2308830u);
    if (p_picture)
        SET(credits_p);
    SET(credits_b);
    buffer(VCN_BUFFER_CREDITS(5), 0x3ccb1c19u);
    wr(VCN_UNKNOWN_2CE, 0x9515u);
    line_buffers(e, w, p_picture);
    setup_costs(p_picture);
    SET(clear);
    wr(VCN_H264_ENC_WIDTH, 0xa0140000u | (mbw - 1u));
    wr(VCN_UNKNOWN_184, 0);
    /* a stripe of intra blocks that moves on with each picture */
    wr(VCN_H264_ENC_REFRESH, e->refresh.mode && e->refresh.size
                                 ? (e->refresh.mode & 3u) | ((e->refresh.offset & 0x1ffu) << 2) |
                                       (((e->refresh.size - 1u) & 0x1ffu) << 11)
                                 : 0u);
    if (input_is_rgb(e)) {
        color_begin(e);
        wr(VCN_ACTIVITY_CTRL, 0x20f84215u | (((mbh - 1u) & 3u) << 15));
        wr(VCN_ACTIVITY_RULE, e->quality.by_activity ? ACTIVITY_RULE(0) : 0u);
        wr(VCN_ACTIVITY_SIZE, (mbh << 21) | (mbw << 12) | 0x111u);
    }
    SET(clear_b);
    encoder_timers();
}

static void header_gap(volatile struct encoder *e, u32 what, u32 first, int qp_delta)
{
    (void)e;
    if (what == 0x20000u)
        push_ue(first);
    if (what == 0x20001u)
        push_ue(qp_delta > 0 ? 2u * (u32)qp_delta - 1u : 2u * (u32)-qp_delta);
}

/* Fetches ahead of the encoder: the source every 4 blocks, and every 8 blocks
 * the part of the reference picture that ends at block `last`. */

/* Blocks of the source that one step loads.  RGB is loaded row by row, so the
 * last step of a row can be short. */
static u32 group(u32 at, u32 mbw, u32 rgb)
{
    u32 left = mbw - at % mbw;

    return rgb && left < 4u ? left : 4u;
}

#define FETCH_SOURCE(count) (BIT(26) | ((count) - 1u))
#define FETCH_REFERENCE     BIT(27)

/* count: blocks of the source or 0; older: also the older picture around `block` */
static u32 fetch(u32 block, u32 mbw, u32 count, u32 older)
{
    u32 last = block + 15u, v = count ? FETCH_SOURCE(count) : 0u;

    if (older)
        v |= FETCH_REFERENCE | 0x70u | ((last / mbw) << 17) | ((last % mbw) << 8);
    return v;
}

static int flush(u32 what)
{
    int ok = wait_idle(MDM_ENC_PIPE_BUSY, BUSY_PIPE);

    wr(VCN_ENC_FLUSH, what);
    (void)rd(VCN_ENC_FLUSH);
    return ok;
}

static int start_slice(u32 mbw, u32 qp, u32 blocks)
{
    int ok;

    wr(VCN_ENC_SLICE_QP, (qp << 22) | 0x2d983u);
    ok = wait_idle(VCN_H264_ENC_STATUS, 0x80000000u);
    wr(VCN_H264_ENC_WIDTH, 0x60144000u | (mbw - 1u));
    wr(VCN_H264_ENC_SLICE_QP, qp << 24);
    wr(VCN_UNKNOWN_182, 0x33b60000u);
    wr(VCN_UNKNOWN_194, 0xffffffffu);
    wr(VCN_UNKNOWN_195, 1);
    wr(VCN_H264_ENC_BLOCKS, blocks - 1u);
    return ok;
}

static int acceptable(volatile struct encoder *e, u32 limit)
{
    u32 w = e->init.width, h = e->init.height;

    return w >= 128u && h >= 16u && w <= 4096u && h <= 4096u && !((w | h) & 15u) &&
           encoder_accepts(e, limit);
}

/* On the PS5 the engine stops at the second block of the next slice of a P picture,
 * with AMD's firmware as well, unless the slice before is pushed out like the end of a
 * picture. */
static int end_slice(u32 blocks)
{
    return wait_idle(VCN_H264_ENC_STATUS, 0x80000000u) &
           flush(0x5090000u | (blocks & 1u ? 0x40000000u : 0u)) & flush(0x4020000u) &
           flush(0x4020000u) & wait_idle(MDM_ENC_PIPE_BUSY, BUSY_PIPE);
}

/* Units that the encoder needs, and those for the motion search. */
#define CLOCKS                                                                                     \
    (SUVD_SIT | SUVD_SCM | SUVD_SDB | SUVD_SIT_HEVC | SUVD_SCM_HEVC | SUVD_SDB_H264 | SUVD_ENT |   \
     SUVD_SIT_HEVC_ENC | SUVD_SITE | SUVD_EFC)
#define CLOCKS_SEARCH (SUVD_SMP | SUVD_IME)

/* A picture on its way through the engine. */
struct work {
    volatile struct encoder *e;
    u32 w, h, wide, high, blocks; /* wide, high: in blocks */
    u32 p, rgb, qp;
    u32 busy;                  /* what a fetch keeps busy */
    u32 loaded, ahead;         /* blocks of the source, and how many before the current one */
    u32 per_slice, first, end; /* the current slice */
    u32 apart;                 /* see end_slice() */
};

static void find_slices(struct work *k)
{
    volatile struct encoder *e = k->e;

    k->per_slice = e->slices.mode == 0u && e->slices.blocks >= 4u ? e->slices.blocks : k->blocks;
    /* a slice needs three blocks for its header; the last one gets what is left */
    if (k->blocks % k->per_slice && k->blocks % k->per_slice < 3u)
        k->per_slice = k->blocks;
}

/* The position of the last block, padding and size. */
static int setup_size(const struct work *k)
{
    volatile struct encoder *e = k->e;
    u32 last = ((k->high - 1u) << 9) | (k->wide - 1u), rgb = k->rgb;
    int ok = 1;

    /* with ACTIVITY_ON the engine changes the QP by itself */
    wr(VCN_ACTIVITY_CTRL, (rgb ? 0x20184215u : 0x184215u) |
                              (e->quality.by_activity ? ACTIVITY_ON : 0u) |
                              (((k->high - 1u) & 3u) << 15));
    if (rgb)
        ok = wait_idle(VCN_EFC_BUSY, ~0u);
    table(VCN_SURFACE_ENC_PADDING,
          ((e->init.padding_y & 15u) << 22) | ((e->init.padding_x >> 3 & 1u) << 18) | last);
    table(VCN_SURFACE_ENC_SIZE,
          (rgb ? 0x4a00000u : 0xa00000u) | (rgb && e->output.location ? 0x1000000u : 0u) | last);
    if (rgb) {
        input_layout(e);
        table(VCN_SURFACE_UNKNOWN(0x25), 0);
        table(VCN_SURFACE_UNKNOWN(0x23), 0x100u);
        table(VCN_SURFACE_UNKNOWN(0x24), 0x100u);
    }
    table(VCN_SURFACE_UNKNOWN(0x17), 0x3e0740u);
    return ok;
}

static int fetch_and_wait(const struct work *k, u32 what)
{
    wr(VCN_FETCH, what);
    return wait_idle(MDM_ENC_PIPE_BUSY, k->busy);
}

/* Load the first blocks of the source and of the older picture. */
static int start_fetches(struct work *k)
{
    int ok = fetch_and_wait(k, 0x80000000u);

    if (k->rgb) /* the colours take one more step */
        ok &= fetch_and_wait(k, FETCH_SOURCE(4u));
    ok &= fetch_and_wait(k, FETCH_SOURCE(4u) | (k->p ? FETCH_REFERENCE | 0x60u : 0u));
    k->loaded = 8u + group(8, k->wide, k->rgb);
    ok &= fetch_and_wait(k, FETCH_SOURCE(k->loaded - 8u) | (k->p ? FETCH_REFERENCE | 0x770u : 0u));
    k->ahead = k->loaded;
    wr(VCN_UNKNOWN_506, 0);
    return ok;
}

/* The next blocks of the source, when it is time for them. */
static u32 next_group(struct work *k, u32 i)
{
    u32 count = k->loaded - i == k->ahead ? group(k->loaded, k->wide, k->rgb) : 0u;

    k->loaded += count;
    return count;
}

static int slice_header(const struct work *k, u32 first)
{
    return write_header(k->e, header_gap, first, (int)block_qp(k->qp, first, 0) - 26);
}

/* Block i is the first of a slice. */
static int begin_slice(struct work *k, u32 i)
{
    if (i && k->apart) {
        (void)rd(VCN_H264_ENC_START);
        if (!end_slice(k->end - k->first))
            return 0;
        fill_byte();
        if (!slice_header(k, i))
            return 0;
    }
    k->first = i;
    k->end = k->blocks - i > k->per_slice ? i + k->per_slice : k->blocks;
    return start_slice(k->wide, block_qp(k->qp, i, 0), k->end - i);
}

static int encode_block(struct work *k, u32 i)
{
    u32 count, older = k->p && (i & 7u) == 0u;
    int ok = 1;

    (void)rd(VCN_H264_ENC_START); /* the last start has arrived; ports do not wait for it */
    enc_select(0);                /* waits while three blocks are under way */
    (void)enc_wait(0);            /* bits so far */
    (void)enc_wait(0);            /* bit 0: last block of the slice */
    wr(VCN_H264_ENC_BLOCK_QP, block_qp(k->qp, i, 0) << 6);
    count = next_group(k, i);
    wr(VCN_H264_ENC_WAIT, BUSY_PIPE | (count ? BUSY_RD_CUR : 0u) |
                              (count && k->rgb ? BUSY_EFC : 0u) | (older ? BUSY_RD_REF : 0u));
    if (count || older)
        wr(VCN_H264_ENC_FETCH, fetch(i, k->wide, count, older));
    if (i == k->first + 2u && !(k->first && k->apart)) { /* now the slice before is written */
        if (k->first)
            fill_byte();
        ok = slice_header(k, k->first);
    }
    wr(VCN_H264_ENC_START,
       (k->p ? 0x7f10000u : 0xbc10000u) | (i + 1u == k->end ? 0x20000000u : 0u));
    return ok;
}

/* Push the last blocks through the units. */
static int finish_blocks(struct work *k)
{
    u32 kind = k->p ? 0x4000000u : 0x8000000u, count;
    int ok = wait_idle(VCN_H264_ENC_STATUS, 0x80000000u);

    wr(VCN_UNKNOWN_4A8, 0);
    wr(VCN_UNKNOWN_4AA, 0);
    ok &= wait_idle(MDM_ENC_PIPE_BUSY, BUSY_PIPE | (k->p ? k->busy : k->busy & ~BUSY_RD_REF));
    ok &= flush(kind | 0x1090000u | ((k->end - k->first) & 1u ? 0x40000000u : 0u));
    count = next_group(k, k->blocks);
    if (count)
        wr(VCN_FETCH, fetch(k->blocks, k->wide, count, k->p && (k->blocks & 7u) == 0u));
    ok &= flush(kind | 0x20000u);
    return ok & flush(kind | 0x20000u);
}

int h264_encode(volatile struct encoder *e, u32 vmid, u32 qp, struct encoder_result *r)
{
    struct work k = { 0 };
    u32 i, limit = encoder_limit(e);
    int ok;

    (void)vmid;
    if (!acceptable(e, limit))
        return 0;
    k.e = e;
    k.w = e->init.width;
    k.h = e->init.height;
    k.wide = k.w >> 4;
    k.high = k.h >> 4;
    k.blocks = k.wide * k.high;
    k.p = e->picture.type == PICTURE_P;
    k.rgb = (u32)input_is_rgb(e);
    k.qp = qp;
    k.busy = k.rgb ? BUSY_FETCH | BUSY_EFC : BUSY_FETCH;
    k.apart = k.p && rd(UVD_VERSION) == VERSION_PS5;
    find_slices(&k);
    start_qp_map(e);
    encoder_begin(CODEC_H264 | CODEC_ENCODE, k.p ? ~(CLOCKS | CLOCKS_SEARCH) : ~CLOCKS,
                  e->h264.misc.cabac ? 0x80u : 0u);
    encoder_surfaces(e, k.p, limit);
    picture(e, k.w, k.h, k.p);

    ok = wait_idle(MDM_ENC_PIPE_BUSY, BUSY_ANY) & wait_idle(VCN_MEM_BUSY, 2u);
    ok &= setup_size(&k);
    ok &= start_fetches(&k);
    for (i = 0; ok && i < k.blocks; i++) {
        if (i == k.end)
            ok = begin_slice(&k, i);
        if (ok)
            ok = encode_block(&k, i);
    }
    if (!ok || !finish_blocks(&k))
        return give_up();
    fill_byte();
    return encoder_end(r);
}
