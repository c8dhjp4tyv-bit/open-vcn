// SPDX-License-Identifier: GPL-2.0-only
/* H.264: 4:2:0, 8 bit.  We parse the slice headers, the engine
 * decodes the macroblocks. */
#include "engine.h"

/* Word offsets in rvcn_dec_message_avc_t. */
enum {
    AVC_PROFILE = 0,
    AVC_LEVEL = 1,
    AVC_SPS = 2,
    AVC_PPS = 3,
    AVC_FRAME_NUM = 65,
    AVC_FN_LIST = 66,
    AVC_POC = 82,
    AVC_POC_LIST = 84,
    AVC_CUR_SLOT = 116,
    AVC_MISSING = 279,
    AVC_USED = 280
};
/* Byte offsets. */
enum {
    AVC_CHROMA = 16,
    AVC_DEPTH_Y = 17,
    AVC_DEPTH_C = 18,
    AVC_LOG2_FN = 19,
    AVC_POC_TYPE = 20,
    AVC_LOG2_POC = 21,
    AVC_NUM_REFS = 22,
    AVC_QP = 24,
    AVC_CB_QP = 26,
    AVC_CR_QP = 27,
    AVC_FMO = 28,
    AVC_L0 = 30,
    AVC_L1 = 31,
    AVC_SLOTS = 472
};
enum { SPS_DIRECT_8X8 = 1, SPS_MBAFF = 2, SPS_FRAMES_ONLY = 4, SPS_NO_POC_DELTA = 8 };
enum {
    PPS_T8X8 = 1,
    PPS_REDUNDANT = 2,
    PPS_CONSTRAINED_INTRA = 4,
    PPS_DEBLOCK = 8,
    PPS_WEIGHT_B_SHIFT = 4,
    PPS_WEIGHT_P = 0x40,
    PPS_POC_ORDER = 0x80,
    PPS_CABAC = 0x100
};

enum { SLICE_P = 0, SLICE_B = 1, SLICE_I = 2 };

/* Slice events. */
#define PORT_SLICE_START(x, y) (((y) << 16) | ((x) << 8) | 0x1du)
#define PORT_STOP              0xfu
/* The result has a tag for the next wait.  With a wrong tag the port returns too early. */
#define PORT_SLICE_WAIT(type, tag) (0x1000cu | ((type) << 8) | ((tag) << 12))
#define SLICE_RESULT_ERROR         BIT(31)
#define SLICE_RESULT_NEXT(v)       (((v) >> 13) & 0x3ffffu) /* next macroblock */
#define SLICE_RESULT_TAG(v)        (((v) >> 8) & 0x1fu)
#define H264_SCALING_BYTES         224u

static u32 avc8(u32 n) { return (job.avc[n >> 2] >> ((n & 3u) << 3)) & 255u; }

/* Buffer mode of the units: 0 baseline profile, 1 below level 3.1, 2 above. */
static u32 entropy_mode(void)
{
    if (job.avc[AVC_PROFILE] == 0u)
        return 0;
    return job.avc[AVC_LEVEL] >= 31u ? 2u : 1u;
}

static void enable_units(void)
{
    u32 m = entropy_mode();

    wr(VCN_PARSER_CTRL, 0xff400bu);
    enable_picture_units((m << 6) | CODEC_H264, (m << 10) | CODEC_H264, (m << 6) | CODEC_H264);
    wr(VCN_EVENT_ENABLE, EVENT_SLICE_DONE);
    wr(UVD_JOB_DONE, 0);
}

/* The units share an on-chip buffer.  Each user has a start and size word
 * and a limit word. */
static void setup_line_buffers(void)
{
    static const u32 direct[][3] = {
        { VCN_LINE_A(11), 0x10000000, 0x2806 }, { VCN_LINE_A(12), 0x10000280, 0x1806 },
        { VCN_LINE_A(7), 0x10000400, 0x10006 }, { VCN_LINE_A(8), 0x04001400, 0x4006 },
        { VCN_LINE_A(13), 0x10001800, 0x3606 }, { VCN_LINE_A(14), 0x10001b60, 0x2606 },
        { VCN_LINE_A(15), 0x10001dc0, 0x3006 },
    };
    static const u32 indexed[][4] = {
        { VCN_LINE_E(1), 0x06000038, VCN_LINE_E_SIZE(1), 0x6006 },
        { 0x12, 0x10000638, 0x1a, 0x3c06 },
        { VCN_LINE_F(5), 0x06000000, VCN_LINE_F_SIZE(5), 0x6006 },
        { VCN_LINE_F(6), 0x0e000600, VCN_LINE_F_SIZE(6), 0xe006 },
    };
    u32 i;

    wr(VCN_BUFFER_CTRL, 2);
    for (i = 0; i < 7u; i++) {
        wr(direct[i][0], direct[i][1]);
        wr(direct[i][0] + 16u, direct[i][2]);
    }
    wr(VCN_LINE_B(4), 0x40010000u);
    wr(VCN_LINE_B_SIZE(4), 0x4006u);
    wr(VCN_LINE_B(3), 0x40010800u);
    wr(VCN_LINE_B_SIZE(3), 0x4006u);
    wr(VCN_LINE_B(5), 0x40001000u);
    wr(VCN_LINE_B_SIZE(5), 0x1006u);
    wr(VCN_LINE_B(8), 0x0e001100u);
    wr(VCN_LINE_B_SIZE(8), 0xe006u);
    wr(VCN_LINE_C(6), 0x0e010000u);
    wr(VCN_LINE_C_SIZE(6), 0x1c6u);
    for (i = 0; i < 4u; i++) {
        wr(VCN_BUFFER_INDEX, indexed[i][0]);
        wr(VCN_BUFFER_DATA, indexed[i][1]);
        wr(VCN_BUFFER_INDEX, indexed[i][2]);
        wr(VCN_BUFFER_DATA, indexed[i][3]);
    }
}

