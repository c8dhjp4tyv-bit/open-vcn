// SPDX-License-Identifier: GPL-2.0-only
/* VP9: profile 0, and profile 2 with 10 bit.  We parse the compressed header
 * and start every 64x64 block.  The engine keeps the symbol counts and adapts
 * the probabilities at the end of the frame. */
#include "engine.h"

/* Byte offsets in rvcn_dec_message_vp9_t. */
enum {
    CONTEXT = 4,
    RESET = 5,
    CUR_SLOT = 6,
    INTERP = 7,
    LEVEL = 8,
    SHARPNESS = 9,
    LEVELS = 10,
    BASE_Q = 74,
    Y_DC = 75,
    UV_AC = 76,
    UV_DC = 77,
    TILE_COLS = 78,
    TILE_ROWS = 79,
    CHROMA = 82,
    REFS = 91,
    SIGN_BIAS = 94,
    DEPTH_Y = 98,
    DEPTH_C = 99,
    P010 = 100,
    MSB_ALIGNED = 101,
    TO_8_BIT = 102,
    FIRST_PART = 108,
    HEADER = 112
};
enum {
    F_INTER = 2,
    F_RESILIENT = 4,
    F_INTRA_ONLY = 8,
    F_HIGH_PRECISION = 0x10,
    F_REFRESH = 0x20,
    F_PARALLEL = 0x40,
    F_SEGMENTS = 0x80,
    F_SEG_MAP = 0x100,
    F_SEG_TEMPORAL = 0x200,
    F_PREV_MVS = 0x2000,
    F_NOT_AT_START = 0x8000
};
#define OFFSET 104 /* of the frame in the buffer, with F_NOT_AT_START */

/* Offsets in rvcn_dec_vp9_probs_t.  A probability field takes the coded
 * difference, or 255 for no change; motion vectors have a mask instead. */
enum {
    P_COEF = 32,
    P_Y_MODE = 1760,
    P_SINGLE_REF = 1886,
    P_INTERP = 1896,
    P_PARTITION = 1904,
    P_INTER_MODE = 1952,
    P_SKIP = 1973,
    P_INTRA_INTER = 1976,
    P_COMP_INTER = 1980,
    P_COMP_REF = 1985,
    P_TX32 = 1990,
    P_TX16 = 1996,
    P_TX8 = 2000,
    P_JOINTS = 2002,
    P_MV = 2005,
    P_MV_BYTES = 33,
    P_BYTES = 2072,
    P_SEGMENTS = 2304
};
enum {
    M_CLASSES = 0,
    M_BITS = 4,
    M_JOINTS = 8,
    M_SIGN = 9,
    M_CLASS0 = 11,
    M_CLASS0_FP = 13,
    M_FP = 15,
    M_CLASS0_HP = 17,
    M_HP = 19
};

/* Word offsets in rvcn_dec_message_dynamic_dpb_t. */
enum { STORE_PITCH = 1, STORE_HEIGHT = 2, STORE_LUMA_SIZE = 3, STORE_CHROMA_SIZE = 6 };

/* Offsets in the context buffer. */
#define CTX_BYTES    0x900  /* default tables, then four contexts */
#define CTX_MAP_A    0x2d00 /* segment numbers */
#define CTX_MAP_B    0x4ad00
#define CTX_MOTION_A 0x92d00
#define CTX_MOTION_B 0x55ad00
#define CTX_LEFT     0xa22d00
#define CTX_SIZE     0xa5ad00

/* What a frame needs to know about the one before, in the session buffer. */
enum {
    S_MAGIC = 0,
    S_FRAMES = 4,
    S_LAST = 8,
    S_MAPS = 12,
    S_SIZES = 16, /* a size for each of 17 slots */
    S_SIZE = 84,
    S_MAP_VALID = 88,
    S_LAYOUTS = 92
}; /* pitch and height in memory of each slot */
#define SESSION_MAGIC         0x56503976
#define SIZE_BAD              0xffffffffu

#define PORT_BOOL(p)          (((p) << 8) | 0xc)
#define PORT_PART(n)          (((n) << 6) | 4) /* next n bytes of the frame */
#define PORT_PART_END         0xd
#define PORT_TILE(start, end) (((end) << 20) | ((start) << 8) | 0xe) /* in units of 8 pixels */
#define PORT_ADAPT            9                                      /* adapt the probabilities */
#define SEPARATE_STORE        8 /* job flag: sizes of the store are in the message */
#define SELECT                4 /* transform size per block */

static u32 table_at; /* probability table in a cache window */
static u32 tx_mode, ref_mode;

static u32 msg8(u32 n) { return (job.vp9[n >> 2] >> ((n & 3) << 3)) & 255; }
static u32 flags(void) { return job.vp9[0]; }
static u32 intra(void) { return !(flags() & F_INTER) || (flags() & F_INTRA_ONLY); }
static u32 lossless(void) { return !(msg8(BASE_Q) | msg8(Y_DC) | msg8(UV_AC) | msg8(UV_DC)); }
static u32 independent(void) { return intra() || (flags() & F_RESILIENT); }
static u32 context(void) { return independent() ? 0 : msg8(CONTEXT) & 3; }

/* Bytes in front of the compressed header; too many when they do not fit. */
static u32 skipped(void)
{
    u32 offset = (flags() & F_NOT_AT_START) ? job.vp9[OFFSET / 4] : 0, header = job.vp9[HEADER / 4];

    return offset >= job.bs_size || header >= job.bs_size - offset ? job.bs_size : offset + header;
}

static u32 bit(void) { return vcpu_port(PORT_BOOL(128), 0); }

static u32 literal(u32 n)
{
    u32 v = 0;

    while (n--)
        v = (v << 1) | bit();
    return v;
}

/* Difference of a probability.  The table wants the value of inv_map_table
 * (6.3.7) minus 1: first every 13th value, then the others in order. */
