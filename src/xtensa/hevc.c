// SPDX-License-Identifier: GPL-2.0-only
/* HEVC: Main and Main 10 profile.  We parse the slice header and
 * start every coding tree block. */
#include "engine.h"

/* Byte offsets in rvcn_dec_message_hevc_t. */
enum {
    SPS_FLAGS = 0,
    PPS_FLAGS = 4,
    CHROMA = 8,
    DEPTH_Y = 9,
    DEPTH_C = 10,
    LOG2_POC = 11,
    DPB_M1 = 12,
    MIN_CB = 13,
    DIFF_CB = 14,
    MIN_TB = 15,
    DIFF_TB = 16,
    DEPTH_INTER = 17,
    DEPTH_INTRA = 18,
    PCM_Y = 19,
    PCM_C = 20,
    PCM_MIN = 21,
    PCM_DIFF = 22,
    EXTRA_BITS = 23,
    NUM_RPS = 24,
    NUM_LT = 25,
    CB_QP = 28,
    CR_QP = 29,
    BETA = 30,
    TC = 31,
    QP_DEPTH = 32,
    L0 = 26,
    L1 = 27,
    TILE_COLS = 33,
    TILE_ROWS = 34,
    MERGE = 35,
    COL_WIDTH = 36,
    ROW_HEIGHT = 74,
    INIT_QP = 116,
    CUR_SLOT = 118,
    CUR_POC = 120,
    REF_SLOT = 124,
    REF_POC = 140,
    BEFORE = 204,
    AFTER = 212,
    LT_CURR = 220,
    SCALING_DC = 228,
    NON_REF = 237,
    P010 = 238,
    MSB_ALIGNED = 239,
    TO_8_BIT = 240,
    RPS_BITS = 276
};
enum {
    SPS_SCALING = 1,
    SPS_AMP = 2,
    SPS_SAO = 4,
    SPS_PCM = 8,
    SPS_PCM_NO_LF = 0x10,
    SPS_LONG_TERM = 0x20,
    SPS_TMVP = 0x40,
    SPS_SMOOTH = 0x80
};
enum {
    PPS_DEPENDENT = 1,
    PPS_OUTPUT = 2,
    PPS_SIGN = 4,
    PPS_CABAC_INIT = 8,
    PPS_CIP = 0x10,
    PPS_TSKIP = 0x20,
    PPS_CU_QP = 0x40,
    PPS_CHROMA_QP = 0x80,
    PPS_WP = 0x100,
    PPS_WB = 0x200,
    PPS_BYPASS = 0x400,
    PPS_TILES = 0x800,
    PPS_WPP = 0x1000,
    PPS_UNIFORM = 0x2000,
    PPS_LF_TILES = 0x4000,
    PPS_LF_SLICES = 0x8000,
    PPS_DB_OVERRIDE = 0x10000,
    PPS_DB_OFF = 0x20000,
    PPS_LIST_MOD = 0x40000,
    PPS_EXTENSION = 0x80000
};

#define PORT_SLICE_START(n) (((n) << 8) | 0xd)
#define PORT_SLICE_END      0xe
#define PORT_DATA_END       0xc
/* What to do with the CABAC contexts. */
#define PORT_CONTEXTS(what) (((what) << 8) | 0xb)
enum { SAVE_SEGMENT = 1, LOAD_SEGMENT = 2, NEW_CONTEXTS = 4, SAVE_ROW = 8, LOAD_ROW = 16 };

enum { SLICE_B = 0, SLICE_P = 1, SLICE_I = 2 };
enum {
    NAL_BLA_W_LP = 16,
    NAL_IDR_W_RADL = 19,
    NAL_IDR_N_LP = 20,
    NAL_LAST_IRAP = 23,
    NAL_LAST_SLICE = 31,
};

#define MOTION_ROW(cols, c) (((cols) * ((c) == 6 ? 128 : (c) == 5 ? 64 : 16) + 255) & ~255)

static u32 msg8(u32 n) { return (job.hevc[n >> 2] >> ((n & 3) << 3)) & 255; }
static u32 bits_for(u32 n)
{
    u32 b = 0;
    while ((1u << b) < n)
        b++;
    return b;
}

/* Most buffers hold one line of the picture, so their place depends on the
 * width. */
