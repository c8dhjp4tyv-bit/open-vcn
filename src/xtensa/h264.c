// SPDX-License-Identifier: GPL-2.0-only
/* H.264: 4:2:0, 8 bit.  We parse the slice headers, the engine
 * decodes the macroblocks. */
#include "engine.h"

/* Word offsets in rvcn_dec_message_avc_t. */
enum { AVC_PROFILE = 0, AVC_LEVEL = 1, AVC_SPS = 2, AVC_PPS = 3, AVC_FRAME_NUM = 65, AVC_FN_LIST = 66,
       AVC_POC = 82, AVC_POC_LIST = 84, AVC_CUR_SLOT = 116, AVC_MISSING = 279, AVC_USED = 280 };
/* Byte offsets. */
enum { AVC_CHROMA = 16, AVC_DEPTH_Y = 17, AVC_DEPTH_C = 18, AVC_LOG2_FN = 19, AVC_POC_TYPE = 20,
       AVC_LOG2_POC = 21, AVC_NUM_REFS = 22, AVC_QP = 24, AVC_CB_QP = 26, AVC_CR_QP = 27, AVC_FMO = 28,
       AVC_L0 = 30, AVC_L1 = 31, AVC_SLOTS = 472 };
enum { SPS_DIRECT_8X8 = 1, SPS_MBAFF = 2, SPS_FRAMES_ONLY = 4, SPS_NO_POC_DELTA = 8 };
enum { PPS_T8X8 = 1, PPS_REDUNDANT = 2, PPS_DEBLOCK = 8, PPS_WEIGHT_B_SHIFT = 4, PPS_WEIGHT_P = 0x40,
       PPS_POC_ORDER = 0x80, PPS_CABAC = 0x100 };

enum { SLICE_P = 0, SLICE_B = 1, SLICE_I = 2 };

/* Slice events. */
#define PORT_SLICE_START(x, y)  (((y) << 16) | ((x) << 8) | 0x1du)
/* Result: bit 31 error, bits 13.. next macroblock, bits 8..12 the tag for
 * the next wait.  With a wrong tag the port returns too early. */
#define PORT_SLICE_WAIT(type, tag) (0x1000cu | ((type) << 8) | ((tag) << 12))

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

    wr(0x402u, 0xff400bu);
    enable_picture_units((m << 6) | 0xbu, (m << 10) | 0xbu, (m << 6) | 0xbu);
    wr(0x5a1u, 0x1000000u);             /* event: slice done */
    wr(R_JOB_DONE, 0);
}

/* The units share an on-chip buffer.  Each user has a start and size word
 * and a limit word. */
static void setup_line_buffers(void)
{
    static const u32 direct[][3] = {
        { 0x2ef, 0x10000000, 0x2806 }, { 0x2f0, 0x10000280, 0x1806 }, { 0x2eb, 0x10000400, 0x10006 },
        { 0x2ec, 0x04001400, 0x4006 }, { 0x2f1, 0x10001800, 0x3606 }, { 0x2f2, 0x10001b60, 0x2606 },
        { 0x2f3, 0x10001dc0, 0x3006 },
    };
    static const u32 indexed[][4] = {
        { 0x11, 0x06000038, 0x19, 0x6006 }, { 0x12, 0x10000638, 0x1a, 0x3c06 },
        { 0x25, 0x06000000, 0x31, 0x6006 }, { 0x26, 0x0e000600, 0x32, 0xe006 },
    };
    u32 i;

    wr(0x33fu, 2);
    for (i = 0; i < 7u; i++) {
        wr(direct[i][0], direct[i][1]);
        wr(direct[i][0] + 16u, direct[i][2]);
    }
    wr(0x308u, 0x40010000u); wr(0x314u, 0x4006u);
    wr(0x307u, 0x40010800u); wr(0x313u, 0x4006u);
    wr(0x309u, 0x40001000u); wr(0x315u, 0x1006u);
    wr(0x30cu, 0x0e001100u); wr(0x318u, 0xe006u);
    wr(0x322u, 0x0e010000u); wr(0x32au, 0x1c6u);
    for (i = 0; i < 4u; i++) {
        wr(0x33cu, indexed[i][0]); wr(0x33du, indexed[i][1]);
        wr(0x33cu, indexed[i][2]); wr(0x33du, indexed[i][3]);
    }
}