/* Units that this codec needs. */
#define CLOCKS                                                                                     \
    (SUVD_SRE | SUVD_SIT | SUVD_SMP | SUVD_SCM | SUVD_SDB | SUVD_SRE_H264 | SUVD_SIT_H264 |        \
     SUVD_SCM_H264 | SUVD_SDB_H264 | SUVD_SCLR | SUVD_UVD_SC)

static void begin_picture(void)
{
    static const u32 unused[] = {
        VCN_UNKNOWN_38B, VCN_UNKNOWN_9E8, VCN_UNKNOWN_9ED, VCN_UNKNOWN_9E9, VCN_UNKNOWN_9EA,
        VCN_UNKNOWN_9EE, VCN_UNKNOWN_9EB, VCN_UNKNOWN_9EC, VCN_UNKNOWN_51C,
    };
    u32 i;

    begin_common(CODEC_H264, SUVD_ALL & ~CLOCKS);
    if (job.fresh) { /* the reader needs one dry start */
        wr(VCN_PARSER_CTRL, 0xff402bu);
        start_reader();
        clocks_ready();
        reset_units();
        clear_events();
        soft_reset(SOFT_RESET_LBSI);
        wr(UVD_CGC_CTRL, CGC_DYN_CLOCK_MODE);
        setup_bitstream();
        job.fresh = 0;
    }
    setup_surfaces(); /* a reset clears these registers */
    for (i = 0; i < sizeof(unused) / 4u; i++)
        wr(unused[i], 0);
    wr(VCN_UNKNOWN_400, 0x25df8u); /* ? */
    wr(VCN_UNKNOWN_433, 0x615f8u);
    wr(VCN_SAMPLE_FORMAT_3AA, 0x300bu);
    wr(VCN_SAMPLE_FORMAT_39F, 0x300bu);
    wr(VCN_UNKNOWN_54E, 0x101c60bu);
    wr(VCN_SOURCE_PITCH, 0x1bu);
    wr(VCN_UNKNOWN_4F8, 0x840u);
    enable_units();
    clocks_ready();
    start_reader();
    setup_line_buffers();
}

/* What the picture is.  A field is a picture of half the height. */
enum { FRAME = 0, TOP = 1, BOTTOM = 2 };
static volatile struct {
    u32 part, mbaff, mbs;
} pic;

/* poc: top, poc2: bottom, key: for the order.  used: bit 0 top, bit 1 bottom. */
struct ref {
    int num;
    u32 poc, poc2;
    int key;
    u32 slot, lt, missing, used;
};
static volatile struct ref refs[16];
static volatile u32 slice_tag;
static volatile u32 nrefs;
static volatile u32 last_slot;   /* highest picture number in use */
static volatile u32 list[2][33]; /* index into refs, bits 8 and 9: TOP or BOTTOM */
static volatile u32 list_count[2];
static volatile u32 list_len[2];

/* The store has room for up to 17 pictures, but an application may number them higher
 * (FFmpeg goes up to 17).  A number without a place of its own gets a free one.  The places are
 * kept in the session buffer, a byte for each number. */
#define PLACES      8u
#define STORE_SLOTS 17u
#define NUMBERS     32u

static void find_places(u32 room)
{
    u32 place[NUMBERS], s, i, k, cur = job.avc[AVC_CUR_SLOT] & 0x7fu, taken = 0, live = 0;

    if (!(job.session.lo | job.session.hi) || cur >= NUMBERS)
        return;
    s = map_data(job.session.lo, job.session.hi) + PLACES;
    for (i = 0; i < NUMBERS; i++)
        place[i] = (MEM32(s + (i & ~3u)) >> ((i & 3u) << 3)) & 255u;
    for (i = 0; i < nrefs; i++) {
        if (!refs[i].missing && refs[i].slot < NUMBERS)
            live |= 1u << refs[i].slot;
    }
    for (i = 0; i < NUMBERS; i++) { /* 0: none, else the place + 1 */
        if (!(live >> i & 1u) || place[i] > room || (place[i] && (taken >> (place[i] - 1u) & 1u)))
            place[i] = 0;
        if (place[i])
            taken |= 1u << (place[i] - 1u);
    }
    for (i = 0; i <= NUMBERS; i++) { /* the current picture comes last */
        u32 n = i < NUMBERS ? i : cur;

        if (place[n] || (i < NUMBERS && !(live >> n & 1u)))
            continue;
        k = n;
        if (k >= room || (taken >> k & 1u)) {
            for (k = 0; k < STORE_SLOTS - 1u && (taken >> k & 1u); k++)
                ;
        }
        place[n] = k + 1u;
        taken |= 1u << k;
    }
    for (i = 0; i < NUMBERS; i += 4u)
        MEM32(s + i) = place[i] | place[i + 1u] << 8 | place[i + 2u] << 16 | place[i + 3u] << 24;
    flush_data();

    job.avc[AVC_CUR_SLOT] = last_slot = place[cur] - 1u;
    for (i = 0; i < nrefs || i == 0u; i++) {
        k = refs[i].slot;
        refs[i].slot = k < NUMBERS && place[k] ? place[k] - 1u : last_slot;
    }
    for (i = 0; i < nrefs; i++) {
        if (refs[i].slot > last_slot)
            last_slot = refs[i].slot;
    }
}