static void setup_line_buffers(u32 cols, u32 log2ctb)
{
    u32 k = 1u << (log2ctb - 4), w = cols << log2ctb, real = job.width, at;
    /* above 4096 two buffers double and the last ones are not used */
    u32 wide = real > 4096, big = wide || job.height > 4096, line = wide ? 0x2800 : real + real / 4;
    u32 t = msg8(MIN_TB), units = w / 2 >> t; /* one entry per smallest transform block */

    wr(VCN_BUFFER_CTRL, 2);
    wr(VCN_LINE_B(9), 0x830000);
    wr(VCN_LINE_B_SIZE(9), 0x400);
    wr(VCN_LINE_B(10), 0x810100);
    wr(VCN_LINE_B_SIZE(10), 0x401);
    wr(VCN_LINE_B(0), 0x2000180);
    wr(VCN_LINE_B_SIZE(0), 0x6007);
    line_buffer(VCN_LINE_B(5), VCN_LINE_B_SIZE(5), 0x10, 0x10780, 0x200);
    line_buffer(VCN_LINE_B(6), VCN_LINE_B_SIZE(6), 0x08, 0x10b80, 0x80);
    line_buffer(VCN_LINE_B(7), VCN_LINE_B_SIZE(7), 0x08, 0x10c80, 0x80);
    at = 0xd80;
    line_buffer(VCN_LINE_B(3), VCN_LINE_B_SIZE(3), k, at, w / 8);
    line_buffer(VCN_LINE_D(0), VCN_LINE_D_SIZE(0), 0x10, 0x10000, 0x200);
    line_buffer(VCN_LINE_D(1), VCN_LINE_D_SIZE(1), 0x10, 0x10400, 0x100);
    line_buffer(VCN_LINE_A(11), VCN_LINE_A_SIZE(11), 0x14, 0, 0x320);
    line_buffer(VCN_LINE_A(12), VCN_LINE_A_SIZE(12), 0x14, 0x320, 0x1e0);
    at += w / 8;
    line_buffer(VCN_LINE_B(2), VCN_LINE_B_SIZE(2), k, at, w / 8);
    at += w / 8;
    wr(VCN_LINE_B(4), ((w << 17) * (4 / k)) | at);
    wr(VCN_LINE_B_SIZE(4), lines(cols));
    at += cols;
    line_buffer(VCN_LINE_B(1), VCN_LINE_B_SIZE(1), 0x3e, at, 0x7c);
    wr(VCN_LINE_C(0), k >> t << 26);
    wr(VCN_LINE_C_SIZE(0), lines(units));
    line_buffer(VCN_LINE_C(1), VCN_LINE_C_SIZE(1), 0x01, 0x800000 | (units), 0x300);
    line_buffer(VCN_LINE_C(2), VCN_LINE_C_SIZE(2), k == 4 ? 0x20 : 0x40, units + 0x300, 0x80);
    line_buffer(VCN_LINE_C(3), VCN_LINE_C_SIZE(3), k == 4 ? 0x20 : 0x40, units + 0x380, 0x80);
    line_buffer(VCN_LINE_C(4), VCN_LINE_C_SIZE(4), 0x02, units + 0x400, 0x1b8);
    line_buffer(VCN_LINE_A(0), VCN_LINE_A_SIZE(0), wide ? 0x14 : 0x0a, 0x500, line);
    {
        u32 end = 0x500 + line;
        line_buffer(VCN_LINE_A(1), VCN_LINE_A_SIZE(1), 0x24, end, 0x90);
        line_buffer(VCN_LINE_A(2), VCN_LINE_A_SIZE(2), 0x24, end + 0x90, 0x90);
        line_buffer(VCN_LINE_A(3), VCN_LINE_A_SIZE(3), 0x22, end + 0x120, 0x44);
        line_buffer(VCN_LINE_A(4), VCN_LINE_A_SIZE(4), 0x22, end + 0x164, 0x44);
        line_buffer(VCN_LINE_A(5), VCN_LINE_A_SIZE(5), job.height > 4096 ? 0x04 : 0x02, end + 0x1a8,
                    big ? 0x800 : 0x400);
        wr(VCN_BUFFER_CTRL, big ? 0x20002 : 2);
        wr(VCN_BUFFER_MAP_489, 0x14131210); /* order of the buffers ? */
        wr(VCN_BUFFER_MAP_48A, 0x11310030);
        wr(VCN_BUFFER_MAP_48B, 0x00161715);
        wr(VCN_BUFFER_MAP_4C7, 0x3130);
        wr(VCN_BUFFER_MAP_423, 0x10);
        wr(VCN_BUFFER_MAP_50E, 0x2120);
        wr(VCN_BUFFER_MAP_50F, 0x242322);
        if (!big) {
            line_buffer(VCN_LINE_A(13), VCN_LINE_A_SIZE(13), 0x10, end + 0x5a8, 0x360);
            line_buffer(VCN_LINE_A(14), VCN_LINE_A_SIZE(14), 0x10, end + 0x908, 0x260);
            line_buffer(VCN_LINE_A(15), VCN_LINE_A_SIZE(15), 0x10, end + 0xb68, 0x300);
            indexed_line_buffer(VCN_LINE_F(6), VCN_LINE_F_SIZE(6), 0x0e, 0x600, 0xe00);
            line_buffer(VCN_LINE_B(8), VCN_LINE_B_SIZE(8), 0x0e, at + 0x7c, 0xe00);
            indexed_line_buffer(VCN_LINE_E(1), VCN_LINE_E_SIZE(1), 0x06, units + 0x5b8, 0x600);
            indexed_line_buffer(VCN_LINE_F(5), VCN_LINE_F_SIZE(5), 0x06, 0x1400, 0x600);
            indexed_line_buffer(VCN_LINE_F(7), VCN_LINE_F_SIZE(7), 0x08, 0x11a00, 0x50);
            indexed_line_buffer(VCN_LINE_F(4), VCN_LINE_F_SIZE(4), 0x0a, 0x1aa0, 0x140);
            indexed_line_buffer(VCN_LINE_E(0), VCN_LINE_E_SIZE(0), 0x0a, units + 0xbb8, 0xa0);
            indexed_line_buffer(VCN_LINE_E(2), VCN_LINE_E_SIZE(2), 0x10, units + 0xc58, 0x3c0);
        }
    }
}

/* Units that this codec needs. */
#define CLOCKS                                                                                     \
    (SUVD_SRE | SUVD_SIT | SUVD_SMP | SUVD_SCM | SUVD_SDB | SUVD_SRE_HEVC | SUVD_SIT_HEVC |        \
     SUVD_SCM_HEVC | SUVD_SDB_HEVC | SUVD_SCLR | SUVD_UVD_SC | SUVD_SIT_HEVC_DEC)

static void begin_picture(u32 deep)
{
    static const u32 ctx_users[] = {
        VCN_BASE_CTX_5F5,
        VCN_BASE_CTX_5F3,
        VCN_BASE_CTX_5F1,
        VCN_BASE_CTX_5EF,
    };
    u32 i;

    begin_common(CODEC_HEVC, SUVD_ALL & ~CLOCKS);
    setup_surfaces();
    for (i = 0; i < 4; i++)
        set_base(ctx_users[i], job.ctx.lo, job.ctx.hi);
    wr(VCN_SOURCE_PITCH, 0x7b);
    wr(VCN_RECON_FIELD, 0);
    wr(VCN_EVENT_ENABLE, EVENT_SLICE_DONE);
    wr(VCN_PARSER_CTRL, 0xff400c);
    if (deep) { /* 16-bit target */
        wr(VCN_RECON_LAYOUT, layout() | LAYOUT_16_BIT);
        wr(VCN_SOURCE_LAYOUT, 0x10800f0);
    }
    enable_picture_units(CODEC_HEVC, CODEC_HEVC, (deep ? 0x50000000 : 0) | CODEC_HEVC);
    wr(VCN_UNKNOWN_435, 0x3f);
    wr(UVD_JOB_DONE, 0);
    clocks_ready();
    start_reader();
}