static void begin_picture(void)
{
    static const u32 unused[] = { 0x38b, 0x9e8, 0x9ed, 0x9e9, 0x9ea, 0x9ee, 0x9eb, 0x9ec, 0x51c };
    u32 i;

    begin_common(0xbu, 0x1ff9540u);
    if (job.fresh) {                    /* the reader needs one dry start */
        wr(0x402u, 0xff402bu);
        start_reader();
        clocks_ready();
        reset_units();
        clear_events();
        soft_reset(2u);
        wr(R_CGC_CTRL, 1);
        setup_bitstream();
        job.fresh = 0;
    }
    setup_surfaces();                   /* a reset clears these registers */
    for (i = 0; i < sizeof(unused) / 4u; i++)
        wr(unused[i], 0);
    wr(0x400u, 0x25df8u);               /* ? */
    wr(0x433u, 0x615f8u);
    wr(0x3aau, 0x300bu);
    wr(0x39fu, 0x300bu);
    wr(0x54eu, 0x101c60bu);
    wr(0x360u, 0x1bu);
    wr(0x4f8u, 0x840u);
    enable_units();
    clocks_ready();
    start_reader();
    setup_line_buffers();
}

/* What the picture is.  A field is a picture of half the height. */
enum { FRAME = 0, TOP = 1, BOTTOM = 2 };
static volatile struct { u32 part, mbaff, mbs; } pic;

