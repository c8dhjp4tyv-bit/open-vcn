// SPDX-License-Identifier: GPL-2.0-only
/* HEVC: Main and Main 10 profile.  We parse the slice header and
 * start every coding tree block. */
#include "engine.h"

/* Byte offsets in rvcn_dec_message_hevc_t. */
enum { SPS_FLAGS = 0, PPS_FLAGS = 4, CHROMA = 8, DEPTH_Y = 9, DEPTH_C = 10, LOG2_POC = 11, DPB_M1 = 12,
       MIN_CB = 13, DIFF_CB = 14, MIN_TB = 15, DIFF_TB = 16, DEPTH_INTER = 17, DEPTH_INTRA = 18, PCM_Y = 19, PCM_C = 20, PCM_MIN = 21, PCM_DIFF = 22,
       EXTRA_BITS = 23, NUM_RPS = 24, NUM_LT = 25, CB_QP = 28, CR_QP = 29, BETA = 30, TC = 31, QP_DEPTH = 32,
       L0 = 26, L1 = 27, TILE_COLS = 33, TILE_ROWS = 34, MERGE = 35, COL_WIDTH = 36, ROW_HEIGHT = 74, INIT_QP = 116, CUR_SLOT = 118, CUR_POC = 120, REF_SLOT = 124, REF_POC = 140,
       BEFORE = 204, AFTER = 212, LT_CURR = 220, SCALING_DC = 228, NON_REF = 237, P010 = 238, MSB_ALIGNED = 239, TO_8_BIT = 240, RPS_BITS = 276 };
enum { SPS_SCALING = 1, SPS_AMP = 2, SPS_SAO = 4, SPS_PCM = 8, SPS_PCM_NO_LF = 0x10, SPS_LONG_TERM = 0x20, SPS_TMVP = 0x40, SPS_SMOOTH = 0x80 };
enum { PPS_DEPENDENT = 1, PPS_OUTPUT = 2, PPS_SIGN = 4, PPS_CABAC_INIT = 8, PPS_CIP = 0x10, PPS_TSKIP = 0x20, PPS_CU_QP = 0x40,
       PPS_CHROMA_QP = 0x80, PPS_WP = 0x100, PPS_WB = 0x200, PPS_BYPASS = 0x400, PPS_TILES = 0x800, PPS_WPP = 0x1000, PPS_UNIFORM = 0x2000, PPS_LF_TILES = 0x4000, PPS_LF_SLICES = 0x8000,
       PPS_DB_OVERRIDE = 0x10000, PPS_DB_OFF = 0x20000, PPS_LIST_MOD = 0x40000, PPS_EXTENSION = 0x80000 };

#define PORT_SLICE_END 0xeu

enum { SLICE_B = 0, SLICE_P = 1, SLICE_I = 2 };

#define MOTION_ROW(cols, c) (((cols) * ((c) == 6u ? 128u : (c) == 5u ? 64u : 16u) + 255u) & ~255u)

static u32 msg8(u32 n) { return (job.hevc[n >> 2] >> ((n & 3u) << 3)) & 255u; }
static u32 bits_for(u32 n) { u32 b = 0; while ((1u << b) < n) b++; return b; }

/* A buffer: tag and start in one register, number of lines in another. */
static u32 lines(u32 n) { return (n << 4) | 6u; }

static void buffer(u32 r, u32 limit_r, u32 tag, u32 start, u32 count)
{
    wr(r, (tag << 24) | start);
    wr(limit_r, lines(count));
}

static void indexed_buffer(u32 index, u32 limit_index, u32 tag, u32 start, u32 count)
{
    wr(0x33cu, index);
    wr(0x33du, (tag << 24) | start);
    wr(0x33cu, limit_index);
    wr(0x33du, lines(count));
}

/* Most buffers hold one line of the picture, so their place depends on the
 * width. */