struct header {
    u32 address, dependent, start, index, type, qp, sao, lf_across, cb, cr, tmvp, mvd_l1_zero,
        col_l1, col_ref, weighted, denom, merge, cabac_flip, no_deblock, beta, tc;
};

/* Reference picture lists: indices into the picture table of the message. */
static u32 list[2][16];
static u32 list_len[2];
static u32 weight[2][16][2];

static int sign8(u32 v) { return (int)(v << 24) >> 24; }
static u32 pack9(u32 y, u32 cb, u32 cr)
{
    return (y & 0x1ff) | ((cb & 0x1ff) << 9) | ((cr & 0x1ff) << 18);
}

/* RefPicListTemp0 and 1 (8.3.4): the three sets, repeated until full. */
static u32 candidates(u32 l, u32 *out)
{
    u32 n = 0, k, i, from;

    for (k = 0; k < 3; k++) {
        from = k == 2 ? LT_CURR : k == l ? BEFORE : AFTER;
        for (i = 0; i < 8 && n < 16; i++) {
            if (msg8(from + i) < 16)
                out[n++] = msg8(from + i);
        }
    }
    return n;
}

static int build_lists(u32 lists, u32 modification)
{
    static u32 temp[2][16];
    u32 l, i, k, total = 0;

    for (l = 0; l < lists; l++) {
        total = candidates(l, temp[l]);
        if (!total)
            return 0;
        for (i = 0, k = 0; i < 16; i++) {
            list[l][i] = temp[l][k];
            if (++k == total)
                k = 0;
        }
        if (modification && total > 1 && u(1)) {
            for (i = 0; i < list_len[l]; i++) {
                k = u(bits_for(total));
                if (k >= total)
                    return 0;
                list[l][i] = temp[l][k];
            }
        }
    }
    return 1;
}

/* pred_weight_table() */
static u32 read_weights(u32 lists)
{
    u32 ld = ue() & 7, cd = (ld + se()) & 7, l, i, luma, chroma;

    for (l = 0; l < lists; l++) {
        luma = chroma = 0;
        for (i = 0; i < list_len[l]; i++)
            luma |= u(1) << i;
        for (i = 0; i < list_len[l]; i++)
            chroma |= u(1) << i;
        for (i = 0; i < list_len[l]; i++) {
            u32 wy = 1u << ld, w[2], oy = 0, o[2], k;

            w[0] = w[1] = 1u << cd;
            o[0] = o[1] = 0;
            if ((luma >> i) & 1) {
                wy += se();
                oy = se();
            }
            if ((chroma >> i) & 1) {
                for (k = 0; k < 2; k++) {
                    int v;

                    w[k] += se();
                    v = (int)se() + 128 - ((int)(w[k] << 7) >> cd);
                    o[k] = (u32)(v < -128 ? -128 : v > 127 ? 127 : v);
                }
            }
            weight[l][i][0] = pack9(wy, w[0], w[1]);
            weight[l][i][1] = pack9(oy, o[0], o[1]);
        }
    }
    return (ld << 1) | (cd << 4);
}

/* The part of the header that only P and B slices have. */
static int read_inter(struct header *h, u32 pps)
{
    u32 lists = h->type == SLICE_B ? 2 : 1, l, i;

    list_len[0] = msg8(L0) + 1;
    list_len[1] = msg8(L1) + 1;
    if (u(1)) {
        list_len[0] = ue() + 1;
        if (lists == 2)
            list_len[1] = ue() + 1;
    }
    if (list_len[0] > 15 || list_len[1] > 15)
        return 0;
    if (!build_lists(lists, pps & PPS_LIST_MOD))
        return 0;
    if (lists == 1)
        list_len[1] = 0;
    if (lists == 2)
        h->mvd_l1_zero = u(1);
    if (pps & PPS_CABAC_INIT)
        h->cabac_flip = u(1);
    if (h->tmvp) {
        if (lists == 2)
            h->col_l1 = !u(1);
        if (list_len[h->col_l1] > 1)
            h->col_ref = ue();
        if (h->col_ref >= list_len[h->col_l1])
            return 0;
    }
    for (l = 0; l < lists; l++) {
        for (i = 0; i < list_len[l]; i++) {
            weight[l][i][0] = pack9(1, 1, 1);
            weight[l][i][1] = 0;
        }
    }
    h->weighted = (pps & (lists == 2 ? PPS_WB : PPS_WP)) != 0;
    if (h->weighted)
        h->denom = read_weights(lists);
    h->merge = 5 - ue();
    return h->merge >= 1 && h->merge <= 5;
}

/* Long-term pictures of the slice header.  The driver has resolved them. */
static void skip_long_term(void)
{
    u32 from_sps = msg8(NUM_LT) ? ue() : 0, n = from_sps + ue(), i;

    for (i = 0; i < n && i < 33; i++) {
        if (i < from_sps) {
            if (msg8(NUM_LT) > 1)
                (void)u(bits_for(msg8(NUM_LT)));
        } else {
            (void)u(msg8(LOG2_POC) + 4);
            (void)u(1);
        }
        if (u(1))
            (void)ue();
    }
}

/* The rest of every slice header.  The reader finds the entry points. */
static int skip_entry_points(u32 pps)
{
    u32 n, k;

    if (pps & (PPS_WPP | PPS_TILES)) {
        n = ue();
        if (n > 440)
            return 0;
        if (n) {
            k = ue() + 1;
            if (k > 32)
                return 0;
            for (; n; n--) {
                if (k > 16)
                    (void)u(k - 16);
                (void)u(k > 16 ? 16 : k);
            }
        }
    }
    if (job.hevc[PPS_FLAGS / 4] & PPS_EXTENSION) {
        n = ue();
        if (n > 256)
            return 0;
        while (n--)
            (void)u(8);
    }
    (void)u(1);
    return 1;
}

#define SKIP 2