static void load_refs(u32 max_fn)
{
    u32 i, id;
    int fn;

    nrefs = 0;
    last_slot = job.avc[AVC_CUR_SLOT];
    for (i = 0; i < 16u; i++) {
        volatile struct ref *r = &refs[nrefs];

        id = avc8(AVC_SLOTS + i);
        /* A frame that a gap in frame_num stands for was never decoded, but
         * takes a place in the lists of P slices. */
        r->missing = (job.avc[AVC_MISSING] >> i) & 1u;
        if (!r->missing && (id == 0xffu || !((job.avc[AVC_USED] >> (i << 1)) & 3u)))
            continue;
        if (id == 0xffu)
            id = job.avc[AVC_CUR_SLOT] & 0x7fu;
        fn = (int)job.avc[AVC_FN_LIST + i];
        r->lt = id >> 7;
        r->slot = id & 0x7fu;
        if (r->slot > last_slot)
            last_slot = r->slot;
        if (!r->lt && fn > (int)job.avc[AVC_FRAME_NUM])
            fn -= (int)max_fn;
        r->num = fn;
        r->used = r->missing ? 3u : (job.avc[AVC_USED] >> (i << 1)) & 3u;
        r->poc = job.avc[AVC_POC_LIST + (i << 1)];
        r->poc2 = job.avc[AVC_POC_LIST + (i << 1) + 1u];
        r->key = (int)r->poc2 < (int)r->poc ? (int)r->poc2 : (int)r->poc;
        if (r->slot == job.avc[AVC_CUR_SLOT]) /* the first field of this frame */
            r->key = (int)(r->used == 2u ? r->poc2 : r->poc);
        nrefs++;
    }
    if (nrefs == 0u) { /* a list entry must name something */
        refs[0].slot = job.avc[AVC_CUR_SLOT] & 0x7fu;
        refs[0].num = refs[0].key = 0;
        refs[0].poc = refs[0].poc2 = refs[0].lt = refs[0].missing = 0;
        refs[0].used = 3;
    }
}

/* Sort key order: smaller first.  Long-term pictures always come last. */
static int sorts_before(u32 a, u32 b, u32 mode, int cur)
{
    const volatile struct ref *x = &refs[a], *y = &refs[b];
    int fx, fy;

    if (x->lt != y->lt)
        return x->lt < y->lt;
    if (x->lt)
        return x->num < y->num;
    if (mode == 0u)
        return x->num > y->num; /* P: newest picture first */
    /* B list 0: past pictures, nearest first, then future ones.  The first field
     * of the same frame can have the same count and is past. */
    fx = mode == 1u ? x->key <= cur : x->key > cur;
    fy = mode == 1u ? y->key <= cur : y->key > cur;
    if (fx != fy)
        return fx;
    if (fx == (mode == 1u))
        return x->key > y->key;
    return x->key < y->key;
}

/* A field takes its references from the fields of the frames in the list: in
 * turn one of its own parity and one of the other, long-term ones apart. */
static u32 split_fields(u32 l, u32 frames)
{
    u32 from[16], i, n = 0, lt;

    for (i = 0; i < frames; i++)
        from[i] = list[l][i];
    for (lt = 0; lt < 2u; lt++) {
        u32 at[2] = { 0, 0 }, turn = 0;

        for (;;) {
            u32 part = turn ? 3u - pic.part : pic.part;

            while (at[turn] < frames &&
                   (refs[from[at[turn]]].lt != lt || !(refs[from[at[turn]]].used & part)))
                at[turn]++;
            if (at[turn] == frames) { /* only the other parity is left */
                turn ^= 1u;
                part = 3u - part;
                for (i = at[turn]; i < frames && n < 32u; i++) {
                    if (refs[from[i]].lt == lt && (refs[from[i]].used & part))
                        list[l][n++] = from[i] | (part << 8);
                }
                break;
            }
            if (n == 32u)
                break;
            list[l][n++] = from[at[turn]++] | (part << 8);
            turn ^= 1u;
        }
    }
    return n;
}

static void init_list(u32 l, u32 mode, int cur)
{
    u32 i, k, v, n = 0;

    for (i = 0; i < nrefs; i++) {
        if (mode != 0u && refs[i].missing)
            continue;
        if (pic.part == FRAME && refs[i].used != 3u)
            continue;
        for (k = n++; k > 0 && sorts_before(i, list[l][k - 1u], mode, cur); k--)
            list[l][k] = list[l][k - 1u];
        list[l][k] = i;
    }
    if (pic.part != FRAME)
        n = split_fields(l, n);
    list_count[l] = n;
    if (mode == 2u && n > 1u && n == list_count[0]) {
        for (i = 0; i < n; i++) {
            if (list[0][i] != list[1][i])
                break;
        }
        if (i == n) { /* identical lists: swap the first two */
            v = list[1][0];
            list[1][0] = list[1][1];
            list[1][1] = v;
        }
    }
    for (i = n; i < 33u; i++)
        list[l][i] = 0;
}

/* Find the picture with this number.  Fields count twice as fast, and those of
 * the own parity have the odd numbers. */
static u32 find_ref(int number, u32 lt)
{
    u32 i, part = FRAME;

    if (pic.part != FRAME) {
        part = number & 1 ? pic.part : 3u - pic.part;
        number >>= 1;
    }
    for (i = 0; i < nrefs; i++) {
        if (refs[i].lt == lt && refs[i].num == number && (refs[i].used & part) == part)
            return i | (part << 8);
    }
    return 0xffffu;
}

/* ref_pic_list_modification() (8.2.4.3). */
static void modify_list(u32 l, u32 max_fn)
{
    int max = (int)max_fn, cur = (int)job.avc[AVC_FRAME_NUM], pred;
    u32 pos, op, i, k, n;

    if (pic.part != FRAME) {
        max *= 2;
        cur = 2 * cur + 1;
    }
    pred = cur;
    if (u(1u) == 0u)
        return;
    for (pos = 0; pos < 33u; pos++) {
        op = ue();
        if (op > 2u)
            return;
        k = ue();
        if (op < 2u) {
            pred += op ? (int)(k + 1u) : -(int)(k + 1u);
            if (pred < 0)
                pred += max;
            else if (pred >= max)
                pred -= max;
            i = find_ref(pred > cur ? pred - max : pred, 0);
        } else {
            i = find_ref((int)k, 1);
        }
        if (i == 0xffffu || pos >= list_len[l])
            continue;
        for (n = list_len[l]; n > pos; n--)
            list[l][n] = list[l][n - 1u];
        list[l][pos] = i;
        for (k = n = pos + 1u; k <= list_len[l]; k++) {
            if (list[l][k] != i)
                list[l][n++] = list[l][k];
        }
    }
}