static void setup_line_buffers(u32 cols, u32 log2ctb)
{
    u32 k = 1u << (log2ctb - 4u), w = cols << log2ctb, real = job.width, at;
    /* above 4096 two buffers double and the last ones are not used */
    u32 wide = real > 4096u, big = wide || job.height > 4096u, line = wide ? 0x2800u : real + real / 4u;
    u32 t = msg8(MIN_TB), units = w / 2u >> t;       /* one entry per smallest transform block */

    wr(0x33fu, 2);
    wr(0x30du, 0x830000u);
    wr(0x319u, 0x400u);
    wr(0x30eu, 0x810100u);
    wr(0x31au, 0x401u);
    wr(0x304u, 0x2000180u);
    wr(0x310u, 0x6007u);
    buffer(0x309, 0x315, 0x10, 0x10780, 0x200);
    buffer(0x30a, 0x316, 0x08, 0x10b80, 0x80);
    buffer(0x30b, 0x317, 0x08, 0x10c80, 0x80);
    at = 0xd80u;
    buffer(0x307, 0x313, k, at, w / 8u);
    buffer(0x32c, 0x330, 0x10, 0x10000, 0x200);
    buffer(0x32d, 0x331, 0x10, 0x10400, 0x100);
    buffer(0x2ef, 0x2ff, 0x14, 0, 0x320);
    buffer(0x2f0, 0x300, 0x14, 0x320, 0x1e0);
    at += w / 8u;
    buffer(0x306, 0x312, k, at, w / 8u);
    at += w / 8u;
    wr(0x308u, ((w << 17) * (4u / k)) | at);
    wr(0x314u, lines(cols));
    at += cols;
    buffer(0x305, 0x311, 0x3e, at, 0x7c);
    wr(0x31cu, k >> t << 26);
    wr(0x324u, lines(units));
    buffer(0x31d, 0x325, 0x01, 0x800000u | (units), 0x300);
    buffer(0x31e, 0x326, k == 4u ? 0x20 : 0x40, units + 0x300u, 0x80);
    buffer(0x31f, 0x327, k == 4u ? 0x20 : 0x40, units + 0x380u, 0x80);
    buffer(0x320, 0x328, 0x02, units + 0x400u, 0x1b8);
    buffer(0x2e4, 0x2f4, wide ? 0x14 : 0x0a, 0x500, line);
    {
        u32 end = 0x500u + line;
        buffer(0x2e5, 0x2f5, 0x24, end, 0x90);
        buffer(0x2e6, 0x2f6, 0x24, end + 0x90u, 0x90);
        buffer(0x2e7, 0x2f7, 0x22, end + 0x120u, 0x44);
        buffer(0x2e8, 0x2f8, 0x22, end + 0x164u, 0x44);
        buffer(0x2e9, 0x2f9, job.height > 4096u ? 0x04 : 0x02, end + 0x1a8u, big ? 0x800 : 0x400);
        wr(0x33fu, big ? 0x20002u : 2u);
        wr(0x489u, 0x14131210u);        /* order of the buffers ? */
        wr(0x48au, 0x11310030u);
        wr(0x48bu, 0x00161715u);
        wr(0x4c7u, 0x3130u);
        wr(0x423u, 0x10u);
        wr(0x50eu, 0x2120u);
        wr(0x50fu, 0x242322u);
        if (!big) {
            buffer(0x2f1, 0x301, 0x10, end + 0x5a8u, 0x360);
            buffer(0x2f2, 0x302, 0x10, end + 0x908u, 0x260);
            buffer(0x2f3, 0x303, 0x10, end + 0xb68u, 0x300);
            indexed_buffer(0x26, 0x32, 0x0e, 0x600, 0xe00);
            buffer(0x30c, 0x318, 0x0e, at + 0x7cu, 0xe00);
            indexed_buffer(0x11, 0x19, 0x06, units + 0x5b8u, 0x600);
            indexed_buffer(0x25, 0x31, 0x06, 0x1400, 0x600);
            indexed_buffer(0x27, 0x33, 0x08, 0x11a00, 0x50);
            indexed_buffer(0x24, 0x30, 0x0a, 0x1aa0, 0x140);
            indexed_buffer(0x10, 0x18, 0x0a, units + 0xbb8u, 0xa0);
            indexed_buffer(0x12, 0x1a, 0x10, units + 0xc58u, 0x3c0);
        }
    }
}

static void begin_picture(u32 deep)
{
    static const u32 ctx_users[] = { 0x5f5, 0x5f3, 0x5f1, 0x5ef };
    u32 i;

    begin_common(0xcu, 0x1fd8aa0u);
    setup_surfaces();
    for (i = 0; i < 4u; i++)
        set_base(ctx_users[i], job.ctx.lo, job.ctx.hi);
    wr(0x360u, 0x7bu);
    wr(0x380u, 0);
    wr(0x5a1u, 0x1000000u);             /* event: slice done */
    wr(0x402u, 0xff400cu);
    if (deep) {                         /* 16-bit target */
        wr(R_LAYOUT, layout() | 0xc000000u);
        wr(0x351u, 0x10800f0u);
    }
    enable_picture_units(0xcu, 0xcu, deep ? 0x5000000cu : 0xcu);
    wr(0x435u, 0x3fu);
    wr(R_JOB_DONE, 0);
    clocks_ready();
    start_reader();
}

struct header { u32 address, dependent, start, index, type, qp, sao, lf_across, cb, cr, tmvp, mvd_l1_zero, col_l1, col_ref, weighted, denom, merge, cabac_flip, no_deblock, beta, tc; };

/* Reference picture lists: indices into the picture table of the message. */
static volatile u32 list[2][16];
static volatile u32 list_len[2];
static volatile u32 weight[2][16][2];