static u32 difference(void)
{
    u32 v;

    if (!bit())
        v = literal(4);
    else if (!bit())
        v = literal(4) + 16;
    else if (!bit())
        v = literal(5) + 32;
    else {
        v = literal(7);
        v = v < 65 ? v + 64 : (v << 1) - 1 + bit();
    }
    if (v < 20)
        return 6 + 13 * v;
    v -= 20;
    v = v < 6 ? v : v + 1 + (v - 6) / 12;
    return v > 252 ? 252 : v; /* the last entry of the table is there twice */
}

static void read_differences(u32 at, u32 n)
{
    for (; n; n--, at++) {
        if (vcpu_port(PORT_BOOL(252), 0))
            MEM8(table_at + at) = (u8)difference();
    }
}

static void read_mv(u32 at, u32 mask, u32 first_bit, u32 n)
{
    u32 k;

    for (; n; n--, at++, first_bit++) {
        if (!vcpu_port(PORT_BOOL(252), 0))
            continue;
        MEM8(table_at + at) = (u8)((literal(7) << 1) | 1);
        k = table_at + mask + (first_bit >> 3);
        MEM8(k) = (u8)(MEM8(k) | (1u << (first_bit & 7)));
    }
}

static void read_coefficients(u32 size)
{
    u32 i, k, at = P_COEF + size * 432;

    if (!bit())
        return;
    for (i = 0; i < 4; i++) {
        for (k = 0; k < 6; k++, at += 18)
            read_differences(at, k ? 18 : 9);
    }
}

/* compressed_header() */
static void read_compressed_header(void)
{
    u32 i, k, comp, max_size;

    tx_mode = 0;
    ref_mode = 0;
    if (!lossless()) {
        tx_mode = literal(2);
        if (tx_mode == 3)
            tx_mode += bit();
    }
    if (tx_mode == SELECT) {
        read_differences(P_TX8, 2);
        read_differences(P_TX16, 4);
        read_differences(P_TX32, 6);
    }
    max_size = tx_mode > 3 ? 3 : tx_mode;
    for (i = 0; i <= max_size; i++)
        read_coefficients(i);
    read_differences(P_SKIP, 3);
    if (intra())
        return;
    read_differences(P_INTER_MODE, 21);
    if (msg8(INTERP) == 4)
        read_differences(P_INTERP, 8);
    read_differences(P_INTRA_INTER, 4);
    comp = msg8(SIGN_BIAS) != msg8(SIGN_BIAS + 1) || msg8(SIGN_BIAS) != msg8(SIGN_BIAS + 2);
    if (comp && bit())
        ref_mode = 1 + bit();
    if (ref_mode == 2)
        read_differences(P_COMP_INTER, 5);
    if (ref_mode != 1)
        read_differences(P_SINGLE_REF, 10);
    if (ref_mode != 0)
        read_differences(P_COMP_REF, 5);
    read_differences(P_Y_MODE, 36);
    read_differences(P_PARTITION, 48);
    read_mv(P_JOINTS, M_JOINTS, 0, 3);
    for (i = 0; i < 2; i++) {
        k = P_MV + i * P_MV_BYTES;
        read_mv(k, M_SIGN + i, 0, 1);
        read_mv(k + 1, M_CLASSES + 2 * i, 0, 10);
        read_mv(k + 11, M_CLASS0 + i, 0, 1);
        read_mv(k + 12, M_BITS + 2 * i, 0, 10);
    }
    for (i = 0; i < 2; i++) {
        k = P_MV + i * P_MV_BYTES;
        read_mv(k + 22, M_CLASS0_FP + i, 0, 6);
        read_mv(k + 28, M_FP + i, 0, 3);
    }
    if (flags() & F_HIGH_PRECISION) {
        for (i = 0; i < 2; i++) {
            k = P_MV + i * P_MV_BYTES;
            read_mv(k + 31, M_CLASS0_HP + i, 0, 1);
            read_mv(k + 32, M_HP + i, 0, 1);
        }
    }
}

/* Copy a table between memory and the engine. */
enum { T_OLD = 0x10000288, T_NEW = 0x10000390, T_SEGMENTS = 0x10000498, T_COPY = 0x10000000 };

static void copy_table(u32 table_reg, u32 offset, u32 to_memory)
{
    u32 n;

    wr(VCN_LINE_B(5), table_reg);
    wr(MDM_DMA_CTL, MDM_BYPASS);
    (void)wait_set(MDM_DMA_CTL, MDM_BYPASS);
    wr(to_memory ? VCN_CTX_WRITE_OFFSET0 : VCN_CTX_READ_OFFSET0, offset);
    wr(to_memory ? VCN_CTX_WRITE_SIZE : VCN_CTX_READ_SIZE, 0xff);
    wr(VCN_TABLE_COPY_340, 0);
    wr(VCN_TABLE_COPY_341, table_reg == T_SEGMENTS ? 0x701 : 0x1f09);
    wr(VCN_TABLE_COPY_342, to_memory ? 0x58015 : 0x18015);
    for (n = 0; n < 200000 && rd(VCN_MEM_BUSY); n++)
        ;
    wr(MDM_DMA_CTL, 0);
}

static void reset_contexts(void)
{
    u32 all = !(flags() & F_INTER) || (flags() & F_RESILIENT) || msg8(RESET) == 3, i;

    if (!independent() || (!all && msg8(RESET) != 2))
        return;
    wr(VCN_LINE_B_SIZE(5), 0x2606);
    wr(VCN_SAMPLE_FORMAT_3A9, 0x5423);
    copy_table(T_COPY, 0, 0);
    wr(VCN_SAMPLE_FORMAT_3AB, 0x5422);
    for (i = 0; i < 4; i++) {
        if (all || i == (msg8(CONTEXT) & 3))
            copy_table(T_COPY, CTX_BYTES * (1 + i), 1);
    }
}

struct frame {
    u32 cols, rows, tile_cols, tile_rows, deep, stride, height, luma, size;
};