/* slice_segment_header(); 0 if it needs something we lack. */
/* The driver knows which pictures are references; only the size of this part matters. */
static int skip_reference_set(void)
{
    u32 n, k;

    if (u(1)) { /* one of the sets in the headers */
        if (msg8(NUM_RPS) > 1)
            (void)u(bits_for(msg8(NUM_RPS)));
        return 1;
    }
    n = job.hevc[RPS_BITS / 4];
    if (n == 0 || n > 1024)
        return 0;
    for (; n; n -= k) {
        k = n > 16 ? 16 : n;
        (void)u(k);
    }
    return 1;
}

static void read_filters(struct header *h, u32 pps)
{
    h->no_deblock = (pps & PPS_DB_OFF) != 0;
    h->beta = msg8(BETA);
    h->tc = msg8(TC);
    if ((pps & PPS_DB_OVERRIDE) && u(1)) {
        h->no_deblock = u(1);
        if (!h->no_deblock) {
            h->beta = se();
            h->tc = se();
        }
    }
    h->lf_across = (pps & PPS_LF_SLICES) != 0;
    if ((pps & PPS_LF_SLICES) && (h->sao || !h->no_deblock))
        h->lf_across = u(1);
}

/* What only the first segment of a slice has. */
static int read_independent(struct header *h, u32 nal)
{
    u32 pps = job.hevc[PPS_FLAGS / 4], sps = job.hevc[SPS_FLAGS / 4];

    h->start = h->address;
    h->tmvp = h->mvd_l1_zero = h->col_l1 = h->col_ref = h->weighted = h->denom = 0;
    h->cb = h->cr = h->cabac_flip = h->sao = 0;
    h->merge = 5;
    if (msg8(EXTRA_BITS))
        (void)u(msg8(EXTRA_BITS));
    h->type = ue();
    if (h->type > SLICE_I)
        return 0;
    if (pps & PPS_OUTPUT)
        (void)u(1);
    if (nal != NAL_IDR_W_RADL && nal != NAL_IDR_N_LP) {
        (void)u(msg8(LOG2_POC) + 4);
        if (!skip_reference_set())
            return 0;
        if (sps & SPS_LONG_TERM)
            skip_long_term();
        if (sps & SPS_TMVP)
            h->tmvp = u(1);
    }
    if (sps & SPS_SAO) {
        h->sao = u(1);
        h->sao |= u(1) << 1;
    }
    if (h->type != SLICE_I && !read_inter(h, pps))
        return 0;
    h->qp = 26 + (u32)sign8(msg8(INIT_QP)) + se();
    if ((int)h->qp > 51 || (int)h->qp < -6 * (int)msg8(DEPTH_Y))
        return 0;
    if (pps & PPS_CHROMA_QP) {
        h->cb = se();
        h->cr = se();
    }
    read_filters(h, pps);
    return 1;
}

/* slice_segment_header() (7.3.6.1) */
static int read_header(struct header *h, u32 blocks)
{
    u32 pps = job.hevc[PPS_FLAGS / 4], nal, first;

    (void)u(1);
    nal = u(6);
    if (nal > NAL_LAST_SLICE)
        return SKIP;
    (void)u(6);
    (void)u(3);
    h->address = h->dependent = 0;
    first = u(1);
    if (nal >= NAL_BLA_W_LP && nal <= NAL_LAST_IRAP)
        (void)u(1); /* no_output_of_prior_pics_flag */
    (void)ue();     /* slice_pic_parameter_set_id */
    if (!first) {
        if (blocks < 2)
            return 0;
        if (pps & PPS_DEPENDENT)
            h->dependent = u(1);
        h->address = u(bits_for(blocks));
        if (!h->address)
            return 0;
    }
    if (!h->dependent) {
        if (h->address) {
            (void)vcpu_port(PORT_SLICE_END, 0);
            h->index++;
        }
        if (!read_independent(h, nal))
            return 0;
    }
    return skip_entry_points(pps);
}

static int poc_of(u32 ref) { return (int)job.hevc[REF_POC / 4 + ref]; }

/* 0x7f: the driver does not know the picture, as after a jump in the stream. */
static u32 slot_of(u32 ref)
{
    u32 slot = msg8(REF_SLOT + ref) & 0x7f;

    return slot == 0x7f ? msg8(CUR_SLOT) : slot;
}

static u32 is_long_term(u32 ref)
{
    u32 i;

    for (i = 0; i < 8; i++) {
        if (msg8(LT_CURR + i) == ref)
            return 1;
    }
    return 0;
}

/* Picture slots: at least n, or as many as the message names. */
static u32 slots_from(u32 n)
{
    u32 i, slot;

    for (i = 0; i < 17; i++) {
        slot = i == 16 ? msg8(CUR_SLOT) : slot_of(i);
        if (slot >= n)
            n = slot + 1;
    }
    return n;
}

/* The driver may number them higher than the stream's DPB size suggests. */
static u32 slot_count(void) { return slots_from(msg8(DPB_M1) + 1); }

/* Tile borders in blocks: col_at[i] is the first column of tile column i. */
static u32 col_at[21], row_at[23], tile_cols, tile_rows;

static u32 msg16(u32 n) { return msg8(n) | (msg8(n + 1) << 8); }

static int find_tiles(u32 cols, u32 rows)
{
    u32 pps = job.hevc[PPS_FLAGS / 4], i;

    tile_cols = (pps & PPS_TILES) ? msg8(TILE_COLS) + 1 : 1;
    tile_rows = (pps & PPS_TILES) ? msg8(TILE_ROWS) + 1 : 1;
    if (tile_cols > 20 || tile_rows > 22 || tile_cols > cols || tile_rows > rows)
        return 0;
    col_at[0] = row_at[0] = 0;
    for (i = 1; i < tile_cols; i++)
        col_at[i] = (pps & PPS_UNIFORM) ? i * cols / tile_cols
                                        : col_at[i - 1] + msg16(COL_WIDTH + 2 * (i - 1)) + 1;
    for (i = 1; i < tile_rows; i++)
        row_at[i] = (pps & PPS_UNIFORM) ? i * rows / tile_rows
                                        : row_at[i - 1] + msg16(ROW_HEIGHT + 2 * (i - 1)) + 1;
    if (col_at[tile_cols - 1] >= cols || row_at[tile_rows - 1] >= rows)
        return 0;
    col_at[tile_cols] = cols;
    row_at[tile_rows] = rows;
    return 1;
}