static const volatile struct ref *entry(u32 l, u32 i) { return &refs[list[l][i] & 255u]; }
/* Which slots hold two fields that were decoded one by one.  Kept in the
 * session buffer, after the word that is cleared for a new session. */
#define FIELD_SLOTS 4u
static volatile u32 field_slots;

static void load_field_slots(void)
{
    field_slots = job.session.lo | job.session.hi
                      ? MEM32(map_data(job.session.lo, job.session.hi) + FIELD_SLOTS)
                      : 0u;
}

static void save_field_slots(void)
{
    u32 bit = 1u << (job.avc[AVC_CUR_SLOT] & 31u);

    if (!(job.session.lo | job.session.hi))
        return;
    MEM32(map_data(job.session.lo, job.session.hi) + FIELD_SLOTS) =
        pic.part ? field_slots | bit : field_slots & ~bit;
    flush_data();
}

/* Direct blocks take the motion of the first picture in list 1.  It is stored
 * in groups of 4 rows, and the bottom field comes behind the top field.  The
 * picture can be a frame when we decode a field, and the other way round. */
static volatile struct {
    u32 group, at, next, source, kind;
} motion;

/* Bytes of motion for each macroblock. */
static u32 motion_unit(void) { return job.avc[AVC_LEVEL] >= 31u ? 64u : 128u; }

/* First macroblock of the bottom field's motion.  The engine ignores the low 8 bits of
 * the address, so it may be a few macroblocks behind the end of the top field. */
static u32 bottom_start(void)
{
    u32 field = (job.width >> 4) * (job.height >> 4) >> 1, step = 256u / motion_unit();

    return (field + step - 1u) & ~(step - 1u);
}

static void find_motion(u32 first, u32 mx, u32 my, u32 mbw, u32 bottom_mb, int poc)
{
    const volatile struct ref *r = &refs[list[1][0] & 255u];
    u32 part = list[1][0] >> 8, fields = (field_slots >> r->slot) & 1u, row = my, start = 0, at;

    if (pic.part && r->slot == job.avc[AVC_CUR_SLOT])
        fields = 1;
    if (pic.part && !fields) { /* field, from a frame */
        row = 2u * my;
        motion.group = (row & ~3u) * mbw;
        if (job.avc[AVC_SPS] & SPS_MBAFF) {
            motion.at = 2u * first - motion.group;
            motion.next = motion.at + 1u;
            motion.source = 0x26;
            motion.kind = 0x14u | part;
        } else {
            motion.at = row * mbw + mx - motion.group;
            motion.next = motion.at + mbw;
            motion.source = 0x24;
            motion.kind = 4u | part;
        }
        return;
    }
    if (pic.part) { /* field, from a field */
        start = part == BOTTOM ? bottom_mb : 0u;
        motion.source = 0x20u | (part & 2u);
        motion.kind = part;
    } else if (fields) { /* frame, from the field that is nearer in time */
        int top = (int)r->poc - poc, bottom = (int)r->poc2 - poc;

        row >>= 1;
        top = top < 0 ? -top : top;
        bottom = bottom < 0 ? -bottom : bottom;
        if (!pic.mbaff && top >= bottom)
            start = bottom_mb;
        motion.source = pic.mbaff ? 0x0fu : top < bottom ? 8u : 0x0au;
        motion.kind = 0;
    } else {
        motion.source = pic.mbaff ? 0x11u : 0x0cu;
        motion.kind = pic.mbaff ? 0x14u : 4u;
    }
    motion.group = start + (row & ~3u) * mbw;
    at = pic.mbaff && !fields ? first : start + row * mbw + mx;
    motion.at = at - motion.group;
    motion.next = motion.at + (!pic.mbaff ? 0u : fields ? bottom_mb : 1u);
}

/* Bit 7 marks a long-term picture: direct blocks do not scale the motion to it (8.4.1.2.3). */
static u32 entry_word(u32 l, u32 i)
{
    return entry(l, i)->slot | (list[l][i] >> 8 << 5) | (entry(l, i)->lt << 7);
}

static u32 poc_word(u32 poc) { return ((poc + 1u) & 0x7fffffffu) | 0x80000000u; }

/* Prediction weights: value pairs in the order the engine table wants. */
static volatile u32 weight[2][32][2];

static u32 pack9(u32 y, u32 u, u32 v)
{
    return (y & 0x1ffu) | ((u & 0x1ffu) << 9) | ((v & 0x1ffu) << 18);
}

static u32 read_weights(u32 lists)
{
    u32 ld = ue(), cd = ue(), l, i;

    ld &= 7u;
    cd &= 7u;
    for (l = 0; l < lists; l++) {
        for (i = 0; i < list_len[l]; i++) {
            u32 wy = 1u << ld, wu = 1u << cd, wv = wu, oy = 0, ou = 0, ov = 0;

            if (u(1u)) {
                wy = se();
                oy = se();
            }
            if (u(1u)) {
                wu = se();
                ou = se();
                wv = se();
                ov = se();
            }
            weight[l][i][0] = pack9(wy, wu, wv);
            weight[l][i][1] = pack9(oy, ou, ov);
        }
    }
    return (ld << 1) | (cd << 4);
}

/* Damaged data can stop the engine in the middle of a slice, and the port that
 * waits for the end would never return.  Wait for the event first, as long as
 * the engine moves on. */
static int slice_ends(void)
{
    u32 n, at, last = 0xffffffffu;

    for (n = 0; n < 100000u; n++) {
        if (rd(VCN_EVENT_STATUS) & EVENT_SLICE_DONE)
            return 1;
        at = rd(VCN_PARSER_POSITION);
        if (at != last) {
            last = at;
            n = 0;
        }
    }
    return 0;
}