static int sign8(u32 v) { return (int)(v << 24) >> 24; }
static u32 pack9(u32 y, u32 cb, u32 cr) { return (y & 0x1ffu) | ((cb & 0x1ffu) << 9) | ((cr & 0x1ffu) << 18); }

/* RefPicListTemp0 and 1 (8.3.4): the three sets, repeated until full. */
static u32 candidates(u32 l, volatile u32 *out)
{
    u32 n = 0, k, i, from;

    for (k = 0; k < 3u; k++) {
        from = k == 2u ? LT_CURR : k == l ? BEFORE : AFTER;
        for (i = 0; i < 8u && n < 16u; i++) {
            if (msg8(from + i) < 16u)
                out[n++] = msg8(from + i);
        }
    }
    return n;
}

static int build_lists(u32 lists, u32 modification)
{
    static volatile u32 temp[2][16];
    u32 l, i, k, total = 0;

    for (l = 0; l < lists; l++) {
        total = candidates(l, temp[l]);
        if (!total)
            return 0;
        for (i = 0, k = 0; i < 16u; i++) {
            list[l][i] = temp[l][k];
            if (++k == total)
                k = 0;
        }
        if (modification && total > 1u && u(1)) {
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
    u32 ld = ue() & 7u, cd = (ld + se()) & 7u, l, i, luma, chroma;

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
            if ((luma >> i) & 1u) {
                wy += se();
                oy = se();
            }
            if ((chroma >> i) & 1u) {
                for (k = 0; k < 2u; k++) {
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
    u32 lists = h->type == SLICE_B ? 2u : 1u, l, i;

    list_len[0] = msg8(L0) + 1u;
    list_len[1] = msg8(L1) + 1u;
    if (u(1)) {
        list_len[0] = ue() + 1u;
        if (lists == 2u)
            list_len[1] = ue() + 1u;
    }
    if (list_len[0] > 15u || list_len[1] > 15u)
        return 0;
    if (!build_lists(lists, pps & PPS_LIST_MOD))
        return 0;
    if (lists == 1u)
        list_len[1] = 0;
    if (lists == 2u)
        h->mvd_l1_zero = u(1);
    if (pps & PPS_CABAC_INIT)
        h->cabac_flip = u(1);
    if (h->tmvp) {
        if (lists == 2u)
            h->col_l1 = !u(1);
        if (list_len[h->col_l1] > 1u)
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
    h->weighted = (pps & (lists == 2u ? PPS_WB : PPS_WP)) != 0u;
    if (h->weighted)
        h->denom = read_weights(lists);
    h->merge = 5u - ue();
    return h->merge >= 1u && h->merge <= 5u;
}

/* Long-term pictures of the slice header.  The driver has resolved them. */
static void skip_long_term(void)
{
    u32 from_sps = msg8(NUM_LT) ? ue() : 0u, n = from_sps + ue(), i;

    for (i = 0; i < n && i < 33u; i++) {
        if (i < from_sps) {
            if (msg8(NUM_LT) > 1u)
                (void)u(bits_for(msg8(NUM_LT)));
        } else {
            (void)u(msg8(LOG2_POC) + 4u);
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
        if (n > 440u)
            return 0;
        if (n) {
            k = ue() + 1u;
            if (k > 32u)
                return 0;
            for (; n; n--) {
                if (k > 16u)
                    (void)u(k - 16u);
                (void)u(k > 16u ? 16u : k);
            }
        }
    }
    if (job.hevc[PPS_FLAGS / 4] & PPS_EXTENSION) {
        n = ue();
        if (n > 256u)
            return 0;
        while (n--)
            (void)u(8);
    }
    (void)u(1);
    return 1;
}

#define SKIP 2

/* slice_segment_header(); 0 if it needs something we lack. */
static int read_header(struct header *h, u32 blocks)
{
    u32 pps = job.hevc[PPS_FLAGS / 4], sps = job.hevc[SPS_FLAGS / 4], nal, n, k, sao_y = 0, sao_c = 0;

    (void)u(1);
    nal = u(6);
    if (nal > 31u)                      /* no slice */
        return SKIP;
    (void)u(6);
    (void)u(3);
    h->address = h->dependent = 0;
    n = u(1);
    if (nal >= 16u && nal <= 23u)
        (void)u(1);
    (void)ue();
    if (!n) {
        if (blocks < 2u)
            return 0;
        if (pps & PPS_DEPENDENT)
            h->dependent = u(1);
        h->address = u(bits_for(blocks));
        if (!h->address)
            return 0;
    }
    if (h->dependent)
        return skip_entry_points(pps);
    if (h->address) {
        (void)vcpu_port(PORT_SLICE_END, 0);
        h->index++;
    }
    h->start = h->address;
    h->tmvp = h->mvd_l1_zero = h->col_l1 = h->col_ref = h->weighted = h->denom = 0;
    h->cb = h->cr = h->cabac_flip = 0;
    h->merge = 5;
    if (msg8(EXTRA_BITS))
        (void)u(msg8(EXTRA_BITS));
    h->type = ue();
    if (h->type > SLICE_I)
        return 0;
    if (pps & PPS_OUTPUT)
        (void)u(1);
    if (nal != 19u && nal != 20u) {
        (void)u(msg8(LOG2_POC) + 4u);
        if (!u(1)) {
            n = job.hevc[RPS_BITS / 4];
            if (n == 0u || n > 1024u)
                return 0;
            for (; n; n -= k) {
                k = n > 16u ? 16u : n;
                (void)u(k);
            }
        } else if (msg8(NUM_RPS) > 1u) {
            (void)u(bits_for(msg8(NUM_RPS)));
        }
        if (sps & SPS_LONG_TERM)
            skip_long_term();
        if (sps & SPS_TMVP)
            h->tmvp = u(1);
    }
    if (sps & SPS_SAO) {
        sao_y = u(1);
        sao_c = u(1);
    }
    h->sao = sao_y | (sao_c << 1);
    if (h->type != SLICE_I && !read_inter(h, pps))
        return 0;
    h->qp = 26u + (u32)sign8(msg8(INIT_QP)) + se();
    if ((int)h->qp > 51 || (int)h->qp < -6 * (int)msg8(DEPTH_Y))
        return 0;
    if (pps & PPS_CHROMA_QP) {
        h->cb = se();
        h->cr = se();
    }
    h->no_deblock = (pps & PPS_DB_OFF) != 0u;
    h->beta = msg8(BETA);
    h->tc = msg8(TC);
    if ((pps & PPS_DB_OVERRIDE) && u(1)) {
        h->no_deblock = u(1);
        if (!h->no_deblock) {
            h->beta = se();
            h->tc = se();
        }
    }
    h->lf_across = (pps & PPS_LF_SLICES) != 0u;
    if ((pps & PPS_LF_SLICES) && (h->sao || !h->no_deblock))
        h->lf_across = u(1);
    return skip_entry_points(pps);
}

/* Indexed table of the prediction unit. */
static void pred_table(u32 which, u32 index)
{
    wr(0x4cdu, which);
    wr(0x4ceu, index);
}

static int poc_of(u32 ref) { return (int)job.hevc[REF_POC / 4 + ref]; }

/* 0x7f: the driver does not know the picture, as after a jump in the stream. */
static u32 slot_of(u32 ref)
{
    u32 slot = msg8(REF_SLOT + ref) & 0x7fu;

    return slot == 0x7fu ? msg8(CUR_SLOT) : slot;
}

static u32 is_long_term(u32 ref)
{
    u32 i;

    for (i = 0; i < 8u; i++) {
        if (msg8(LT_CURR + i) == ref)
            return 1;
    }
    return 0;
}

/* Picture slots: at least n, or as many as the message names. */
static u32 slots_from(u32 n)
{
    u32 i, slot;

    for (i = 0; i < 17u; i++) {
        slot = i == 16u ? msg8(CUR_SLOT) : slot_of(i);
        if (slot >= n)
            n = slot + 1u;
    }
    return n;
}

/* The driver may number them higher than the stream's DPB size suggests. */
static u32 slot_count(void) { return slots_from(msg8(DPB_M1) + 1u); }

/* Tile borders in blocks: col_at[i] is the first column of tile column i. */
static volatile u32 col_at[21], row_at[23], tile_cols, tile_rows;

static u32 msg16(u32 n) { return msg8(n) | (msg8(n + 1u) << 8); }

static int find_tiles(u32 cols, u32 rows)
{
    u32 pps = job.hevc[PPS_FLAGS / 4], i;

    tile_cols = (pps & PPS_TILES) ? msg8(TILE_COLS) + 1u : 1u;
    tile_rows = (pps & PPS_TILES) ? msg8(TILE_ROWS) + 1u : 1u;
    if (tile_cols > 20u || tile_rows > 22u || tile_cols > cols || tile_rows > rows)
        return 0;
    col_at[0] = row_at[0] = 0;
    for (i = 1; i < tile_cols; i++)
        col_at[i] = (pps & PPS_UNIFORM) ? i * cols / tile_cols : col_at[i - 1u] + msg16(COL_WIDTH + 2u * (i - 1u)) + 1u;
    for (i = 1; i < tile_rows; i++)
        row_at[i] = (pps & PPS_UNIFORM) ? i * rows / tile_rows : row_at[i - 1u] + msg16(ROW_HEIGHT + 2u * (i - 1u)) + 1u;
    if (col_at[tile_cols - 1u] >= cols || row_at[tile_rows - 1u] >= rows)
        return 0;
    col_at[tile_cols] = cols;
    row_at[tile_rows] = rows;
    return 1;
}

/* Sizes that follow from the picture and block size. */
struct geometry { u32 log2ctb, cols, rows, depth, stride, height, luma, frame, row, motion, all, scratch; };

static void find_geometry(struct geometry *g)
{
    u32 w = job.width, c = msg8(MIN_CB) + msg8(DIFF_CB) + 3u;

    g->log2ctb = c;
    g->cols = (w + (1u << c) - 1u) >> c;
    g->rows = (job.height + (1u << c) - 1u) >> c;
    g->stride = job.dpb_pitch;
    g->height = (job.height + 15u) & ~15u;
    /* 10-bit reference pictures take 12 bits per sample */
    g->depth = msg8(DEPTH_Y);
    g->luma = g->stride * g->height;
    if (g->depth)
        g->luma += g->luma >> 1;
    g->frame = g->luma + (g->luma >> 1);
    /* motion data of one row of blocks, of a picture, and of all pictures */
    g->row = MOTION_ROW(g->cols, c);
    g->motion = g->row * g->rows * (c == 6u ? 2u : 1u);
    g->all = g->motion * slot_count();
}

/* Places, order counts and weights of the reference pictures. */
static void setup_references(const struct header *h, const struct geometry *g)
{
    u32 l, i, col;

    pred_table(0x45, 0);
    for (i = 0; i < 17u; i++)
        wr(0x4cfu, i < slot_count() ? i * g->frame : 0u);
    for (l = 0; l < 2u; l++) {
        for (i = 0; i < list_len[l]; i++)
            wr(0x4d5u + l * 16u + i, slot_of(list[l][i]) | (is_long_term(list[l][i]) << 7));
    }
    pred_table(0x43, 0);
    for (l = 0; l < 2u; l++) {
        if (l)
            wr(0x4ceu, 0x10);
        for (i = 0; i < list_len[l]; i++)
            wr(0x4cfu, (u32)poc_of(list[l][i]));
    }
    pred_table(0x41, 0);
    for (l = 0; l < 2u; l++) {
        if (l)
            wr(0x4ceu, 0x20);
        for (i = 0; i < list_len[l]; i++) {
            wr(0x4cfu, weight[l][i][0]);
            wr(0x4cfu, weight[l][i][1]);
        }
    }
    if (h->tmvp) {                      /* picture that lends its motion data */
        col = list[h->col_l1][h->col_ref];
        wr(0x4d2u, (u32)poc_of(col));
        wr(0x363u, slot_of(col) * g->motion);
        wr(0x364u, (g->row >> 3) - 1u);
    }
}

/* No reference picture is shown after this one. */
static int only_past(void)
{
    u32 l, i;

    for (l = 0; l < 2u; l++) {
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
    wr(0x3aau, deep ? 0x8320bu : 0x300bu);
    wr(0x39fu, deep ? 0x8320bu : 0x300bu);
    wr(0x3abu, deep ? 0x380422u : 0x300422u);
    table(7, deep ? 0x83a0du : 0x380du);
}

static void load_scaling_lists(void)
{
    wr(0x48cu, job.hevc[SCALING_DC / 4]);
    wr(0x48fu, job.hevc[SCALING_DC / 4 + 1]);
    wr(0x3a6u, 0x11u);
    wr(0x5c0u, 0x40000000u);
    wr(0x5c0u, 0x01007b01u);            /* 992 bytes */
    wr(0x5c0u, 0x8011u);
    (void)wait_clear(0x5c1u);
    wr(0x482u, 0x20cu);
    wr(0x482u, 0xcu);
}

static void setup_picture(const struct geometry *g)
{
    u32 w = job.width, ht = job.height, c = g->log2ctb, cols = g->cols, rows = g->rows;
    u32 pps = job.hevc[PPS_FLAGS / 4], sps = job.hevc[SPS_FLAGS / 4];
    u32 cur = msg8(CUR_SLOT), log2qg = c - msg8(QP_DEPTH);
    u32 max_tb = msg8(MIN_TB) + msg8(DIFF_TB) + 2u, i, x, y;
    u32 t = msg8(MIN_TB), n = c - 2u - t;    /* log2 of the smallest transform blocks in a row of a CTB */

    wr(0x3a9u, 0x9023u);
    setup_line_buffers(cols, c);
    set_sample_size(g->depth);
    wr(0x336u, 0x24u);
    for (i = 0; i < tile_cols * tile_rows; i++) {
        x = i % tile_cols;
        y = i / tile_cols;
        wr(0x337u, (row_at[y] * 0x1010000u) | (col_at[x] * 0x101u));
        /* Motion vectors of the last picture are also taken from the column to
         * the right of the tile, if there is one. */
        wr(0x337u, ((row_at[y + 1u] - 1u) * 0x1010000u) | (col_at[x + 1u] - 1u) | ((x + 1u == tile_cols ? cols - 1u : col_at[x + 1u]) << 8));
        if ((i & 3u) == 3u)
            wr(0x336u, 0x24u | (((i + 1u) >> 2) << 24));
    }
    wr(0x4c6u, (g->height << 16) | g->stride);
    wr(R_LAYOUT, layout() | (g->depth ? 0xc000000u : 0u) | (msg8(NON_REF) ? 0x1000000u : 0u));
    wr(0x3a9u, g->depth ? 0x480822u : 0x400822u);
    wr(0x35eu, cur * g->frame);
    wr(0x35fu, cur * g->frame + g->luma);
    wr(0x362u, (((g->stride >> 1) - 1u) << 16) | (g->stride - 1u));
    wr(0x487u, ((sps & SPS_SMOOTH) ? 0x100u : 0u) | (2u << c) | ((pps & PPS_CIP) ? 1u : 0u));
    wr(0x486u, 0x20000000u | (ht << 16) | w);
    if (sps & SPS_SCALING)
        load_scaling_lists();
    wr(0x485u, (g->depth * 0x11u) | ((sps & SPS_SCALING) ? 0x100u : 0u));
    wr(0x511u, ((tile_cols * tile_rows * 8u + n) << 2) | (c - 4u));
    wr(0x4cbu, ((((c - 4u) << 6) | (n << 3)) << 24) + ((ht >> 2) << 16) + w);
    wr(0x4c8u, ((ht >> 3) << 16) | w);
    wr(0x420u, (c << 21) | ((pps & PPS_WPP) ? 0x20000u : 0u) | ((pps & PPS_BYPASS) ? 0x10000u : 0u) | ((log2qg - 2u - t) << 3) | ((pps & PPS_CU_QP) ? 4u : 0u) |
               ((pps & PPS_TSKIP) ? 2u : 0u) | ((pps & PPS_SIGN) ? 1u : 0u));
    wr(0x41du, (ht << 16) | w);
    wr(0x41eu, 0x100u | (g->depth * 0x11u) | ((msg8(DEPTH_INTER) + 1u) << 23) | ((msg8(DEPTH_INTRA) + 1u) << 20) | ((sps & SPS_AMP) ? 0x80000u : 0u) |
               ((sps & SPS_PCM) ? 0x400u | (msg8(PCM_Y) << 11) | (msg8(PCM_C) << 15) : 0u));
    wr(0x41fu, (0x10000u << (2u * n - 1u)) | (n << 12) | (t << 6) | ((max_tb - 2u) << 4) | (msg8(MIN_CB) << 2) | (c - 3u) |
               ((sps & SPS_PCM) ? (msg8(PCM_MIN) << 10) | ((msg8(PCM_MIN) + msg8(PCM_DIFF)) << 8) : 0u));
    set_filter_size(w >> 3, ht >> 2);
    wr(0x549u, ((n << 24) | ((c - 4u) << 22)) | ((rows - 1u) << 12) | ((cols - 1u) << 4));
    wr(0x3a5u, 0xbff07ffu);
    wr(0x3a2u, 0xbff07ffu);
    wr(0x38fu, cur * g->motion);
    wr(0x390u, g->row - 1u);
}

static void setup_slice(const struct header *h, const struct geometry *g)
{
    u32 c = g->log2ctb, sps = job.hevc[SPS_FLAGS / 4], t = msg8(MIN_TB), n = c - 2u - t;
    u32 inter = h->type != SLICE_I, qp_cb = msg8(CB_QP), qp_cr = msg8(CR_QP), pred;

    if (!inter)
        list_len[0] = list_len[1] = 0;
    wr(0x550u, (t << 21) | (h->sao << 24) | (h->lf_across << 20) | ((job.hevc[PPS_FLAGS / 4] & (PPS_TILES | PPS_LF_TILES)) == (PPS_TILES | PPS_LF_TILES) ? 0x80000u : 0u) |
               ((h->tc & 15u) << 14) | ((h->beta & 15u) << 10) |
               (h->no_deblock << 18) | ((sps & SPS_PCM_NO_LF) ? 0x800000u : 0u) | ((qp_cr & 31u) << 5) | (qp_cb & 31u));
    wr(0x421u, (h->lf_across << 17) | (h->merge << 14) | (h->cabac_flip << 13) | (h->mvd_l1_zero << 12) | (h->sao << 2) | h->type |
               (inter ? (list_len[0] - 1u) << 4 : 0u) | (list_len[1] ? (list_len[1] - 1u) << 8 : 0u));
    wr(0x422u, h->qp);
    wr(0x3a3u, g->scratch + 0x6000u);
    wr(0x3a0u, g->scratch + 0x6000u);
    wr(0x3a4u, g->scratch);
    wr(0x3a1u, g->scratch);
    if (inter)
        setup_references(h, g);
    wr(0x510u, ((h->address / g->cols) << 17) | ((h->address % g->cols) << 9));
    wr(0x514u, (inter ? 0u : 0x20u) | (h->tmvp && inter ? 0xcu : 0x1eu));
    wr(0x488u, ((1u << (2u * n + 8u)) + (((qp_cb + h->cb) & 31u) << 17)) | (((qp_cr + h->cr) & 31u) << 22) |
               (n << 4) | (h->type << 1));
    pred = (g->depth * 0x5000000u) | (h->merge << 21) | ((msg8(MERGE) + 2u) << 15) | (h->type << 10) | h->denom;
    if (inter) {
        pred |= only_past() ? 0x4000u : 0u;
        if (h->tmvp)
            pred |= h->col_l1 ? 0x1000u : 0x3000u;
    }
    wr(0x4cau, pred);
    wr(0x4d0u, job.hevc[CUR_POC / 4]);
    wr(0x4c9u, (0x4000000u << g->depth) | (list_len[1] << 8) | (list_len[0] << 2) | h->weighted);
    wr(0x4f6u, 0x80u << g->depth);
}

/* The parser and the picture units take the next block when the registers
 * with the state of the last one are 0. */
static int block_taken(void)
{
    u32 n;

    for (n = 0; n < 200000u; n++) {
        if (!(rd(0x409u) | rd(0x481u) | rd(0x4c1u) | rd(0x501u)))
            return 1;
    }
    return 0;
}

/* A block: its place, its tile, and its number in decoding order. */
struct block { u32 x, y, col, row, at; };

static void find_block(struct block *b, u32 address, u32 cols)
{
    b->x = address % cols;
    b->y = address / cols;
    for (b->col = 0; b->x >= col_at[b->col + 1u]; b->col++)
        ;
    for (b->row = 0; b->y >= row_at[b->row + 1u]; b->row++)
        ;
    b->at = row_at[b->row] * cols + col_at[b->col] * (row_at[b->row + 1u] - row_at[b->row]) +
            (b->y - row_at[b->row]) * (col_at[b->col + 1u] - col_at[b->col]) + b->x - col_at[b->col];
}

/* Go to the next block.  Returns 1 at the start of a row, 2 at the start of a
 * tile. */
static u32 next_block(struct block *b)
{
    b->at++;
    if (++b->x < col_at[b->col + 1u])
        return 0;
    b->x = col_at[b->col];
    if (++b->y < row_at[b->row + 1u])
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
    u32 x0 = col_at[b->col], x1 = col_at[b->col + 1u] - 1u, y0 = row_at[b->row], width = x1 + 1u - x0;
    u32 x = b->x, y = b->y, old = b->at - start, port = 0xau;           /* old: blocks of the slice before this one */
    u32 numbers = g->log2ctb == 6u ? 2u : g->log2ctb == 5u ? 8u : 16u;

    port |= (old & (numbers - 1u)) << 8;
    port |= y == y0 ? 0x4000u : 0u;
    port |= y + 1u == row_at[b->row + 1u] ? 0x8000u : 0u;
    port |= next_y ? 0x10000u : 0u;
    port |= x == 0u ? 0x04000000u : 0u;
    port |= y == 0u ? 0x08000000u : 0u;
    port |= x == x1 && x + 1u != g->cols ? 0x10000000u : 0u;
    port |= x == x0 && x ? 0x20000000u : 0u;
    port |= x == x0 && y == y0 ? 0x40000000u : 0u;
    port |= old == 0u ? 0x80000000u : 0u;
    if (x != x0 && old >= 1u)
        port |= 0x100000u;                              /* left */
    if (y != y0 && old >= width)
        port |= 0x200000u;                              /* above */
    if (y != y0 && x != x1 && old + 1u >= width)
        port |= 0x400000u;                              /* above right */
    if (y != y0 && x != x0 && old >= width + 1u)
        port |= 0x800000u;                              /* above left */
    return port;
}

/* Start the blocks of the slice segment.  Returns the number of the block
 * after it, 0 on failure. */
static u32 decode_blocks(const struct header *h, const struct geometry *g)
{
    u32 pps = job.hevc[PPS_FLAGS / 4], wpp = pps & PPS_WPP, last = g->cols * g->rows - 1u, port, end, step;
    struct block b, next;

    find_block(&b, h->start, g->cols);
    step = b.at;                                        /* first block of the slice */
    find_block(&b, h->address, g->cols);
    if (h->dependent && !(b.x == col_at[b.col] && b.y == row_at[b.row])) {
        /* contexts of the row above, or of the last segment */
        (void)vcpu_port(!(wpp && b.x == col_at[b.col]) ? 0x20bu : g->cols > 1u ? 0x100bu : 0x40bu, 0);
    } else {
        (void)vcpu_port(0x40bu, 0);                     /* new CABAC contexts */
        if (!h->dependent)
            (void)vcpu_port((h->index << 8) | 0xdu, 0);
    }
    for (;;) {
        u32 kind = 0, start = step;

        next = b;
        if (b.at != last)
            kind = next_block(&next);
        if (!block_taken())
            return 0;
        (void)vcpu_port(((b.at == last ? 0u : kind ? next.x : b.x + 1u) << 24) | (b.y << 16) | (b.x << 8) | 9u, 0);
        port = block_port(g, &b, next.y, start);
        if (b.at == last) {
            vcpu_select(port);                          /* nothing follows: no need to wait */
            return b.at + 1u;
        }
        if (!block_taken())
            return 0;
        end = vcpu_port(port, 0);
        if (wpp && b.x == col_at[b.col] + 1u)
            (void)vcpu_port(0x80bu, 0);                 /* keep the contexts for the next row */
        if (end) {
            if (pps & PPS_DEPENDENT)
                (void)vcpu_port(0x10bu, 0);             /* and for the next segment */
            return b.at + 1u;
        }
        if (kind == 2u || (wpp && kind)) {
            (void)vcpu_port(0xcu, 0);                   /* end of the data */
            (void)vcpu_port(PORT_CABAC_START, 0);
            /* a single column has no block above right to take them from */
            (void)vcpu_port(kind == 2u || g->cols == 1u ? 0x40bu : 0x100bu, 0);
        }
        b = next;
    }
}

static int slice_done(void)
{
    if (!wait_set(0x5a2u, 0x1000000u))
        return 0;
    wr(0x5a3u, 0x1000000u);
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
        if (!wait_set(0x406u, 0x3fc00000u))
            return 0;
        for (n = 0; !vcpu_port(PORT_NAL_READY, 0); n++) {
            if (n > 2000u)
                return 0;
        }
        kind = read_header(&h, blocks);
        if (kind == SKIP && ++skipped < 64u)
            continue;
        if (kind != 1 || h.address >= blocks)
            return 0;
        find_block(&b, h.address, g->cols);
        if (b.at != at)
            return 0;
        (void)vcpu_port(PORT_CABAC_START, 0);
        ctx_wr(0xffu, 0);
        if (at == 0u)
            setup_picture(g);
        else
            wr(0x3a9u, g->depth ? 0x480822u : 0x400822u);
        if (!h.dependent) {
            if (at && !slice_done())
                return 0;
            setup_slice(&h, g);
        }
        ctx_wr(0xffu, 0x998877u);
        wr(0x554u, 0);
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
    u32 deep = msg8(DEPTH_Y) != 0u;

    return msg8(DEPTH_Y) == deep * 2u && msg8(DEPTH_C) == deep * 2u && msg8(P010) == deep &&
           msg8(MSB_ALIGNED) == deep && !msg8(TO_8_BIT) && !msg8(TO_8_BIT + 1u);
}

int hevc_decode(void)
{
    u32 pps = job.hevc[PPS_FLAGS / 4];
    u32 min_cb = msg8(MIN_CB), min_tb = msg8(MIN_TB), scratch = 0x6000u + 2u * (((job.height + 255u) >> 8) * 4096u + 1024u);
    struct geometry g;
    int ok = 0;

    if (job.width > 8192u || job.height > 4352u || job.width < 8u || job.height < 8u || job.dpb_pitch > 16384u ||
        min_cb + msg8(DIFF_CB) > 3u || min_tb > min_cb || min_tb + msg8(DIFF_TB) > 3u || msg8(QP_DEPTH) > msg8(DIFF_CB) ||
        msg8(EXTRA_BITS) > 7u || msg8(LOG2_POC) > 12u || msg8(CUR_SLOT) > 16u)
        return 0;
    find_geometry(&g);
    /* At the end, behind the motion data of all pictures.  It is for the borders
     * of tile columns.  Vulkan drivers may leave less room than all of it takes;
     * the range check keeps the engine inside then. */
    g.scratch = job.ctx_size > scratch ? (job.ctx_size - scratch) & ~0xffu : 0u;
    if (g.stride < job.width || !layout_supported(0) || msg8(CHROMA) != 1u || !depth_supported() ||
        g.log2ctb < 4u || g.log2ctb > 6u || g.cols > 256u || g.rows > 256u ||
        (job.width & ((8u << min_cb) - 1u)) || (job.height & ((8u << min_cb) - 1u)) ||
        (pps & (PPS_TILES | PPS_WPP)) == (PPS_TILES | PPS_WPP) || !find_tiles(g.cols, g.rows) ||
        slot_count() > 17u || slots_from(1u) * g.frame > job.dpb_size)
        return 0;
    begin_picture(g.depth);
    if (wait_set(0x406u, 0x3fc00000u))
        ok = decode_slices(&g);
    if (g.depth) {                      /* the other codecs expect 8 bit */
        set_sample_size(0);
        wr(0x3a9u, 0x400822u);
    }
    wr(0x33fu, 2);
    end_picture();
    return ok;
}