/* Sizes that follow from the picture and block size. */
struct geometry {
    u32 log2ctb, cols, rows, depth, stride, height, luma, frame, row, motion, all, scratch;
};

static void find_geometry(struct geometry *g)
{
    u32 w = job.width, c = msg8(MIN_CB) + msg8(DIFF_CB) + 3;

    g->log2ctb = c;
    g->cols = (w + (1u << c) - 1) >> c;
    g->rows = (job.height + (1u << c) - 1) >> c;
    g->stride = job.dpb_pitch;
    g->height = (job.height + 15) & ~15;
    /* 10-bit reference pictures take 12 bits per sample */
    g->depth = msg8(DEPTH_Y);
    g->luma = g->stride * g->height;
    if (g->depth)
        g->luma += g->luma >> 1;
    g->frame = g->luma + (g->luma >> 1);
    /* motion data of one row of blocks, of a picture, and of all pictures */
    g->row = MOTION_ROW(g->cols, c);
    g->motion = g->row * g->rows * (c == 6 ? 2 : 1);
    g->all = g->motion * slot_count();
}

/* Places, order counts and weights of the reference pictures. */
static void setup_references(const struct header *h, const struct geometry *g)
{
    u32 l, i, col;

    ref_table(REF_TABLE_OFFSETS, 0);
    for (i = 0; i < 17; i++)
        wr(VCN_REF_TABLE_DATA, i < slot_count() ? i * g->frame : 0);
    for (l = 0; l < 2; l++) {
        for (i = 0; i < list_len[l]; i++)
            wr(VCN_REF_LIST0 + l * 16 + i, slot_of(list[l][i]) | (is_long_term(list[l][i]) << 7));
    }
    ref_table(REF_TABLE_POCS, 0);
    for (l = 0; l < 2; l++) {
        if (l)
            wr(VCN_REF_TABLE_INDEX, 0x10);
        for (i = 0; i < list_len[l]; i++)
            wr(VCN_REF_TABLE_DATA, (u32)poc_of(list[l][i]));
    }
    ref_table(REF_TABLE_WEIGHTS, 0);
    for (l = 0; l < 2; l++) {
        if (l)
            wr(VCN_REF_TABLE_INDEX, 0x20);
        for (i = 0; i < list_len[l]; i++) {
            wr(VCN_REF_TABLE_DATA, weight[l][i][0]);
            wr(VCN_REF_TABLE_DATA, weight[l][i][1]);
        }
    }
    if (h->tmvp) { /* picture that lends its motion data */
        col = list[h->col_l1][h->col_ref];
        wr(VCN_COL_POC0, (u32)poc_of(col));
        wr(VCN_MOTION_READ_OFFSET, slot_of(col) * g->motion);
        wr(VCN_MOTION_READ_ROW, (g->row >> 3) - 1);
    }
}

/* No reference picture is shown after this one. */
static int only_past(void)
{
    u32 l, i;

    for (l = 0; l < 2; l++) {
        for (i = 0; i < list_len[l]; i++) {
            if (poc_of(list[l][i]) > (int)job.hevc[CUR_POC / 4])
                return 0;
        }
    }
    return 1;
}

/* How the memory clients pack samples of 8 or 10 bits. */
static void set_sample_size(u32 deep)
{
    wr(VCN_SAMPLE_FORMAT_3AA, deep ? 0x8320b : 0x300b);
    wr(VCN_SAMPLE_FORMAT_39F, deep ? 0x8320b : 0x300b);
    wr(VCN_SAMPLE_FORMAT_3AB, deep ? 0x380422 : 0x300422);
    table(VCN_SURFACE_SAMPLE_FORMAT, deep ? 0x83a0d : 0x380d);
}

#define HEVC_SCALING_BYTES 992

static void load_scaling_lists(void)
{
    wr(VCN_SCALING_DC0, job.hevc[SCALING_DC / 4]);
    wr(VCN_SCALING_DC1, job.hevc[SCALING_DC / 4 + 1]);
    wr(VCN_INPUT_FORMAT, 0x11);
    load_table(HEVC_SCALING_BYTES, 0x8011);
    (void)wait_clear(MDM_DMA_STATUS);
    wr(VCN_RESIDUAL_CTRL, RESIDUAL_TAKE_LISTS | CODEC_HEVC);
    wr(VCN_RESIDUAL_CTRL, CODEC_HEVC);
}