static u32 tile_start(u32 n, u32 log2, u32 blocks) { return (n * blocks) >> log2; }

/* Units that this codec needs. */
#define CLOCKS                                                                                     \
    (SUVD_SRE | SUVD_SIT | SUVD_SMP | SUVD_SCM | SUVD_SDB | SUVD_SCLR | SUVD_UVD_SC |              \
     SUVD_SRE_VP9 | SUVD_SCM_VP9 | SUVD_SIT_VP9_DEC | SUVD_SDB_VP9)

static void begin_picture(const struct frame *f)
{
    static const u32 ctx_users[] = {
        VCN_BASE_CTX_5F5, VCN_BASE_CTX_5F3, VCN_BASE_CTX_5F1, VCN_BASE_CTX_5EF, VCN_BASE_TABLES,
    };
    u32 i;

    begin_common(CODEC_VP9, SUVD_ALL & ~CLOCKS);
    setup_surfaces();
    for (i = 0; i < 5; i++)
        set_base(ctx_users[i], job.ctx.lo, job.ctx.hi);
    wr(MDM_DMA_CTL, 0);
    wr(VCN_SOURCE_PITCH, 0x7b);
    wr(VCN_EVENT_ENABLE, EVENT_SLICE_DONE);
    if (f->deep) {
        wr(VCN_RECON_LAYOUT, layout() | LAYOUT_16_BIT);
        wr(VCN_SOURCE_LAYOUT, 0x10800f0);
    }
    wr(VCN_PARSER_CTRL, 0xff4029);
    enable_picture_units(CODEC_VP9, CODEC_VP9, (f->deep ? 0x50000000 : 0) | CODEC_VP9);
    wr(UVD_JOB_DONE, 0);
    clocks_ready();
    start_reader();
}

static void setup_line_buffers(u32 cols)
{
    static const u32 fixed[][2] = {
        { VCN_LINE_D(0), 0x2000000 },
        { VCN_LINE_D_SIZE(0), 0x8007 },
        { VCN_LINE_D(1), 0x2000800 },
        { VCN_LINE_D_SIZE(1), 0x2007 },
        { VCN_BUFFER_INDEX, VCN_LINE_F(0) },
        { VCN_BUFFER_DATA, 0x2000a00 },
        { VCN_BUFFER_INDEX, VCN_LINE_F_SIZE(0) },
        { VCN_BUFFER_DATA, 0x2007 },
        { VCN_LINE_B(3), 0x2000000 },
        { VCN_LINE_B_SIZE(3), 0x2047 },
        { VCN_LINE_B(4), 0x2000204 },
        { VCN_LINE_B_SIZE(4), 0x847 },
        { VCN_LINE_B(5), 0x4000288 },
        { VCN_LINE_B_SIZE(5), 0x2606 },
        { VCN_LINE_C(1), 0x2000000 },
        { VCN_LINE_C_SIZE(1), 0x1006 },
        { VCN_LINE_C(0), 0x12000100 },
        { VCN_LINE_C_SIZE(0), 0x9006 },
        { VCN_LINE_C(4), 0x2000a00 },
        { VCN_LINE_C_SIZE(4), 0x1006 },
        { VCN_LINE_C(6), 0x20000b00 },
        { VCN_LINE_C_SIZE(6), 0x406 },
        { VCN_LINE_C(5), 0x20000b40 },
        { VCN_LINE_C_SIZE(5), 0x406 },
        { VCN_LINE_C(3), 0x10000b80 },
        { VCN_LINE_C_SIZE(3), 0x1206 },
        { VCN_LINE_C(2), 0x10000ca0 },
        { VCN_LINE_C_SIZE(2), 0x1206 },
        { VCN_LINE_D(2), 0x4000c00 },
        { VCN_LINE_B(0), 0x100104e8 },
        { VCN_LINE_B_SIZE(0), 0x2006 },
        { VCN_LINE_B(1), 0x100108e8 },
        { VCN_LINE_B_SIZE(1), 0x1006 },
        { VCN_BUFFER_INDEX, VCN_LINE_G(0) },
        { VCN_BUFFER_DATA, 0x24000000 },
        { VCN_BUFFER_INDEX, VCN_LINE_G_SIZE(0) },
        { VCN_BUFFER_DATA, 0x4808 },
        { VCN_LINE_B(2), 0x2000ae8 },
        { VCN_LINE_B_SIZE(2), 0x4007 },
        { VCN_LINE_A(0), 0x10000000 },
        { VCN_LINE_A_SIZE(0), 0x20006 },
        { VCN_LINE_A(1), 0x28002000 },
        { VCN_LINE_A_SIZE(1), 0xa06 },
        { VCN_LINE_A(2), 0x280020a0 },
        { VCN_LINE_A_SIZE(2), 0xa06 },
        { VCN_LINE_A(11), 0x10002140 },
        { VCN_LINE_A_SIZE(11), 0x3006 },
        { VCN_LINE_A(12), 0x10002440 },
        { VCN_LINE_A_SIZE(12), 0x2006 },
        { VCN_BUFFER_CTRL, 2 },
        { VCN_REF_SIZE_INDEX, 0xa },
        { VCN_REF_SIZE_DATA, 0x12 },
        { VCN_BUFFER_MAP_423, 0x34313000 },
        { VCN_BUFFER_MAP_443, 0x15401314 },
        { VCN_BUFFER_MAP_489, 0x333230 },
        { VCN_BUFFER_MAP_48A, 0x110010 },
        { VCN_BUFFER_MAP_49B, 0x343100 },
        { VCN_BUFFER_MAP_48B, 0x363735 },
        { VCN_UNKNOWN_54F, 0xd9bb5 },
        { VCN_BUFFER_MAP_52C, 0x24262521 },
        { VCN_BUFFER_MAP_52D, 0x232220 },
        { VCN_UNKNOWN_2CF, 0x12513000 },
        { VCN_BUFFER_INDEX, VCN_BUFFER_CREDITS(5) },
        { VCN_BUFFER_DATA, 0xd31c00 },
        { VCN_BUFFER_MAP_4C7, 0x1110 },
        { VCN_BUFFER_INDEX, VCN_LINE_F_SIZE(1) },
        { VCN_BUFFER_DATA, 0x2006 },
        { VCN_BUFFER_INDEX, VCN_LINE_F_SIZE(2) },
        { VCN_BUFFER_DATA, 0x806 },
        { VCN_BUFFER_INDEX, VCN_LINE_F_SIZE(3) },
        { VCN_BUFFER_DATA, 0x806 },
    };
    /* Above 4096 pixels these need twice the room and move apart. */
    static const u32 wide[][2] = {
        { VCN_LINE_A(0), 0x20000000 },  { VCN_LINE_A_SIZE(0), 0x40006 },
        { VCN_LINE_A(1), 0x28004000 },  { VCN_LINE_A(2), 0x280040a0 },
        { VCN_LINE_A(11), 0x10004140 }, { VCN_LINE_A(12), 0x10004440 },
        { VCN_LINE_C(0), 0x12000200 },  { VCN_LINE_C_SIZE(0), 0x12006 },
        { VCN_LINE_C(2), 0x100017a0 },  { VCN_LINE_C(3), 0x10001680 },
        { VCN_LINE_C(4), 0x2001400 },   { VCN_LINE_C_SIZE(4), 0x2006 },
        { VCN_LINE_C(5), 0x20001640 },  { VCN_LINE_C(6), 0x20001600 },
        { VCN_LINE_C_SIZE(1), 0x2006 }, { VCN_BUFFER_CTRL, 0x20002 },
    };
    u32 i, n = cols * 8;

    for (i = 0; i < sizeof(fixed) / sizeof(fixed[0]); i++)
        wr(fixed[i][0], fixed[i][1]);
    for (i = 0; job.width > 4096 && i < sizeof(wide) / sizeof(wide[0]); i++)
        wr(wide[i][0], wide[i][1]);
    wr(VCN_LINE_D_SIZE(2), (n << 4) | 6);
    wr(VCN_LINE_D(3), 0x4000c00 + n);
    wr(VCN_LINE_D_SIZE(3), (n << 4) | 6);
    wr(VCN_BUFFER_INDEX, VCN_LINE_F(1));
    wr(VCN_BUFFER_DATA, 0x10010c00 + n * 2);
    wr(VCN_BUFFER_INDEX, VCN_LINE_F(2));
    wr(VCN_BUFFER_DATA, 0x8011000 + n * 2);
    wr(VCN_BUFFER_INDEX, VCN_LINE_F(3));
    wr(VCN_BUFFER_DATA, 0x8011100 + n * 2);
}