/* The last slice ended early.  The deblocking unit waits for the rest of the
 * row, so give it empty macroblocks. */
static void finish_row(void)
{
    u32 mbw = job.width >> 4, row, mode_5, mode_6, x;

    (void)vcpu_port(PORT_STOP, 0);
    (void)wait_clear(VCN_DEBLOCK_STATUS);
    (void)memory_idle();
    row = (rd(VCN_PARSER_POSITION) >> 16) & 0xffu;
    mode_5 = rd(VCN_MV_CTRL);
    mode_6 = rd(VCN_DEBLOCK_CTRL);
    wr(VCN_MV_CTRL, mode_5 | 0x80000000u);
    wr(VCN_MV_CTRL, mode_5);
    wr(VCN_MV_COL_SOURCE, rd(VCN_MV_COL_SOURCE) | 0x40u);
    wr(VCN_DEBLOCK_CTRL, mode_6 | 0x2000u);
    wr(VCN_DEBLOCK_MODE, 8);
    for (x = 0; x < mbw; x++)
        wr(VCN_DEBLOCK_PUT, (row << 8) | x | (x + 1u == mbw ? 0x80000000u : 0u));
    (void)wait_set(VCN_EVENT_STATUS, EVENT_SLICE_DONE);
    wr(VCN_EVENT_ACK, EVENT_SLICE_DONE);
    (void)wait_clear(VCN_DEBLOCK_STATUS);
    wr(VCN_DEBLOCK_CTRL, mode_6);
    wr(VCN_DEBLOCK_MODE, 0);
    wr(VCN_DEBLOCK_SIZE, 0);
    wr(VCN_DEBLOCK_RESTART, 1);
    wr(VCN_DEBLOCK_RESTART, 0);
}

/* What we know of a slice.  `spatial` and `lost` stay from slice to slice. */
struct slice {
    u32 index, nal, first, type;
    u32 lists;          /* reference lists: P has 1, B has 2 */
    u32 weights, denom; /* WEIGHTS_* */
    u32 spatial;        /* direct blocks take their motion from their neighbours */
    u32 cabac_init, qp;
    u32 no_deblock;
    int alpha, beta, poc;
    u32 x, y; /* first macroblock */
    u32 lost; /* macroblocks are missing before this slice */
};

enum { WEIGHTS_NONE = 0, WEIGHTS_IMPLICIT = 1, WEIGHTS_EXPLICIT = 3 };
enum { NAL_SLICE = 1, NAL_IDR = 5 };
#define NO_SLICE 0xffffffffu

static u32 nal_type(const struct slice *s) { return s->nal & 31u; }
static u32 is_reference(const struct slice *s) { return s->nal & 0x60u; }
static u32 blocks_wide(void) { return job.width >> 4; }
static u32 blocks_high(void) { return job.height >> (pic.part == FRAME ? 4 : 5); }

/* Bytes that one picture takes in the store. */
static u32 picture_size(void) { return job.dpb_pitch * job.height * 3u / 2u; }

/* Motion data that is kept for later B pictures.  Baseline has none; from level
 * 3.1 on the stream may not use small partitions. */
static u32 motion_size(void)
{
    u32 blocks = blocks_wide() * (job.height >> 4);

    if (job.avc[AVC_PROFILE] == 0u)
        return 0;
    return (blocks * (job.avc[AVC_LEVEL] >= 31u ? 128u : 192u) + 255u) & ~255u;
}

/* Skip everything that is no slice. */
static int find_slice(struct slice *s)
{
    u32 k, i;

    for (k = 0; k < 64u; k++) {
        if (!wait_set(VCN_READER_STATUS, READER_READY))
            return 0;
        for (i = 0; vcpu_port(PORT_NAL_READY, 0u) == 0u; i++) {
            if (i > 2000u) {
                if (s->index != 0u)
                    finish_row();
                return 0;
            }
        }
        s->nal = u(8u);
        if (nal_type(s) == NAL_IDR || nal_type(s) == NAL_SLICE)
            return 1;
    }
    return 0;
}

static void setup_deblock_size(void)
{
    wr(VCN_DEBLOCK_BLOCKS, 0x200000u | DEBLOCK_ROWS(blocks_high()) | DEBLOCK_COLS(blocks_wide()));
}

/* The engine wants the size before the rest of the first header is read. */
static void setup_size(void)
{
    u32 pps = job.avc[AVC_PPS], w = job.width, h = job.height, mbw = w >> 4, mbh = h >> 4;

    pic.part = FRAME;
    wr(VCN_RESIDUAL_PITCH, job.dpb_pitch);
    setup_deblock_size();
    wr(VCN_UNKNOWN_40B, 1u);
    wr(VCN_RESIDUAL_SIZE, 0x80000000u | (h << 16) | w);
    wr(VCN_MV_SIZE, (mbh << 9) | mbw);
    wr(VCN_MV_BLOCKS, mbw * mbh);
    wr(VCN_INTER_PITCH, (h << 16) | job.dpb_pitch);
    wr(VCN_H264_PICTURE, (mbw << 8) | (pps & PPS_CABAC ? 1u : 0u));
    wr(VCN_INTRA_MODE, pps & PPS_CONSTRAINED_INTRA ? INTRA_CONSTRAINED : 0u);
}