static void setup_picture(const struct geometry *g)
{
    u32 w = job.width, ht = job.height, c = g->log2ctb, cols = g->cols, rows = g->rows;
    u32 pps = job.hevc[PPS_FLAGS / 4], sps = job.hevc[SPS_FLAGS / 4];
    u32 cur = msg8(CUR_SLOT), log2qg = c - msg8(QP_DEPTH);
    u32 max_tb = msg8(MIN_TB) + msg8(DIFF_TB) + 2, i, x, y;
    u32 t = msg8(MIN_TB),
        n = c - 2 - t; /* log2 of the smallest transform blocks in a row of a CTB */

    wr(VCN_SAMPLE_FORMAT_3A9, 0x9023);
    setup_line_buffers(cols, c);
    set_sample_size(g->depth);
    wr(VCN_TILE_INDEX, 0x24);
    for (i = 0; i < tile_cols * tile_rows; i++) {
        x = i % tile_cols;
        y = i / tile_cols;
        wr(VCN_TILE_DATA, (row_at[y] * 0x1010000) | (col_at[x] * 0x101));
        /* Motion vectors of the last picture are also taken from the column to
         * the right of the tile, if there is one. */
        wr(VCN_TILE_DATA, ((row_at[y + 1] - 1) * 0x1010000) | (col_at[x + 1] - 1) |
                              ((x + 1 == tile_cols ? cols - 1 : col_at[x + 1]) << 8));
        if ((i & 3) == 3)
            wr(VCN_TILE_INDEX, 0x24 | (((i + 1) >> 2) << 24));
    }
    wr(VCN_INTER_PITCH, (g->height << 16) | g->stride);
    wr(VCN_RECON_LAYOUT,
       layout() | (g->depth ? LAYOUT_16_BIT : 0) | (msg8(NON_REF) ? LAYOUT_NOT_REFERENCE : 0));
    wr(VCN_SAMPLE_FORMAT_3A9, g->depth ? 0x480822 : 0x400822);
    wr(VCN_DPB_LUMA_OFFSET, cur * g->frame);
    wr(VCN_DPB_CHROMA_OFFSET, cur * g->frame + g->luma);
    wr(VCN_DPB_PITCH, (((g->stride >> 1) - 1) << 16) | (g->stride - 1));
    wr(VCN_INTRA_MODE, ((sps & SPS_SMOOTH) ? HEVC_INTRA_SMOOTHING : 0) | HEVC_INTRA_CTB(c) |
                           ((pps & PPS_CIP) ? INTRA_CONSTRAINED : 0));
    wr(VCN_RESIDUAL_SIZE, 0x20000000 | (ht << 16) | w);
    if (sps & SPS_SCALING)
        load_scaling_lists();
    wr(VCN_RESIDUAL_FORMAT,
       HEVC_RESIDUAL_DEPTH(g->depth) | ((sps & SPS_SCALING) ? HEVC_RESIDUAL_SCALING : 0));
    wr(VCN_MV_TILES, ((tile_cols * tile_rows * 8 + n) << 2) | (c - 4));
    wr(VCN_INTER_BLOCKS, ((((c - 4) << 6) | (n << 3)) << 24) + ((ht >> 2) << 16) + w);
    wr(VCN_INTER_SIZE, ((ht >> 3) << 16) | w);
    wr(VCN_HEVC_PPS, HEVC_PPS_LOG2_CTB(c) | ((pps & PPS_WPP) ? HEVC_PPS_WPP : 0) |
                         ((pps & PPS_BYPASS) ? HEVC_PPS_TRANSQUANT_BYPASS : 0) |
                         HEVC_PPS_LOG2_QG(log2qg - 2 - t) |
                         ((pps & PPS_CU_QP) ? HEVC_PPS_CU_QP_DELTA : 0) |
                         ((pps & PPS_TSKIP) ? HEVC_PPS_TRANSFORM_SKIP : 0) |
                         ((pps & PPS_SIGN) ? HEVC_PPS_SIGN_HIDING : 0));
    wr(VCN_PARSER_SIZE, (ht << 16) | w);
    wr(VCN_HEVC_SPS,
       0x100 | HEVC_SPS_DEPTH(g->depth) | HEVC_SPS_DEPTH_INTER(msg8(DEPTH_INTER) + 1) |
           HEVC_SPS_DEPTH_INTRA(msg8(DEPTH_INTRA) + 1) | ((sps & SPS_AMP) ? HEVC_SPS_AMP : 0) |
           ((sps & SPS_PCM) ? HEVC_SPS_PCM | HEVC_SPS_PCM_LUMA_BITS(msg8(PCM_Y)) |
                                  HEVC_SPS_PCM_CHROMA_BITS(msg8(PCM_C))
                            : 0));
    wr(VCN_HEVC_BLOCK_SIZES,
       HEVC_TBS_IN_CTB(2 * n) | HEVC_TBS_IN_ROW(n) | HEVC_MIN_TB(t) | HEVC_MAX_TB(max_tb - 2) |
           HEVC_MIN_CB(msg8(MIN_CB)) | HEVC_CTB(c - 3) |
           ((sps & SPS_PCM)
                ? HEVC_PCM_MIN(msg8(PCM_MIN)) | HEVC_PCM_MAX(msg8(PCM_MIN) + msg8(PCM_DIFF))
                : 0));
    set_filter_size(w >> 3, ht >> 2);
    wr(VCN_DEBLOCK_BLOCKS,
       DEBLOCK_LOG2_TBS(n) | DEBLOCK_LOG2_CTB(c - 4) | DEBLOCK_ROWS(rows) | DEBLOCK_COLS(cols));
    wr(VCN_CTX_WRITE_SIZE, 0xbff07ff);
    wr(VCN_CTX_READ_SIZE, 0xbff07ff);
    wr(VCN_MOTION_WRITE_OFFSET, cur * g->motion);
    wr(VCN_MOTION_WRITE_ROW, g->row - 1);
}