/* Loop filter levels, five per register: per segment one for intra blocks and
 * two for each reference picture. */
static void setup_filter(void)
{
    u32 v = msg8(LEVEL) | (msg8(SHARPNESS) << 8), shift = 24, r = VCN_VP9_FILTER_LEVELS, seg, i;

    for (seg = 0; seg < 8; seg++) {
        for (i = 0; i < 8; i++) {
            if (i == 1)
                continue;
            v |= (msg8(LEVELS + seg * 8 + i) & 63) << shift;
            shift += 6;
            if (shift == 30) {
                wr(r++, v);
                v = shift = 0;
            }
        }
    }
}

static u32 used_tiles(const struct frame *f)
{
    return (f->rows >> f->tile_rows ? 1u << f->tile_rows : f->rows) << f->tile_cols;
}

static void setup_tiles(const struct frame *f)
{
    u32 x, y, n = 0, x0, x1, y0, y1;

    wr(VCN_TILE_INDEX, 0x24);
    for (y = 0; y < 1u << f->tile_rows; y++) {
        y0 = tile_start(y, f->tile_rows, f->rows);
        y1 = tile_start(y + 1, f->tile_rows, f->rows);
        if (y0 == y1)
            continue; /* more tile rows than blocks */
        y1--;
        for (x = 0; x < 1u << f->tile_cols; x++) {
            x0 = tile_start(x, f->tile_cols, f->cols);
            x1 = tile_start(x + 1, f->tile_cols, f->cols) - 1;
            wr(VCN_TILE_DATA, (y0 * 0x1010000) | (x0 * 0x101));
            wr(VCN_TILE_DATA, (y1 * 0x1010000) | (x1 * 0x101));
            if ((++n & 3) == 0)
                wr(VCN_TILE_INDEX, 0x24 | ((n >> 2) << 24));
        }
    }
}

/* Places and sizes of the three reference pictures. */
static void setup_references(const struct frame *f)
{
    u32 i;

    ref_table(REF_TABLE_OFFSETS, 0);
    for (i = 0; i < 3; i++) {
        wr(VCN_REF_TABLE_DATA, msg8(REFS + i) * f->size);
        wr(VCN_REF_SIZE_INDEX, 1 + 3 * i);
        wr(VCN_REF_SIZE_DATA, (job.height << 16) | job.width);
        wr(VCN_REF_SIZE_INDEX, 2 + 3 * i);
        wr(VCN_REF_SIZE_DATA, (f->height << 16) | f->stride);
        wr(VCN_REF_SIZE_INDEX, 3 + 3 * i);
        wr(VCN_REF_SIZE_DATA, 0x40004000); /* scale 1:1 */
    }
}