/* The first part of slice_header() (7.3.3), up to what tells frame and field apart. */
static int read_slice_start(struct slice *s, u32 next)
{
    u32 sps = job.avc[AVC_SPS];

    s->first = ue();
    s->type = ue();
    if (s->type >= 5u)
        s->type -= 5u;
    (void)ue(); /* pic_parameter_set_id */
    if (s->first >= blocks_wide() * (job.height >> 4) || s->type > SLICE_I)
        return 0;
    if (s->index == 0u)
        setup_size();
    (void)u(avc8(AVC_LOG2_FN) + 4u); /* frame_num */
    pic.part = FRAME;
    if (!(sps & SPS_FRAMES_ONLY) && u(1u))
        pic.part = u(1u) ? BOTTOM : TOP;
    pic.mbaff = pic.part == FRAME && !(sps & SPS_FRAMES_ONLY) && (sps & SPS_MBAFF);
    if (pic.part != FRAME)
        setup_deblock_size();
    pic.mbs = blocks_wide() * blocks_high();
    if (pic.mbaff) /* the header counts pairs of macroblocks */
        s->first <<= 1;
    if (s->first >= pic.mbs || s->first < next) /* no arbitrary order */
        return 0;
    if (s->first != next)
        s->lost = 1;
    return 1;
}

static void setup_part(struct slice *s)
{
    int top = (int)job.avc[AVC_POC], bottom = (int)job.avc[AVC_POC + 1u];

    s->poc = pic.part == BOTTOM || (pic.part == FRAME && bottom < top) ? bottom : top;
    wr(VCN_RECON_FIELD, pic.part == FRAME ? 0u : pic.part == TOP ? 2u : 0x102u);
    wr(VCN_LINE_A(7), pic.mbaff ? 0x10000400u : 0x08000400u);
}

/* The driver has these numbers already. */
static void skip_order_count(void)
{
    u32 more = (job.avc[AVC_PPS] & PPS_POC_ORDER) && pic.part == FRAME;

    if (avc8(AVC_POC_TYPE) == 0u) {
        (void)u(avc8(AVC_LOG2_POC) + 4u); /* pic_order_cnt_lsb */
        if (more)
            (void)se();
    } else if (avc8(AVC_POC_TYPE) == 1u && !(job.avc[AVC_SPS] & SPS_NO_POC_DELTA)) {
        (void)se();
        if (more)
            (void)se();
    }
}

static int read_lists(struct slice *s)
{
    u32 l;

    s->lists = s->type == SLICE_P ? 1u : s->type == SLICE_B ? 2u : 0u;
    if (s->type == SLICE_B)
        s->spatial = u(1u);
    list_len[0] = avc8(AVC_L0) + 1u;
    list_len[1] = avc8(AVC_L1) + 1u;
    if (s->lists != 0u && u(1u)) {
        list_len[0] = ue() + 1u;
        if (s->lists == 2u)
            list_len[1] = ue() + 1u;
    }
    if (list_len[0] > 32u || list_len[1] > 32u)
        return 0;
    if (s->lists != 0u) {
        init_list(0u, s->type, s->poc);
        if (s->lists == 2u)
            init_list(1u, 2u, s->poc);
        for (l = 0; l < s->lists; l++)
            modify_list(l, 1u << (avc8(AVC_LOG2_FN) + 4u));
    }
    return 1;
}

static void read_weighting(struct slice *s)
{
    u32 pps = job.avc[AVC_PPS], bipred = (pps >> PPS_WEIGHT_B_SHIFT) & 3u;

    s->weights = WEIGHTS_NONE;
    s->denom = 0;
    if ((s->type == SLICE_P && (pps & PPS_WEIGHT_P)) || (s->type == SLICE_B && bipred == 1u)) {
        s->weights = WEIGHTS_EXPLICIT;
        s->denom = read_weights(s->lists);
    } else if (s->type == SLICE_B && bipred == 2u) {
        s->weights = WEIGHTS_IMPLICIT;
        s->denom = (5u << 1) | (5u << 4);
    }
}

/* dec_ref_pic_marking() is work for the driver. */
static void skip_marking(const struct slice *s)
{
    u32 i, op;

    if (!is_reference(s))
        return;
    if (nal_type(s) == NAL_IDR) {
        (void)u(1u);
        (void)u(1u);
        return;
    }
    if (!u(1u))
        return;
    for (i = 0; i < 64u; i++) {
        op = ue();
        if (op == 0u || op > 6u)
            break;
        if (op != 5u)
            (void)ue();
        if (op == 3u)
            (void)ue();
    }
}

/* The rest of slice_header(). */
static int read_slice_header(struct slice *s)
{
    u32 pps = job.avc[AVC_PPS];

    if (nal_type(s) == NAL_IDR)
        (void)ue(); /* idr_pic_id */
    skip_order_count();
    if (pps & PPS_REDUNDANT)
        (void)ue(); /* redundant_pic_cnt */
    if (!read_lists(s))
        return 0;
    read_weighting(s);
    skip_marking(s);
    s->cabac_init = s->no_deblock = 0;
    s->alpha = s->beta = 0;
    if ((pps & PPS_CABAC) && s->type != SLICE_I)
        s->cabac_init = ue();
    s->qp = 26u + se() + (u32)(int)(signed char)avc8(AVC_QP);
    if (pps & PPS_DEBLOCK) {
        s->no_deblock = ue();
        if (s->no_deblock != 1u) {
            s->alpha = (int)se();
            s->beta = (int)se();
        }
    }
    if (s->cabac_init > 2u || s->qp > 51u)
        return 0;
    if (pic.mbaff) {
        s->x = (s->first >> 1) % blocks_wide();
        s->y = 2u * ((s->first >> 1) / blocks_wide());
    } else {
        s->x = s->first % blocks_wide();
        s->y = s->first / blocks_wide();
    }
    return 1;
}

/* Once for each picture. */
static void setup_picture(void)
{
    u32 sps = job.avc[AVC_SPS], pitch = job.dpb_pitch, at = job.avc[AVC_CUR_SLOT] * picture_size();

    wr(VCN_UNKNOWN_531, 0u);
    wr(VCN_INPUT_FORMAT, 0x26u);
    load_table(H264_SCALING_BYTES, 0x9326u);
    wr(VCN_DEBLOCK_SIZE, 0u);
    wr(VCN_PARSER_CTRL, 0x00ff400bu);
    wr(VCN_DPB_LUMA_OFFSET, at);
    wr(VCN_DPB_CHROMA_OFFSET, at + pitch * job.height);
    wr(VCN_DPB_PITCH, (((pitch >> 1) - 1u) << 16) | (pitch - 1u));
    /* direct blocks can take their motion from the corners of 8x8 blocks */
    wr(VCN_INTER_SIZE, (sps & SPS_DIRECT_8X8 ? 0x50000000u : 0x10000000u) |
                           (sps & SPS_FRAMES_ONLY ? 0x20000000u : 0u) | (blocks_high() << 17) |
                           job.width);
}