static void setup_slice(const struct header *h, const struct geometry *g)
{
    const u32 pps = job.hevc[PPS_FLAGS / 4], across_tiles = PPS_TILES | PPS_LF_TILES;
    u32 c = g->log2ctb, sps = job.hevc[SPS_FLAGS / 4], t = msg8(MIN_TB), n = c - 2 - t;
    u32 inter = h->type != SLICE_I, qp_cb = msg8(CB_QP), qp_cr = msg8(CR_QP), pred;

    if (!inter)
        list_len[0] = list_len[1] = 0;
    wr(VCN_HEVC_DEBLOCK,
       DEBLOCK_MIN_TB(t) | DEBLOCK_SAO(h->sao) | (h->lf_across ? DEBLOCK_ACROSS_SLICES : 0) |
           ((pps & across_tiles) == across_tiles ? DEBLOCK_ACROSS_TILES : 0) | DEBLOCK_TC(h->tc) |
           DEBLOCK_BETA(h->beta) | (h->no_deblock ? DEBLOCK_OFF : 0) |
           ((sps & SPS_PCM_NO_LF) ? DEBLOCK_NOT_PCM : 0) | DEBLOCK_CR_OFFSET(qp_cr) |
           DEBLOCK_CB_OFFSET(qp_cb));
    wr(VCN_HEVC_SLICE, HEVC_SLICE_FILTER_ACROSS(h->lf_across) | HEVC_SLICE_MERGE(h->merge) |
                           HEVC_SLICE_CABAC_INIT(h->cabac_flip) |
                           HEVC_SLICE_MVD_L1_ZERO(h->mvd_l1_zero) | HEVC_SLICE_SAO(h->sao) |
                           h->type | (inter ? HEVC_SLICE_L0(list_len[0] - 1) : 0) |
                           (list_len[1] ? HEVC_SLICE_L1(list_len[1] - 1) : 0));
    wr(VCN_HEVC_SLICE_QP, h->qp);
    wr(VCN_CTX_WRITE_OFFSET0, g->scratch + 0x6000);
    wr(VCN_CTX_READ_OFFSET0, g->scratch + 0x6000);
    wr(VCN_CTX_WRITE_OFFSET1, g->scratch);
    wr(VCN_CTX_READ_OFFSET1, g->scratch);
    if (inter)
        setup_references(h, g);
    wr(VCN_MV_SLICE_START, ((h->address / g->cols) << 17) | ((h->address % g->cols) << 9));
    wr(VCN_MV_COL_SOURCE, (inter ? 0u : 0x20u) | (h->tmvp && inter ? 0xcu : 0x1eu));
    wr(VCN_RESIDUAL_SLICE, ((1u << (2 * n + 8)) + (((qp_cb + h->cb) & 31) << 17)) |
                               (((qp_cr + h->cr) & 31) << 22) | (n << 4) | (h->type << 1));
    pred = (g->depth * 0x5000000) | HEVC_INTER_MERGE(h->merge) |
           HEVC_INTER_PARALLEL_MERGE(msg8(MERGE) + 2) | (h->type << 10) | h->denom;
    if (inter) {
        pred |= only_past() ? HEVC_INTER_ONLY_PAST : 0;
        if (h->tmvp)
            pred |= h->col_l1 ? HEVC_INTER_COL_L1 : HEVC_INTER_COL_L0;
    }
    wr(VCN_INTER_MODE, pred);
    wr(VCN_CUR_POC0, job.hevc[CUR_POC / 4]);
    wr(VCN_INTER_LISTS, (0x4000000u << g->depth) | INTER_L1(list_len[1]) | INTER_L0(list_len[0]) |
                            INTER_WEIGHTS(h->weighted));
    wr(VCN_UNKNOWN_4F6, 0x80u << g->depth);
}

/* A block: its place, its tile, and its number in decoding order. */
struct block {
    u32 x, y, col, row, at;
};

static void find_block(struct block *b, u32 address, u32 cols)
{
    b->x = address % cols;
    b->y = address / cols;
    for (b->col = 0; b->x >= col_at[b->col + 1]; b->col++)
        ;
    for (b->row = 0; b->y >= row_at[b->row + 1]; b->row++)
        ;
    b->at = row_at[b->row] * cols + col_at[b->col] * (row_at[b->row + 1] - row_at[b->row]) +
            (b->y - row_at[b->row]) * (col_at[b->col + 1] - col_at[b->col]) + b->x - col_at[b->col];
}

/* Go to the next block.  Returns 1 at the start of a row, 2 at the start of a
 * tile. */
static u32 next_block(struct block *b)
{
    b->at++;
    if (++b->x < col_at[b->col + 1])
        return 0;
    b->x = col_at[b->col];
    if (++b->y < row_at[b->row + 1])
        return 1;
    if (++b->col == tile_cols) {
        b->col = 0;
        b->row++;
    }
    b->x = col_at[b->col];
    b->y = row_at[b->row];
    return 2;
}

/* The port that starts a block names its neighbours in the same slice and
 * tile. */
static u32 block_port(const struct geometry *g, const struct block *b, u32 next_y, u32 start)
{
    u32 x0 = col_at[b->col], x1 = col_at[b->col + 1] - 1, y0 = row_at[b->row], width = x1 + 1 - x0;
    u32 x = b->x, y = b->y, old = b->at - start,
        port = PORT_START_BLOCK; /* old: blocks of the slice before this one */
    u32 numbers = g->log2ctb == 6 ? 2 : g->log2ctb == 5 ? 8 : 16;

    port |= BLOCK_NUMBER(old & (numbers - 1));
    port |= y == y0 ? BLOCK_TILE_TOP : 0;
    port |= y + 1 == row_at[b->row + 1] ? BLOCK_TILE_BOTTOM : 0;
    port |= next_y ? BLOCK_NEXT_BELOW : 0;
    port |= x == 0 ? BLOCK_PICTURE_LEFT : 0;
    port |= y == 0 ? BLOCK_PICTURE_TOP : 0;
    port |= x == x1 && x + 1 != g->cols ? BLOCK_BEFORE_TILE : 0;
    port |= x == x0 && x ? BLOCK_AFTER_TILE : 0;
    port |= x == x0 && y == y0 ? BLOCK_TILE_START : 0;
    port |= old == 0 ? BLOCK_SLICE_START : 0;
    if (x != x0 && old >= 1)
        port |= BLOCK_HAS_LEFT;
    if (y != y0 && old >= width)
        port |= BLOCK_HAS_ABOVE;
    if (y != y0 && x != x1 && old + 1 >= width)
        port |= BLOCK_HAS_ABOVE_RIGHT;
    if (y != y0 && x != x0 && old >= width + 1)
        port |= BLOCK_HAS_ABOVE_LEFT;
    return port;
}

/* Start the blocks of the slice segment.  Returns the number of the block
 * after it, 0 on failure. */