static u32 frame_mode(u32 last, u32 have_map)
{
    u32 v = 8 | VP9_FRAME_TX_MODE(tx_mode) | VP9_FRAME_INTERPOLATION(msg8(INTERP)), bias = 0, i,
        fixed, first, second;

    v |= (flags() & F_INTER) ? VP9_FRAME_INTER : 0;
    v |= (flags() & F_INTRA_ONLY) ? VP9_FRAME_INTRA_ONLY : 0;
    v |= (last & (F_INTER << 16)) ? VP9_FRAME_LAST_INTER : 0;
    v |= (flags() & F_PARALLEL) ? VP9_FRAME_PARALLEL : 0;
    v |= (flags() & F_HIGH_PRECISION) ? VP9_FRAME_HIGH_PRECISION : 0;
    v |= (flags() & F_RESILIENT) ? VP9_FRAME_RESILIENT : 0;
    if (flags() & F_SEGMENTS) {
        v |= VP9_FRAME_SEGMENTS;
        v |= (flags() & F_SEG_MAP) ? VP9_FRAME_SEGMENT_MAP : 0;
        v |= (flags() & F_SEG_TEMPORAL) ? VP9_FRAME_SEGMENT_TEMPORAL : 0;
    }
    v |= have_map ? VP9_FRAME_HAVE_MAP : 0;
    for (i = 0; i < 3; i++)
        bias |= (msg8(SIGN_BIAS + i) & 1) << i;
    if (!intra() && bias != 0 && bias != 7) {
        /* the reference with the odd direction is in every compound pair */
        fixed = msg8(SIGN_BIAS) == msg8(SIGN_BIAS + 1)   ? 3
                : msg8(SIGN_BIAS) == msg8(SIGN_BIAS + 2) ? 2
                                                         : 1;
        first = fixed == 1 ? 2 : 1;
        second = fixed == 3 ? 2 : 3;
        v |= VP9_FRAME_REFERENCE_MODE(ref_mode) | VP9_FRAME_COMPOUND_FIRST(first) |
             VP9_FRAME_COMPOUND_SECOND(second) | VP9_FRAME_COMPOUND_FIXED(fixed);
    }
    return v | VP9_FRAME_SIGN_BIAS(bias);
}

/* Size, quantizer and the header for the parser. */
static void setup_header(const struct frame *f, u32 last, u32 have_map)
{
    u32 w = job.width, h = job.height, depth = f->deep ? 2 : 0, inter = flags() & F_INTER;
    u32 w8 = (w + 7) >> 3, h4 = ((h + 7) >> 3) << 1;

    setup_filter();
    wr(VCN_PARSER_SIZE, (h4 << 18) | (w8 << 3));
    wr(VCN_VP9_FRAME, frame_mode(last, have_map));
    wr(VCN_VP9_QUANT, VP9_QUANT_BASE(msg8(BASE_Q)) | VP9_QUANT_DEPTH(depth) |
                          (lossless() ? VP9_QUANT_LOSSLESS : 0));
    wr(VCN_RESIDUAL_SIZE, (h4 << 18) | (w8 << 3) | (f->deep ? 0x4000 : 0));
    wr(VCN_RESIDUAL_SLICE, inter ? 2 : 0);
    wr(VCN_RESIDUAL_FORMAT, depth | ((msg8(Y_DC) & 31) << 16) | ((msg8(UV_DC) & 31) << 21) |
                                ((msg8(UV_AC) & 31) << 26) | (lossless() << 31));
    wr(VCN_INTER_BLOCKS, (h << 14) | w);
    wr(VCN_INTER_SIZE, (h << 13) | w);
    wr(VCN_INTER_MODE, depth * 0x5000000);
    set_filter_size(w8, h4);
    wr(VCN_DEBLOCK_BLOCKS,
       DEBLOCK_LOG2_TBS(3) | DEBLOCK_LOG2_CTB(2) | DEBLOCK_ROWS(f->rows) | DEBLOCK_COLS(f->cols));
}

static void setup_inter(u32 inter, u32 prev)
{
    u32 bias = 0, i;

    for (i = 0; i < 3; i++)
        bias |= (msg8(SIGN_BIAS + i) & 1) << i;
    wr(VCN_REF_SIZE_INDEX, 0);
    wr(VCN_REF_SIZE_DATA, 4u | (inter ? 1u : 0u) | ((flags() & F_HIGH_PRECISION) ? 0x10u : 0u) |
                              (prev ? 0x20 : 0) | (inter ? bias << 9 : 0));
    wr(VCN_SAMPLE_FORMAT_3A9, 0x5423);
}

/* The probabilities of the saved context, the differences from the header, segments. */
static void load_tables(void)
{
    copy_table(T_OLD, CTX_BYTES * (1 + context()), 0);
    set_base(VCN_BASE_CTX_5F5, job.scaling.lo, job.scaling.hi);
    copy_table(T_NEW, 0, 0);
    if (flags() & F_SEGMENTS)
        copy_table(T_SEGMENTS, P_SEGMENTS, 0);
}

/* Segment numbers and motion are needed again for the next frame: two buffers take turns. */
static void setup_stores(const struct frame *f, u32 odd, u32 odd_map, u32 span)
{
    u32 row = (f->cols * 64 + 255) & ~255;

    if (flags() & F_SEGMENTS) {
        wr(VCN_CTX_READ_OFFSET1, odd_map ? CTX_MAP_B : CTX_MAP_A);  /* read */
        wr(VCN_CTX_WRITE_OFFSET1, odd_map ? CTX_MAP_A : CTX_MAP_B); /* write */
        wr(VCN_CTX_WRITE_SIZE, span & ~0x7ff);
        wr(VCN_CTX_READ_SIZE, span & ~0x7ff);
    }

    /* motion vectors of this frame and of the last one */
    wr(VCN_MOTION_WRITE_OFFSET, odd ? CTX_MOTION_A : CTX_MOTION_B);
    wr(VCN_MOTION_WRITE_ROW, row - 1);
    wr(VCN_MOTION_READ_OFFSET, odd ? CTX_MOTION_B : CTX_MOTION_A);
    wr(VCN_MOTION_READ_ROW, (row >> 3) - 1);
}