/* poc: top, poc2: bottom, key: for the order.  used: bit 0 top, bit 1 bottom. */
struct ref { int num; u32 poc, poc2; int key; u32 slot, lt, missing, used; };
static volatile struct ref refs[16];
static volatile u32 slice_tag;
static volatile u32 nrefs;
static volatile u32 last_slot;              /* highest picture number in use */
static volatile u32 list[2][33];           /* index into refs, bits 8 and 9: TOP or BOTTOM */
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
    for (i = 0; i < NUMBERS; i++) {         /* 0: none, else the place + 1 */
        if (!(live >> i & 1u) || place[i] > room || (place[i] && (taken >> (place[i] - 1u) & 1u)))
            place[i] = 0;
        if (place[i])
            taken |= 1u << (place[i] - 1u);
    }
    for (i = 0; i <= NUMBERS; i++) {        /* the current picture comes last */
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
        if (r->slot == job.avc[AVC_CUR_SLOT])   /* the first field of this frame */
            r->key = (int)(r->used == 2u ? r->poc2 : r->poc);
        nrefs++;
    }
    if (nrefs == 0u) {                  /* a list entry must name something */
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
        return x->num > y->num;     /* P: newest picture first */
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

            while (at[turn] < frames && (refs[from[at[turn]]].lt != lt || !(refs[from[at[turn]]].used & part)))
                at[turn]++;
            if (at[turn] == frames) {   /* only the other parity is left */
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
        if (i == n) {              /* identical lists: swap the first two */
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
    field_slots = job.session.lo | job.session.hi ? MEM32(map_data(job.session.lo, job.session.hi) + FIELD_SLOTS) : 0u;
}

static void save_field_slots(void)
{
    u32 bit = 1u << (job.avc[AVC_CUR_SLOT] & 31u);

    if (!(job.session.lo | job.session.hi))
        return;
    MEM32(map_data(job.session.lo, job.session.hi) + FIELD_SLOTS) = pic.part ? field_slots | bit : field_slots & ~bit;
    flush_data();
}

/* Direct blocks take the motion of the first picture in list 1.  It is stored
 * in groups of 4 rows, and the bottom field comes behind the top field.  The
 * picture can be a frame when we decode a field, and the other way round. */
static volatile struct { u32 group, at, next, source, kind; } motion;

/* The engine ignores the low 8 bits of the address of a field, so the bottom field
 * may start a few macroblocks later than the top field ends. */
static u32 bottom_start(u32 field_mbs, u32 mb_bytes)
{
    u32 step = 256u / mb_bytes;

    return (field_mbs + step - 1u) & ~(step - 1u);
}

static void find_motion(u32 first, u32 mx, u32 my, u32 mbw, u32 bottom_mb, int poc)
{
    const volatile struct ref *r = &refs[list[1][0] & 255u];
    u32 part = list[1][0] >> 8, fields = (field_slots >> r->slot) & 1u, row = my, start = 0, at;

    if (pic.part && r->slot == job.avc[AVC_CUR_SLOT])
        fields = 1;
    if (pic.part && !fields) {                          /* field, from a frame */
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
    if (pic.part) {                                     /* field, from a field */
        start = part == BOTTOM ? bottom_mb : 0u;
        motion.source = 0x20u | (part & 2u);
        motion.kind = part;
    } else if (fields) {                                /* frame, from the field that is nearer in time */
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
static u32 entry_word(u32 l, u32 i) { return entry(l, i)->slot | (list[l][i] >> 8 << 5) | (entry(l, i)->lt << 7); }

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
        if (rd(0x5a2u) & 0x1000000u)
            return 1;
        at = rd(0x430u);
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

    (void)vcpu_port(0xfu, 0);
    (void)wait_clear(0x543u);
    (void)memory_idle();
    row = (rd(0x430u) >> 16) & 0xffu;
    mode_5 = rd(0x502u);
    mode_6 = rd(0x542u);
    wr(0x502u, mode_5 | 0x80000000u);
    wr(0x502u, mode_5);
    wr(0x514u, rd(0x514u) | 0x40u);
    wr(0x542u, mode_6 | 0x2000u);
    wr(0x554u, 8);
    for (x = 0; x < mbw; x++)
        wr(0x54cu, (row << 8) | x | (x + 1u == mbw ? 0x80000000u : 0u));
    (void)wait_set(0x5a2u, 0x1000000u);
    wr(0x5a3u, 0x1000000u);
    (void)wait_clear(0x543u);
    wr(0x542u, mode_6);
    wr(0x554u, 0);
    wr(0x545u, 0);
    wr(0x558u, 1);
    wr(0x558u, 0);
}

/* One slice.  Returns the next macroblock address, or 0xffffffff. */
static u32 decode_slice(u32 index, u32 next, u32 *spatial, u32 *lost)
{
    u32 pps = job.avc[AVC_PPS], w = job.width, h = job.height;
    u32 mbw = w >> 4, mbh = h >> 4, mbs = mbw * mbh, sps = job.avc[AVC_SPS];
    u32 stride = job.dpb_pitch, fsize = stride * h * 3u / 2u, cur = job.avc[AVC_CUR_SLOT];
    /* Motion data per macroblock, kept for later B pictures.  Baseline has
     * none; from level 3.1 on the stream may not use small partitions. */
    u32 mvsize = job.avc[AVC_PROFILE] == 0u ? 0u : (mbs * (job.avc[AVC_LEVEL] >= 31u ? 128u : 192u) + 255u) & ~255u;
    u32 max_fn = 1u << (avc8(AVC_LOG2_FN) + 4u);
    u32 mvunit = job.avc[AVC_LEVEL] >= 31u ? 64u : 128u;
    u32 bottom_mb = bottom_start(mbs >> 1, mvunit);
    u32 direct_8x8 = sps & SPS_DIRECT_8X8;  /* direct blocks take motion from corners */
    u32 cabac = (pps >> 8) & 1u, wp = (pps >> 6) & 1u, wb = (pps >> 4) & 3u;
    u32 nal = 0, first, type, idr, i, k, l, lists, idc = 0, qp, dbk = 0, denom = 0;
    u32 mode, explicit_w, implicit_w, mx, my, end;
    int alpha = 0, beta = 0, poc = (int)job.avc[AVC_POC];

    for (k = 0; k < 64u; k++) {              /* skip what is no slice */
        if (!wait_set(0x406u, 0x3fc00000u))
            return 0xffffffffu;
        for (i = 0; vcpu_port(PORT_NAL_READY, 0u) == 0u; i++) {
            if (i > 2000u) {
                if (index != 0u)
                    finish_row();
                return 0xffffffffu;
            }
        }
        nal = u(8u);
        if ((nal & 31u) == 5u || (nal & 31u) == 1u)
            break;
    }
    if (k == 64u)
        return 0xffffffffu;
    idr = (nal & 31u) == 5u;
    first = ue();
    type = ue();
    if (type >= 5u)
        type -= 5u;
    (void)ue();                              /* pps id */
    if (first >= mbs || type > 2u)
        return 0xffffffffu;
    if (index == 0u) {
        wr(0x484u, stride);
        wr(0x549u, 0x200000u | ((mbh - 1u) << 12) | ((mbw - 1u) << 4));
        wr(0x40bu, 1u);
        wr(0x486u, 0x80000000u | (h << 16) | w);
        wr(0x513u, (mbh << 9) | mbw);
        wr(0x527u, mbs);
        wr(0x4c6u, (h << 16) | stride);
        wr(0x40cu, (mbw << 8) | cabac);
        wr(0x487u, (pps >> 2) & 1u);        /* constrained intra prediction */
    }
    (void)u(avc8(AVC_LOG2_FN) + 4u);                 /* frame_num */
    pic.part = FRAME;
    if (!(sps & SPS_FRAMES_ONLY) && u(1u))
        pic.part = u(1u) ? BOTTOM : TOP;
    pic.mbaff = pic.part == FRAME && !(sps & SPS_FRAMES_ONLY) && (sps & SPS_MBAFF);
    if (pic.part != FRAME) {
        mbh >>= 1;
        mbs >>= 1;
        wr(0x549u, 0x200000u | ((mbh - 1u) << 12) | ((mbw - 1u) << 4));
    }
    pic.mbs = mbs;
    if (pic.mbaff)                           /* the header counts pairs of macroblocks */
        first <<= 1;
    if (first >= mbs || first < next)        /* no arbitrary order */
        return 0xffffffffu;
    if (first != next)
        *lost = 1u;
    if (pic.part == BOTTOM || (pic.part == FRAME && (int)job.avc[AVC_POC + 1u] < poc))
        poc = (int)job.avc[AVC_POC + 1u];
    wr(0x380u, pic.part == FRAME ? 0u : pic.part == TOP ? 2u : 0x102u);
    wr(0x2ebu, pic.mbaff ? 0x10000400u : 0x08000400u);
    if (idr)
        (void)ue();
    if (avc8(AVC_POC_TYPE) == 0u) {
        (void)u(avc8(AVC_LOG2_POC) + 4u);
        if ((pps & 0x80u) && pic.part == FRAME)
            (void)se();
    } else if (avc8(AVC_POC_TYPE) == 1u && !(sps & SPS_NO_POC_DELTA)) {
        (void)se();
        if ((pps & 0x80u) && pic.part == FRAME)
            (void)se();
    }
    if (pps & 2u)
        (void)ue();                          /* redundant_pic_cnt */
    lists = type == 0u ? 1u : type == 1u ? 2u : 0u;
    if (type == 1u)
        *spatial = u(1u);
    list_len[0] = avc8(AVC_L0) + 1u;
    list_len[1] = avc8(AVC_L1) + 1u;
    if (lists != 0u && u(1u)) {
        list_len[0] = ue() + 1u;
        if (lists == 2u)
            list_len[1] = ue() + 1u;
    }
    if (list_len[0] > 32u || list_len[1] > 32u)
        return 0xffffffffu;
    if (lists != 0u) {
        init_list(0u, type, poc);
        if (lists == 2u)
            init_list(1u, 2u, poc);
        for (l = 0; l < lists; l++)
            modify_list(l, max_fn);
    }
    explicit_w = (type == 0u && wp) || (type == 1u && wb == 1u);
    implicit_w = type == 1u && wb == 2u;
    if (explicit_w)
        denom = read_weights(lists);
    else if (implicit_w)
        denom = (5u << 1) | (5u << 4);
    if (nal & 0x60u) {                          /* dec_ref_pic_marking */
        if (idr) {
            (void)u(1u);
            (void)u(1u);
        } else if (u(1u)) {
            for (i = 0; i < 64u; i++) {
                u32 op = ue();
                if (op == 0u || op > 6u)
                    break;
                if (op != 5u)
                    (void)ue();
                if (op == 3u)
                    (void)ue();
            }
        }
    }
    if (cabac && type != 2u)
        idc = ue();
    qp = 26u + se() + (u32)(int)(signed char)avc8(AVC_QP);
    if (pps & 8u) {
        dbk = ue();
        if (dbk != 1u) {
            alpha = (int)se();
            beta = (int)se();
        }
    }
    if (idc > 2u || qp > 51u)
        return 0xffffffffu;
    if (pic.mbaff) {
        mx = (first >> 1) % mbw;
        my = 2u * ((first >> 1) / mbw);
    } else {
        mx = first % mbw;
        my = first / mbw;
    }
    if (type == 1u)
        find_motion(first, mx, my, mbw, bottom_mb, poc);

    wr(0x42fu, mbh);
    if (index == 0u) {
        wr(0x531u, 0u);
        wr(0x3a6u, 0x26u);
        wr(0x5c0u, 0x40000000u);
        wr(0x5c0u, 0x01001b01u);
        wr(0x5c0u, 0x00009326u);
        wr(0x545u, 0u);
        wr(0x402u, 0x00ff400bu);
        wr(0x35eu, cur * fsize);            /* picture in the DPB */
        wr(0x35fu, cur * fsize + stride * h);
        wr(0x362u, (((stride >> 1) - 1u) << 16) | (stride - 1u));
        wr(0x4c8u, (direct_8x8 ? 0x50000000u : 0x10000000u) | ((sps & SPS_FRAMES_ONLY) ? 0x20000000u : 0u) | (mbh << 17) | w);
    }
    if (index != 0u && !units_idle())
        return 0xffffffffu;
    mode = 0x04000000u | (list_len[0] << 2) | (explicit_w ? 3u : implicit_w ? 1u : 0u);
    mode |= pic.part == FRAME ? 0u : pic.part == TOP ? 0x14000u : 0x18000u;
    if (type == 1u)
        mode |= list_len[1] << 8;
    if (index == 0u || lists != 0u) {
        wr(0x4c9u, mode);
        wr(R_LAYOUT, layout() | ((type == 1u && !(nal & 0x60u)) ? 0x01000000u : 0u));
        wr(0x4cdu, 0x45u);                  /* picture offsets */
        wr(0x4ceu, 0u);
        for (i = 0; i <= last_slot || i <= avc8(AVC_NUM_REFS); i++)
            wr(0x4cfu, i * fsize);
        for (l = 0; l < lists; l++) {           /* list entry -> picture */
            for (i = 0; i < list_len[l]; i += 2u) {
                u32 a = entry_word(l, i), b = i + 1u < list_len[l] ? entry_word(l, i + 1u) : 0u;

                wr((l ? 0x4e5u : 0x4d5u) + (i >> 1), a | (b << 8));
            }
        }
        wr(0x4cdu, 0x43u);                  /* picture order counts */
        wr(0x4ceu, 0u);
        for (l = 0; l < 2u; l++) {
            for (i = 0; l < lists && i < list_len[l]; i++) {
                wr(0x4cfu, poc_word(entry(l, i)->poc));
                wr(0x4cfu, poc_word(entry(l, i)->poc2));
            }
            if (l == 0u)
                wr(0x4ceu, 0x40u);
        }
    }
    if (index == 0u)
        wr(0x4f8u, 0x840u);
    if (cabac)
        (void)vcpu_port(PORT_CABAC_START, 0u);
    if (type == 1u)
        wr(0x363u, entry(1, 0)->slot * mvsize + motion.group * mvunit);
    wr(0x508u, (first << 16) | (my << 8) | mx);
    if (type == 1u)
        wr(0x507u, (motion.next << 14) | motion.at);
    wr(0x54au, type | (pic.part << 3) | (pic.mbaff ? 0x40u : 0u));
    wr(0x40du, (index << 16) | (qp << 8) | 0x40u | (idc << 4) | (pic.mbaff ? 8u : 0u) | type);
    wr(0x488u, pic.mbaff ? 1u : 0u);
    (void)vcpu_port(PORT_SLICE_START(mx, my), 0u);
    if (!units_idle())
        return 0xffffffffu;
    wr(0x429u, 0x00bf4000u | (direct_8x8 << 1) | (entropy_mode() << 24) | ((avc8(AVC_CB_QP) & 31u) << 3) |
                   ((avc8(AVC_CR_QP) & 31u) << 8) | ((pps & 1u) ? 0x2001u : 0u) | (pic.part ? 4u : 0u));
    wr(0x42bu, (dbk << 30) | (((u32)(beta * 2) & 31u) << 25) | (((u32)(alpha * 2) & 31u) << 21));
    wr(0x42au, 0x40000u | (qp << 12) | list_len[0] | (type == 1u ? list_len[1] << 6 : 0u));
    wr(0x4c9u, mode);
    if (index == 0u) {
        wr(0x38fu, cur * mvsize + (pic.part == BOTTOM && mvsize ? bottom_mb * mvunit : 0u));
        wr(0x512u, 0u);
        wr(0x390u, 0x7ffu);
        wr(0x364u, 0xffu);
    }
    if (type != 1u)
        wr(0x514u, 0x1eu | (pic.part ? 0x20u : 0u) | (pic.mbaff ? 1u : 0u));
    else
        wr(0x514u, motion.source);
    if (explicit_w || implicit_w) {
        wr(0x4cdu, 0x41u);
        wr(0x4ceu, 0u);
        for (l = 0; l < 2u; l++) {
            for (i = 0; l < lists && i < list_len[l]; i++) {
                for (k = 0; k < (implicit_w ? 2u : 1u); k++) {
                    wr(0x4cfu, implicit_w ? 0x00804020u : weight[l][i][0]);
                    wr(0x4cfu, implicit_w ? 0u : weight[l][i][1]);
                }
            }
            if (l == 0u)
                wr(0x4ceu, 0x40u);
        }
    }
    wr(0x4cau, denom | ((wb == 2u ? 2u : 0u) << 7) | (*spatial << 9) | (pic.mbaff ? 1u : 0u));
    wr(0x4d0u, poc_word(job.avc[AVC_POC]));
    wr(0x4d1u, poc_word(job.avc[AVC_POC + 1u]));
    if (type == 1u) {
        wr(0x4d4u, motion.kind);
        wr(0x4d2u, poc_word(entry(1, 0)->poc));
        wr(0x4d3u, poc_word(entry(1, 0)->poc2));
    }
    if (index == 0u) {
        u32 v = 0xbu | (entropy_mode() << 10);
        (void)wait_clear(0x5c1u);           /* scaling lists are in the engine */
        wr(0x482u, v | 0x200u);
        (void)wait_set(0x483u, 0x800u);     /* and in use */
        wr(0x482u, v);
    }
    vcpu_select(PORT_SLICE_WAIT((type == 0u ? 2u : type == 1u ? 4u : 0u) | (pic.mbaff ? 1u : 0u), slice_tag));
    if (!slice_ends())
        return 0xffffffffu;
    end = vcpu_result();
    /* Slice done: take the event before the next slice is programmed. */
    (void)wait_set(0x407u, 1u);
    if (!wait_set(0x5a2u, 0x01000000u))
        return 0xffffffffu;
    wr(0x5a3u, 0x01000000u);
    slice_tag = (end >> 8) & 0x1fu;
    if (end >> 31)
        return 0xffffffffu;
    return (end >> 13) & 0x3ffffu;
}

/* Decode one H.264 frame or field.  Returns 1 when it is complete. */
int h264_decode(void)
{
    u32 mbs, next = 0, index, spatial = 0, lost = 0, max_fn;
    u32 frame;

    job.width = (job.width + 15u) & ~15u;
    job.height = (job.height + 15u) & ~15u;
    mbs = (job.width >> 4) * (job.height >> 4);
    if (job.width < 16u || job.height < 16u || job.width > 4096u || job.height > 4096u ||
        avc8(AVC_CHROMA) != 1u || avc8(AVC_DEPTH_Y) || avc8(AVC_DEPTH_C) || avc8(AVC_FMO) ||
        avc8(AVC_LOG2_FN) > 12u || avc8(AVC_NUM_REFS) > 16u || avc8(AVC_LOG2_POC) > 12u ||
        (!(job.avc[AVC_SPS] & SPS_FRAMES_ONLY) && (job.height & 31u)))
        return 0;                               /* 4:2:2, 10 bit, FMO */
    if (job.dpb_pitch < job.width || !layout_supported(0))
        return 0;                               /* surface layout not tested */
    max_fn = 1u << (avc8(AVC_LOG2_FN) + 4u);
    load_refs(max_fn);
    frame = job.dpb_pitch * job.height * 3u / 2u;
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
    pic.mbs = mbs;
    for (index = 0; index < mbs && next < pic.mbs; index++)
        next = decode_slice(index, next, &spatial, &lost);
    if (next == pic.mbs && !units_idle())   /* the last macroblocks are still under way */
        lost = 1;
    end_picture();
    if (!(job.avc[AVC_SPS] & SPS_FRAMES_ONLY))
        save_field_slots();
    return next == pic.mbs && !lost;
}