static u32 inter_lists(const struct slice *s)
{
    u32 v = 0x04000000u | INTER_L0(list_len[0]) | INTER_WEIGHTS(s->weights);

    v |= pic.part == FRAME ? 0u : pic.part == TOP ? INTER_TOP_FIELD : INTER_BOTTOM_FIELD;
    return s->type == SLICE_B ? v | INTER_L1(list_len[1]) : v;
}

/* Where the reference pictures are, which entry of the lists is which picture, and the
 * order counts. */
static void setup_references(const struct slice *s)
{
    u32 l, i;

    wr(VCN_INTER_LISTS, inter_lists(s));
    wr(VCN_RECON_LAYOUT,
       layout() | (s->type == SLICE_B && !is_reference(s) ? LAYOUT_NOT_REFERENCE : 0u));
    ref_table(REF_TABLE_OFFSETS, 0);
    for (i = 0; i <= last_slot || i <= avc8(AVC_NUM_REFS); i++)
        wr(VCN_REF_TABLE_DATA, i * picture_size());
    for (l = 0; l < s->lists; l++) {
        for (i = 0; i < list_len[l]; i += 2u) {
            u32 a = entry_word(l, i), b = i + 1u < list_len[l] ? entry_word(l, i + 1u) : 0u;

            wr((l ? VCN_REF_LIST1 : VCN_REF_LIST0) + (i >> 1), a | (b << 8));
        }
    }
    ref_table(REF_TABLE_POCS, 0);
    for (l = 0; l < 2u; l++) {
        for (i = 0; l < s->lists && i < list_len[l]; i++) {
            wr(VCN_REF_TABLE_DATA, poc_word(entry(l, i)->poc));
            wr(VCN_REF_TABLE_DATA, poc_word(entry(l, i)->poc2));
        }
        if (l == 0u)
            wr(VCN_REF_TABLE_INDEX, 0x40u);
    }
}

static void setup_weights(const struct slice *s)
{
    u32 l, i, k, implicit = s->weights == WEIGHTS_IMPLICIT;

    if (s->weights == WEIGHTS_NONE)
        return;
    ref_table(REF_TABLE_WEIGHTS, 0);
    for (l = 0; l < 2u; l++) {
        for (i = 0; l < s->lists && i < list_len[l]; i++) {
            for (k = 0; k < (implicit ? 2u : 1u); k++) {
                wr(VCN_REF_TABLE_DATA, implicit ? 0x00804020u : weight[l][i][0]);
                wr(VCN_REF_TABLE_DATA, implicit ? 0u : weight[l][i][1]);
            }
        }
        if (l == 0u)
            wr(VCN_REF_TABLE_INDEX, 0x40u);
    }
}

/* What the units need before the slice starts. */
static void setup_slice(const struct slice *s)
{
    u32 b = s->type == SLICE_B;

    if (s->index == 0u || s->lists != 0u)
        setup_references(s);
    if (s->index == 0u)
        wr(VCN_UNKNOWN_4F8, 0x840u);
    if (job.avc[AVC_PPS] & PPS_CABAC)
        (void)vcpu_port(PORT_CABAC_START, 0u);
    if (b)
        wr(VCN_MOTION_READ_OFFSET,
           entry(1, 0)->slot * motion_size() + motion.group * motion_unit());
    wr(VCN_MV_POSITION, (s->first << 16) | (s->y << 8) | s->x);
    if (b)
        wr(VCN_MV_COL_BLOCK, (motion.next << 14) | motion.at);
    wr(VCN_DEBLOCK_SLICE, s->type | (pic.part << 3) | (pic.mbaff ? 0x40u : 0u));
    wr(VCN_H264_SLICE, H264_SLICE_INDEX(s->index) | H264_SLICE_QP(s->qp) | 0x40u |
                           H264_SLICE_CABAC_INIT(s->cabac_init) |
                           (pic.mbaff ? H264_SLICE_MBAFF : 0u) | s->type);
    wr(VCN_RESIDUAL_SLICE, pic.mbaff ? 1u : 0u);
}

/* Where the motion data of this picture goes. */
static void setup_motion_store(void)
{
    u32 half = pic.part == BOTTOM && motion_size() ? bottom_start() * motion_unit() : 0u;

    wr(VCN_MOTION_WRITE_OFFSET, job.avc[AVC_CUR_SLOT] * motion_size() + half);
    wr(VCN_UNKNOWN_512, 0u);
    wr(VCN_MOTION_WRITE_ROW, 0x7ffu);
    wr(VCN_MOTION_READ_ROW, 0xffu);
}