static void setup_picture(const struct frame *f, u32 last, u32 odd, u32 odd_map, u32 have_map)
{
    u32 cur = msg8(CUR_SLOT), inter = flags() & F_INTER, prev = flags() & F_PREV_MVS;
    u32 span = (((f->cols + 7) >> 3 << 24) - 0x10000) | 0x7ff;

    setup_line_buffers(f->cols);
    wr(VCN_SAMPLE_FORMAT_3AA, f->deep ? 0x8320b : 0x300b);
    wr(VCN_SAMPLE_FORMAT_39F, f->deep ? 0x8320b : 0x300b);
    wr(VCN_DPB_LUMA_OFFSET, cur * f->size);
    wr(VCN_DPB_CHROMA_OFFSET, cur * f->size + f->luma);
    wr(VCN_DPB_PITCH, (((f->stride >> 1) - 1) << 16) | (f->stride - 1));
    setup_header(f, last, have_map);
    setup_tiles(f);
    setup_inter(inter, prev);
    if (!intra())
        setup_references(f);

    load_tables();
    wr(VCN_LINE_B(5), 0x4000288);
    setup_stores(f, odd, odd_map, span);

    wr(VCN_SAMPLE_FORMAT_3A9, f->deep ? 0x2680823 : 0x2600823);
    wr(VCN_SAMPLE_FORMAT_3AB, f->deep ? 0x2580422 : 0x2500422);
    wr(MDM_DMA_CTL, MDM_VP9_DEC_MODE);
    wr(VCN_MV_VP9_FRAME, (used_tiles(f) << 13) | 8 | (inter ? 1 : 0) |
                             ((flags() & F_SEGMENTS) ? 2 : 0) | (have_map ? 4 : 0) |
                             (inter && prev ? 0x10 : 0));
    set_base(VCN_BASE_CTX_5F1, job.ctx.lo, job.ctx.hi);
    set_base(VCN_BASE_CTX_5F5, job.ctx.lo, job.ctx.hi);
    wr(VCN_CTX_WRITE_OFFSET0, CTX_LEFT);
    wr(VCN_CTX_READ_OFFSET0, CTX_LEFT);
    wr(VCN_CTX_WRITE_SIZE, span);
    wr(VCN_CTX_READ_SIZE, span);
}

struct tile {
    u32 x0, x1, y0, y1;
};

/* The port that starts a block names its place and its neighbours. */
static u32 block_port(const struct frame *f, const struct tile *t, u32 x, u32 y, u32 count)
{
    u32 last = x == t->x1 && y == t->y1, port = PORT_START_BLOCK | BLOCK_NUMBER(count & 1);
    u32 next_y = x == t->x1 ? y + 1 : y;

    port |= y == t->y0 ? BLOCK_TILE_TOP : 0;
    port |= y == t->y1 ? BLOCK_TILE_BOTTOM : 0;
    if (last) {
        port |= 0x1000;
        port |= x + 1 == f->cols && y + 1 == f->rows ? 0x2000 : 0;
        next_y = x + 1 != f->cols ? t->y0 : y + 1 == f->rows ? 0 : y + 1;
    }
    port |= next_y ? BLOCK_NEXT_BELOW : 0;
    port |= x > t->x0 ? BLOCK_HAS_LEFT : 0;
    port |= y ? BLOCK_HAS_ABOVE : 0;
    port |= y && x > t->x0 ? BLOCK_HAS_ABOVE_LEFT : 0;
    port |= x == 0 ? BLOCK_PICTURE_LEFT : 0;
    port |= y == 0 ? BLOCK_PICTURE_TOP : 0;
    port |= x == t->x1 && x + 1 != f->cols ? BLOCK_BEFORE_TILE : 0;
    port |= x == t->x0 && x ? BLOCK_AFTER_TILE : 0;
    port |= x == t->x0 && y == t->y0 ? BLOCK_TILE_START | BLOCK_SLICE_START : 0;
    return port;
}

static int decode_tile(const struct frame *f, const struct tile *t, u32 after, u32 *count)
{
    u32 x, y, next;

    for (y = t->y0; y <= t->y1; y++) {
        for (x = t->x0; x <= t->x1; x++, (*count)++) {
            next = x < t->x1 ? x + 1 : y < t->y1 ? t->x0 : after;
            (void)vcpu_port(PORT_NEXT_BLOCK_VP9(x, y, next), 0);
            if (!block_taken())
                return 0;
            (void)vcpu_port(block_port(f, t, x, y, *count), 0);
        }
    }
    (void)vcpu_port(PORT_PART_END, 0);
    return 1;
}

static int decode_tiles(const struct frame *f)
{
    u32 left = job.bs_size - skipped() - job.vp9[FIRST_PART / 4], count = 0, n, i, size, x, y;
    u32 w8 = (job.width + 7) >> 3;
    u32 tiles = 1u << (f->tile_cols + f->tile_rows);
    struct tile t;

    if (!wait_set(VCN_READER_STATUS, READER_READY))
        return 0;
    (void)vcpu_port(PORT_CABAC_START, 0);
    for (n = 0; n < tiles; n++) {
        x = n & ((1u << f->tile_cols) - 1);
        y = n >> f->tile_cols;
        t.x0 = tile_start(x, f->tile_cols, f->cols);
        t.x1 = tile_start(x + 1, f->tile_cols, f->cols) - 1;
        t.y0 = tile_start(y, f->tile_rows, f->rows);
        t.y1 = tile_start(y + 1, f->tile_rows, f->rows) - 1;
        if (!block_taken())
            return 0;
        x = (t.x1 + 1) * 8;
        (void)vcpu_port(PORT_TILE(t.x0 << 3, x < w8 ? x : w8), 0);
        size = left;
        if (n + 1 < tiles) {
            for (i = 0, size = 0; i < 4; i++)
                size = (size << 8) | vcpu_port(PORT_BYTE, 0);
            if (left < 4 || size > left - 4)
                return 0;
            left -= size + 4;
        }
        if (size == 0)
            return 0;
        (void)vcpu_port(PORT_PART(size), 0);
        if (bit()) /* marker */
            return 0;
        if (t.y0 == t.y1 + 1) { /* no blocks inside */
            (void)vcpu_port(PORT_PART_END, 0);
            continue;
        }
        if (!decode_tile(f, &t, n + 1 == tiles ? t.x1 : t.x1 + 1 == f->cols ? 0 : t.x1 + 1, &count))
            return 0;
    }
    return 1;
}