static u32 decode_blocks(const struct header *h, const struct geometry *g)
{
    u32 pps = job.hevc[PPS_FLAGS / 4], wpp = pps & PPS_WPP, last = g->cols * g->rows - 1, port, end,
        step;
    struct block b, next;

    find_block(&b, h->start, g->cols);
    step = b.at; /* first block of the slice */
    find_block(&b, h->address, g->cols);
    if (h->dependent && !(b.x == col_at[b.col] && b.y == row_at[b.row])) {
        /* contexts of the row above, or of the last segment */
        (void)vcpu_port(!(wpp && b.x == col_at[b.col]) ? PORT_CONTEXTS(LOAD_SEGMENT)
                        : g->cols > 1                  ? PORT_CONTEXTS(LOAD_ROW)
                                                       : PORT_CONTEXTS(NEW_CONTEXTS),
                        0);
    } else {
        (void)vcpu_port(PORT_CONTEXTS(NEW_CONTEXTS), 0);
        if (!h->dependent)
            (void)vcpu_port(PORT_SLICE_START(h->index), 0);
    }
    for (;;) {
        u32 kind = 0, start = step;

        next = b;
        if (b.at != last)
            kind = next_block(&next);
        if (!block_taken())
            return 0;
        (void)vcpu_port(PORT_NEXT_BLOCK_HEVC(b.x, b.y,
                                             b.at == last ? 0
                                             : kind       ? next.x
                                                          : b.x + 1),
                        0);
        port = block_port(g, &b, next.y, start);
        if (b.at == last) {
            vcpu_select(port); /* nothing follows: no need to wait */
            return b.at + 1;
        }
        if (!block_taken())
            return 0;
        end = vcpu_port(port, 0);
        if (wpp && b.x == col_at[b.col] + 1)
            (void)vcpu_port(PORT_CONTEXTS(SAVE_ROW), 0);
        if (end) {
            if (pps & PPS_DEPENDENT)
                (void)vcpu_port(PORT_CONTEXTS(SAVE_SEGMENT), 0);
            return b.at + 1;
        }
        if (kind == 2 || (wpp && kind)) {
            (void)vcpu_port(PORT_DATA_END, 0);
            (void)vcpu_port(PORT_CABAC_START, 0);
            /* a single column has no block above right to take them from */
            (void)vcpu_port(kind == 2 || g->cols == 1 ? PORT_CONTEXTS(NEW_CONTEXTS)
                                                      : PORT_CONTEXTS(LOAD_ROW),
                            0);
        }
        b = next;
    }
}

static int slice_done(void)
{
    if (!wait_set(VCN_EVENT_STATUS, EVENT_SLICE_DONE))
        return 0;
    wr(VCN_EVENT_ACK, EVENT_SLICE_DONE);
    return units_idle() && memory_idle();
}

static int decode_slices(const struct geometry *g)
{
    struct header h = { 0 };
    struct block b;
    u32 at = 0, blocks = g->cols * g->rows, n, skipped = 0;
    int kind;

    h.index = 0;
    while (at < blocks) {
        if (!wait_set(VCN_READER_STATUS, READER_READY))
            return 0;
        for (n = 0; !vcpu_port(PORT_NAL_READY, 0); n++) {
            if (n > 2000)
                return 0;
        }
        kind = read_header(&h, blocks);
        if (kind == SKIP && ++skipped < 64)
            continue;
        if (kind != 1 || h.address >= blocks)
            return 0;
        find_block(&b, h.address, g->cols);
        if (b.at != at)
            return 0;
        (void)vcpu_port(PORT_CABAC_START, 0);
        ctx_wr(ixVCN_UNKNOWN(0xff), 0);
        if (at == 0)
            setup_picture(g);
        else
            wr(VCN_SAMPLE_FORMAT_3A9, g->depth ? 0x480822 : 0x400822);
        if (!h.dependent) {
            if (at && !slice_done())
                return 0;
            setup_slice(&h, g);
        }
        ctx_wr(ixVCN_UNKNOWN(0xff), 0x998877);
        wr(VCN_DEBLOCK_MODE, 0);
        at = decode_blocks(&h, g);
        if (!at)
            return 0;
    }
    (void)vcpu_port(PORT_SLICE_END, 0);
    return slice_done();
}

/* 8 bit, or 10 bit written as P010. */
static int depth_supported(void)
{
    u32 deep = msg8(DEPTH_Y) != 0;

    return msg8(DEPTH_Y) == deep * 2 && msg8(DEPTH_C) == deep * 2 && msg8(P010) == deep &&
           msg8(MSB_ALIGNED) == deep && !msg8(TO_8_BIT) && !msg8(TO_8_BIT + 1);
}

int hevc_decode(void)
{
    u32 pps = job.hevc[PPS_FLAGS / 4];
    u32 min_cb = msg8(MIN_CB), min_tb = msg8(MIN_TB),
        scratch = 0x6000 + 2 * (((job.height + 255) >> 8) * 4096 + 1024);
    struct geometry g;
    int ok = 0;

    if (job.width > 8192 || job.height > 4352 || job.width < 8 || job.height < 8 ||
        job.dpb_pitch > 16384 || min_cb + msg8(DIFF_CB) > 3 || min_tb > min_cb ||
        min_tb + msg8(DIFF_TB) > 3 || msg8(QP_DEPTH) > msg8(DIFF_CB) || msg8(EXTRA_BITS) > 7 ||
        msg8(LOG2_POC) > 12 || msg8(CUR_SLOT) > 16)
        return 0;
    find_geometry(&g);
    /* At the end, behind the motion data of all pictures.  It is for the borders
     * of tile columns.  Vulkan drivers may leave less room than all of it takes;
     * the range check keeps the engine inside then. */
    g.scratch = job.ctx_size > scratch ? (job.ctx_size - scratch) & ~0xff : 0;
    if (g.stride < job.width || !layout_supported(0) || msg8(CHROMA) != 1 || !depth_supported() ||
        g.log2ctb < 4 || g.log2ctb > 6 || g.cols > 256 || g.rows > 256 ||
        (job.width & ((8u << min_cb) - 1)) || (job.height & ((8u << min_cb) - 1)) ||
        (pps & (PPS_TILES | PPS_WPP)) == (PPS_TILES | PPS_WPP) || !find_tiles(g.cols, g.rows) ||
        slot_count() > 17 || slots_from(1) * g.frame > job.dpb_size)
        return 0;
    begin_picture(g.depth);
    if (wait_set(VCN_READER_STATUS, READER_READY))
        ok = decode_slices(&g);
    if (g.depth) { /* the other codecs expect 8 bit */
        set_sample_size(0);
        wr(VCN_SAMPLE_FORMAT_3A9, 0x400822);
    }
    wr(VCN_BUFFER_CTRL, 2);
    end_picture();
    return ok;
}