/* The rest, for which the slice has to be under way. */
static void setup_started_slice(const struct slice *s)
{
    u32 pps = job.avc[AVC_PPS], b = s->type == SLICE_B;

    wr(VCN_H264_PPS, 0x00bf4000u | (job.avc[AVC_SPS] & SPS_DIRECT_8X8 ? H264_PPS_DIRECT_8X8 : 0u) |
                         H264_PPS_BUFFER_MODE(entropy_mode()) | H264_PPS_CB_QP(avc8(AVC_CB_QP)) |
                         H264_PPS_CR_QP(avc8(AVC_CR_QP)) |
                         (pps & PPS_T8X8 ? H264_PPS_TRANSFORM_8X8 : 0u) |
                         (pic.part ? H264_PPS_FIELD : 0u));
    wr(VCN_H264_DEBLOCK, H264_DEBLOCK_IDC(s->no_deblock) | H264_DEBLOCK_BETA((u32)(s->beta * 2)) |
                             H264_DEBLOCK_ALPHA((u32)(s->alpha * 2)));
    wr(VCN_H264_SLICE_QP, 0x40000u | (s->qp << 12) | list_len[0] | (b ? list_len[1] << 6 : 0u));
    wr(VCN_INTER_LISTS, inter_lists(s));
    if (s->index == 0u)
        setup_motion_store();
    wr(VCN_MV_COL_SOURCE,
       b ? motion.source : 0x1eu | (pic.part ? 0x20u : 0u) | (pic.mbaff ? 1u : 0u));
    setup_weights(s);
    wr(VCN_INTER_MODE, s->denom |
                           (((pps >> PPS_WEIGHT_B_SHIFT) & 3u) == 2u ? H264_INTER_IMPLICIT : 0u) |
                           H264_INTER_SPATIAL(s->spatial) | (pic.mbaff ? H264_INTER_MBAFF : 0u));
    wr(VCN_CUR_POC0, poc_word(job.avc[AVC_POC]));
    wr(VCN_CUR_POC1, poc_word(job.avc[AVC_POC + 1u]));
    if (b) {
        wr(VCN_COL_KIND, motion.kind);
        wr(VCN_COL_POC0, poc_word(entry(1, 0)->poc));
        wr(VCN_COL_POC1, poc_word(entry(1, 0)->poc2));
    }
}

/* The scaling lists have arrived: let the engine use them. */
static void take_scaling_lists(void)
{
    u32 v = CODEC_H264 | (entropy_mode() << 10);

    (void)wait_clear(MDM_DMA_STATUS);
    wr(VCN_RESIDUAL_CTRL, v | RESIDUAL_TAKE_LISTS);
    (void)wait_set(VCN_RESIDUAL_STATUS, RESIDUAL_LISTS_TAKEN);
    wr(VCN_RESIDUAL_CTRL, v);
}

/* Wait for the end.  Returns the next macroblock. */
static u32 end_slice(const struct slice *s)
{
    u32 kind = s->type == SLICE_P ? 2u : s->type == SLICE_B ? 4u : 0u, end;

    vcpu_select(PORT_SLICE_WAIT(kind | (pic.mbaff ? 1u : 0u), slice_tag));
    if (!slice_ends())
        return NO_SLICE;
    end = vcpu_result();
    /* Take the event before the next slice is programmed. */
    (void)wait_set(VCN_PARSER_DONE, 1u);
    if (!wait_set(VCN_EVENT_STATUS, EVENT_SLICE_DONE))
        return NO_SLICE;
    wr(VCN_EVENT_ACK, EVENT_SLICE_DONE);
    slice_tag = SLICE_RESULT_TAG(end);
    return end & SLICE_RESULT_ERROR ? NO_SLICE : SLICE_RESULT_NEXT(end);
}

/* One slice.  Returns the next macroblock address, or NO_SLICE. */
static u32 decode_slice(struct slice *s, u32 next)
{
    if (!find_slice(s) || !read_slice_start(s, next))
        return NO_SLICE;
    setup_part(s);
    if (!read_slice_header(s))
        return NO_SLICE;
    if (s->type == SLICE_B)
        find_motion(s->first, s->x, s->y, blocks_wide(), bottom_start(), s->poc);
    wr(VCN_H264_HEIGHT, blocks_high());
    if (s->index == 0u)
        setup_picture();
    else if (!units_idle())
        return NO_SLICE;
    setup_slice(s);
    (void)vcpu_port(PORT_SLICE_START(s->x, s->y), 0u);
    if (!units_idle())
        return NO_SLICE;
    setup_started_slice(s);
    if (s->index == 0u)
        take_scaling_lists();
    return end_slice(s);
}

/* Decode one H.264 frame or field.  Returns 1 when it is complete. */
int h264_decode(void)
{
    struct slice s = { 0 };
    u32 next = 0, index, frame;

    job.width = (job.width + 15u) & ~15u;
    job.height = (job.height + 15u) & ~15u;
    if (job.width < 16u || job.height < 16u || job.width > 4096u || job.height > 4096u ||
        avc8(AVC_CHROMA) != 1u || avc8(AVC_DEPTH_Y) || avc8(AVC_DEPTH_C) || avc8(AVC_FMO) ||
        avc8(AVC_LOG2_FN) > 12u || avc8(AVC_NUM_REFS) > 16u || avc8(AVC_LOG2_POC) > 12u ||
        (!(job.avc[AVC_SPS] & SPS_FRAMES_ONLY) && (job.height & 31u)))
        return 0; /* 4:2:2, 10 bit, FMO */
    if (job.dpb_pitch < job.width || !layout_supported(0))
        return 0; /* surface layout not tested */
    load_refs(1u << (avc8(AVC_LOG2_FN) + 4u));
    frame = picture_size();
    for (index = 0; index < STORE_SLOTS && (index + 1u) * frame <= job.dpb_size; index++)
        ;
    find_places(index);
    if (last_slot >= STORE_SLOTS || (last_slot + 1u) * frame > job.dpb_size)
        return 0;
    if (!(job.avc[AVC_SPS] & SPS_FRAMES_ONLY))
        load_field_slots();
    else
        field_slots = 0;
    begin_picture();
    slice_tag = 0;
    pic.part = FRAME;
    pic.mbs = blocks_wide() * blocks_high();
    for (; s.index < pic.mbs && next < pic.mbs; s.index++)
        next = decode_slice(&s, next);
    if (next == pic.mbs && !units_idle()) /* the last macroblocks are still under way */
        s.lost = 1;
    end_picture();
    if (!(job.avc[AVC_SPS] & SPS_FRAMES_ONLY))
        save_field_slots();
    return next == pic.mbs && !s.lost;
}