static int supported(void)
{
    u32 deep = msg8(DEPTH_Y) != 0;

    return job.has_vp9 && job.has_store && msg8(CHROMA) == 1 && msg8(DEPTH_Y) == deep * 2 &&
           msg8(DEPTH_C) == deep * 2 && msg8(P010) == deep && msg8(MSB_ALIGNED) == deep &&
           !msg8(TO_8_BIT) && !msg8(TO_8_BIT + 1) && job.bs_size < 0x4000000 && job.width &&
           job.height && job.width + (job.height & 1) <= 8192 && job.height <= 4352 &&
           job.ctx_size >= CTX_SIZE && job.vp9[HEADER / 4] && skipped() < job.bs_size &&
           job.vp9[FIRST_PART / 4] && job.vp9[FIRST_PART / 4] < job.bs_size - skipped() &&
           msg8(TILE_ROWS) <= 2 && msg8(TILE_COLS) <= 6;
}

static int run_engine(const struct frame *f, u32 last, u32 odd, u32 odd_map, u32 have_map)
{
    u32 i, ok = 0;

    begin_picture(f);
    if (wait_set(VCN_READER_STATUS, READER_READY)) {
        reset_contexts();
        (void)vcpu_port(PORT_PART(skipped()), 0);
        (void)vcpu_port(PORT_PART_END, 0);
        table_at = map_data(job.scaling.lo, job.scaling.hi);
        for (i = 0; i < P_COEF; i += 4)
            MEM32(table_at + i) = 0;
        for (; i < 2000; i += 4)
            MEM32(table_at + i) = 0xffffffffu;
        MEM32(table_at + 2000) = 0x0000ffff;
        for (i += 4; i < P_BYTES; i += 4)
            MEM32(table_at + i) = 0;
        (void)vcpu_port(PORT_PART(job.vp9[FIRST_PART / 4]), 0);
        if (!bit()) { /* marker */
            read_compressed_header();
            (void)vcpu_port(PORT_PART_END, 0);
            flush_data();
            setup_picture(f, last, odd, odd_map, have_map);
            ok = (u32)decode_tiles(f);
        } else
            flush_data(); /* the fence must find nothing in the cache */
        if (ok) {
            (void)vcpu_port(PORT_ADAPT, 0);
            ok = wait_set(VCN_EVENT_STATUS, EVENT_SLICE_DONE);
            wr(VCN_EVENT_ACK, EVENT_SLICE_DONE);
            ok = ok && units_idle() && memory_idle();
            if (flags() & F_REFRESH) {
                wr(VCN_SAMPLE_FORMAT_3AB, 0x5422);
                copy_table(T_NEW, CTX_BYTES * (1 + context()), 1);
            }
        }
    }
    wr(VCN_SAMPLE_FORMAT_3A9, 0x400822); /* as the other codecs expect it */
    wr(VCN_SAMPLE_FORMAT_3AA, 0x300b);
    wr(VCN_SAMPLE_FORMAT_39F, 0x300b);
    wr(VCN_BUFFER_CTRL, 2);
    end_picture();
    return (int)ok;
}

static void set_msg8(u32 n, u32 v)
{
    job.vp9[n >> 2] = (job.vp9[n >> 2] & ~(255u << ((n & 3) << 3))) | v << ((n & 3) << 3);
}

/* The engine stops in the middle of a damaged picture, and what has reached memory by
 * then is different each time.  So let it decode another one in its place: the last
 * picture again, or grey.  That takes nothing but zeros, with a segment that says
 * "take the last picture, nothing is left over" for all blocks. */
static int replace_picture(struct frame *f, u32 last, u32 odd, u32 odd_map)
{
    enum {
        HEAD = 256,
        FIRST = 512,
        SPARE = CTX_MOTION_B + 0x440000
    }; /* behind the motion of 8192x4352 */
    u32 s = map_data(job.session.lo, job.session.hi), size = (job.width << 16) | job.height, i, at,
        p, bytes, ref = 3;

    for (i = 0; i < 3 && !intra(); i++) {
        if (ref == 3 && msg8(REFS + i) != msg8(CUR_SLOT) &&
            MEM32(s + S_SIZES + msg8(REFS + i) * 4) == size)
            ref = i;
    }
    MEM32(s + S_MAP_VALID) = 0;
    flush_data();
    ref = ref < 3 ? msg8(REFS + ref) : 255;

    f->tile_rows = 0;
    f->tile_cols = f->cols > 64;
    bytes = 32 * f->cols * f->rows + 64;
    job.bs.lo = job.ctx.lo + SPARE;
    job.bs.hi = job.ctx.hi + (job.bs.lo < job.ctx.lo);
    job.bs_size = HEAD + FIRST + bytes;
    for (at = 0; at < job.bs_size; at += 0x2000) {
        p = map_data(job.bs.lo + at, job.bs.hi + (job.bs.lo + at < at));
        for (i = 0; i < 0x2000; i += 4)
            MEM32(p + i) = 0;
        if (at == 0 && f->tile_cols) /* size of the first tile, the high byte comes first */
            MEM32(p + HEAD + FIRST) =
                (bytes >> 1 & 255) << 24 | (bytes >> 9 & 255) << 16 | (bytes >> 17 & 255) << 8;
        flush_data();
    }
    p = map_data(job.scaling.lo, job.scaling.hi) + P_SEGMENTS;
    for (i = 0; i < 8; i++) /* bits 24 to 27: which picture, 1 is the last */
        MEM32(p + 4 * i) = 1u << 24;
    MEM32(p + 40) =
        0x0c000000; /* a byte for each segment: features 2 (picture) and 3 (nothing left over) */
    MEM32(p + 44) = 0x0c0c0c0c;
    MEM32(p + 48) = 0x000c0c0c;
    flush_data();

    job.vp9[0] = F_INTER | F_SEGMENTS | (ref == 255 ? F_INTRA_ONLY : 0);
    for (i = LEVEL; i < TILE_COLS; i++)
        set_msg8(i, 0);
    set_msg8(BASE_Q, 60); /* 0 would be lossless */
    set_msg8(RESET, 0);
    set_msg8(INTERP, 0);
    for (i = 0; i < 3; i++) {
        set_msg8(SIGN_BIAS + i, 0);
        if (ref != 255)
            set_msg8(REFS + i, ref);
    }
    job.vp9[HEADER / 4] = HEAD;
    job.vp9[FIRST_PART / 4] = FIRST;
    if (run_engine(f, last, odd, odd_map, 0))
        return 1;
    soft_reset(SOFT_RESET_LBSI | SOFT_RESET_UDEC | SOFT_RESET_MPC | SOFT_RESET_EFC |
               SOFT_RESET_MPRD | SOFT_RESET_IDCT | SOFT_RESET_MIF | SOFT_RESET_LCM |
               SOFT_RESET_SUVD); /* very rarely it still hangs: all units */
    return run_engine(f, last, odd, odd_map, 0);
}

/* Sizes of the picture and of the store.  Returns 0 when they do not fit. */
static int find_frame(struct frame *f)
{
    u32 i;

    f->cols = (job.width + 63) >> 6;
    f->rows = (job.height + 63) >> 6;
    f->tile_cols = msg8(TILE_COLS);
    f->tile_rows = msg8(TILE_ROWS);
    f->deep = msg8(DEPTH_Y) != 0;
    f->stride = job.store[STORE_PITCH];
    f->height = job.store[STORE_HEIGHT];
    f->size = job.store[STORE_LUMA_SIZE] + job.store[STORE_CHROMA_SIZE];
    if (f->stride > 16384 || f->height > 16384 || job.store[STORE_LUMA_SIZE] > 0x0a000000 ||
        job.store[STORE_CHROMA_SIZE] > 0x05000000)
        return 0;
    f->luma = f->stride * f->height;
    if (f->deep) /* 12 bits per sample are used */
        f->luma += f->luma >> 1;
    if (f->stride < job.width || f->height < job.height || f->cols >> f->tile_cols == 0 ||
        msg8(CUR_SLOT) > 16 || (msg8(CUR_SLOT) + 1) * f->size > job.dpb_size)
        return 0;
    for (i = 0; i < 3 && !intra(); i++) {
        if (msg8(REFS + i) > 16 || (msg8(REFS + i) + 1) * f->size > job.dpb_size)
            return 0;
    }
    return 1;
}

/* What the frames before have left in the session buffer. */
struct past {
    u32 frames, last, maps, have_map;
};

static void open_session(u32 s, struct past *p)
{
    u32 i;

    p->frames = p->last = p->maps = 0;
    if (MEM32(s + S_MAGIC) == SESSION_MAGIC) {
        p->frames = MEM32(s + S_FRAMES);
        p->last = MEM32(s + S_LAST);
        p->maps = MEM32(s + S_MAPS);
        return;
    }
    for (i = 0; i < 17; i++)
        MEM32(s + S_SIZES + i * 4) = 0;
    MEM32(s + S_SIZE) = MEM32(s + S_MAP_VALID) = 0;
    MEM32(s + S_MAGIC) = SESSION_MAGIC;
}

/* Reference pictures of another size would have to be scaled.  When the driver enlarges the
 * store, older pictures keep their old layout. */
static int same_sizes(u32 s, u32 size, u32 form)
{
    u32 i, at, other;

    for (i = 0; i < 3 && !intra(); i++) {
        at = msg8(REFS + i) * 4;
        other = MEM32(s + S_SIZES + at);
        if (other && (other != size || MEM32(s + S_LAYOUTS + at) != form))
            return 0;
    }
    return 1;
}

/* Returns 0 when this frame cannot be decoded. */
static int update_session(const struct frame *f, struct past *p)
{
    u32 s = map_data(job.session.lo, job.session.hi), slot = msg8(CUR_SLOT) * 4;
    u32 size = (job.width << 16) | job.height, form = (f->stride << 16) | f->height;
    u32 new_map = (flags() & F_SEGMENTS) && (flags() & F_SEG_MAP) ? 1u : 0u;

    open_session(s, p);
    if (!same_sizes(s, size, form)) {
        MEM32(s + S_SIZES + slot) = SIZE_BAD;
        flush_data();
        return 0;
    }
    MEM32(s + S_SIZES + slot) = size;
    MEM32(s + S_LAYOUTS + slot) = form;
    /* The segment map, once written, stays valid over frames without segments. */
    p->have_map = MEM32(s + S_MAP_VALID) == 1 && MEM32(s + S_SIZE) == size && !independent();
    MEM32(s + S_MAP_VALID) = p->have_map || new_map ? 1u : 0u;
    MEM32(s + S_SIZE) = size;
    MEM32(s + S_FRAMES) = p->frames + 1;
    MEM32(s + S_LAST) = flags() << 16;
    MEM32(s + S_MAPS) = p->maps + new_map;
    flush_data();
    return 1;
}

int vp9_decode(void)
{
    struct frame f;
    struct past p;

    if (!layout_supported(SEPARATE_STORE) || !supported() || !find_frame(&f) ||
        !update_session(&f, &p))
        return 0;
    if (run_engine(&f, p.last, p.frames & 1, p.maps & 1, p.have_map))
        return 1;
    (void)replace_picture(&f, p.last, p.frames & 1, p.maps & 1);
    return 0;
}
