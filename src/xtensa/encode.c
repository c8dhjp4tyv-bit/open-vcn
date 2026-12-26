// SPDX-License-Identifier: GPL-2.0-only
/* Encoder packets and rate control.  A job is a list of packets: size in
 * bytes, number, contents.  The numbers are those of Mesa's ac_vcn_enc.c for
 * VCN 2. */
#include "encode.h"

#define MAGIC 0x4f56454eu

enum {
    OP_INITIALIZE = 0x01000001,
    OP_CLOSE = 0x01000002,
    OP_ENCODE = 0x01000003,
    OP_INIT_RATE = 0x01000004,
    OP_PRESET_FIRST = 0x01000006,
    OP_PRESET_LAST = 0x01000009,
    OP_WRITE_MEMORY = 0x33000001,
    P_SESSION = 1,
    P_TASK = 2,
    P_INIT = 3,
    P_LAYERS = 4,
    P_LAYER = 5,
    P_RATE_SESSION = 6,
    P_RATE_LAYER = 7,
    P_RATE_PICTURE = 8,
    P_QUALITY = 9,
    P_HEADER = 0xb,
    P_INPUT = 0xc,
    P_OUTPUT = 0xd,
    P_PICTURE = 0xf,
    P_REFRESH = 0x10,
    P_QP_MAP = 0x14,
    P_CONTEXT = 0x11,
    P_STREAM = 0x12,
    P_FEEDBACK = 0x15,
    P_RATE_PICTURE_EX = 0x1d,
    P_H264_SLICES = 0x200001,
    P_H264_MISC = 0x200002,
    P_H264_DEBLOCK = 0x200004,
    P_HEVC_SLICES = 0x100001,
    P_HEVC_MISC = 0x100002,
    P_HEVC_DEBLOCK = 0x100003,
};

static volatile struct encoder enc;
static struct addr session;

/* The session buffer keeps `enc` between two jobs. */
static void load_session(void)
{
    u32 p = map_data(session.lo, session.hi), i;

    for (i = 0; i < sizeof(enc) / 4u; i++)
        ((volatile u32 *)&enc)[i] = MEM32(p + i * 4u);
}

static void save_session(void)
{
    u32 p = map_data(session.lo, session.hi), i;

    for (i = 0; i < sizeof(enc) / 4u; i++)
        MEM32(p + i * 4u) = ((volatile u32 *)&enc)[i];
    flush_data();
}

static void clear_session(void)
{
    u32 i;

    for (i = 0; i < sizeof(enc) / 4u; i++)
        ((volatile u32 *)&enc)[i] = 0;
}

static void reset_rate(void)
{
    u32 i;

    for (i = 0; i < LAYERS; i++) /* what was learnt about the video stays */
        enc.surplus[i] = 0;
}

/* 6 * log2(a / b): the QP step that turns a bits into b bits. */
static int qp_step(u32 a, u32 b)
{
    int step = 0;

    if (a == 0u || b == 0u)
        return 0;
    while (a >= 0x4000000u || b >= 0x4000000u) {
        a >>= 1;
        b >>= 1;
        if (a == 0u)
            a = 1;
        if (b == 0u)
            b = 1;
    }
    while (a >= 2u * b) {
        b <<= 1;
        step += 6;
    }
    while (b >= 2u * a) {
        a <<= 1;
        step -= 6;
    }
    /* what is left is between 1/2 and 2; 9/8 is one step */
    while (a < 1024u || b < 1024u) {
        a <<= 1;
        b <<= 1;
    }
    while (a > b + (b >> 4)) {
        b += b >> 3;
        step++;
    }
    while (b > a + (a >> 4)) {
        a += a >> 3;
        step--;
    }
    return step;
}

/* One QP per picture.  The bits of the last picture of the same type show how
 * complex the video is.  What was spent too much is saved over 24 pictures. */
static u32 bits_per_picture(u32 n)
{
    return enc.rate_layer[n].bits_per_picture > 0xffffffu ? 0xffffffu
                                                          : enc.rate_layer[n].bits_per_picture;
}

static u32 choose_qp(u32 intra)
{
    u32 n = enc.layer, k = intra ? 0u : 1u, target = bits_per_picture(n),
        limit = enc.rate_layer[n].peak_bits_per_picture;
    int qp = (int)enc.rate_picture[n].qp[k], low = (int)enc.rate_picture[n].range[k].min;
    int high = (int)enc.rate_picture[n].range[k].max, surplus = (int)enc.surplus[n], goal;

    if (high <= 0 || high > 51)
        high = 51;
    if (enc.rate_session.method != 0u && target != 0u) {
        goal = (int)target - surplus / 24;
        if (surplus > 12 * (int)target)
            goal -= (surplus - 12 * (int)target) / 4;
        if (goal < (int)(target >> 1))
            goal = (int)(target >> 1);
        if (goal > (int)(target << 1))
            goal = (int)(target << 1);
        if (limit > target && limit < (target << 1) && goal > (int)limit)
            goal = (int)limit;
        if (intra) /* a key picture may cost more */
            goal *= 6;
        if (enc.last_bits[n][k]) {
            int step = qp_step(enc.last_bits[n][k], (u32)goal);

            /* A better picture makes the next one cheaper.  Small steps keep that
             * from swinging back and forth. */
            if (step > -12 && step < 12)
                step /= 3;
            if (step > 5) /* no sudden drop; the surplus remembers it */
                step = 5;
            if (step < -3) /* almost empty pictures say little about the next QP */
                step = -3;
            qp = (int)enc.last_qp[n][k] + step;
            /* A key picture that is worse than those before is seen as a pulse.
             * It may cost more when the others are cheap. */
            if (intra && enc.last_bits[n][1] && (int)enc.last_qp[n][1] < qp) {
                int least =
                    (int)enc.last_qp[n][0] + qp_step(enc.last_bits[n][0], (u32)goal * 5u / 3u);

                qp = (int)enc.last_qp[n][1] > least ? (int)enc.last_qp[n][1]
                     : least < qp                   ? least
                                                    : qp;
            }
        } else if (enc.last_bits[n][1u - k]) {
            qp = (int)enc.last_qp[n][1u - k] + (intra ? 0 : 2);
        } else { /* first picture: guess from bits per block */
            u32 blocks = (enc.init.width >> 4) * (enc.init.height >> 4);

            qp = 30 - qp_step((u32)goal, blocks * 80u);
        }
        if (low < 4) /* below that only the file grows */
            low = 4;
    }
    if (low < 0)
        low = 0;
    if (low > high)
        low = high;
    if (qp > high)
        qp = high;
    if (qp < low)
        qp = low;
    return (u32)qp;
}

static void count_bits(u32 intra, u32 qp, u32 bits)
{
    u32 n = enc.layer, k = intra ? 0u : 1u, target = bits_per_picture(n);
    int most = (int)(target << 4), surplus = (int)enc.surplus[n];

    enc.last_qp[n][k] = qp;
    enc.last_bits[n][k] = bits;
    if (surplus > most || surplus < -most)
        surplus = 0;
    surplus += (int)bits - (int)target;
    if (surplus > most)
        surplus = most;
    if (surplus < -most)
        surplus = -most;
    enc.surplus[n] = (u32)surplus;
}

/* NV12, P010 or RGB in.  10 bit out only in HEVC and from an input with 10 bit. */
static int format_supported(void)
{
    u32 packing = enc.input.packing, rgb = packing >= PACKING_RGB,
        deep = packing == PACKING_P010 || packing == 5u || packing == 8u;

    if (packing > 8u || !((0x1b3u >> packing) & 1u) || enc.input.depth != deep ||
        enc.input.space != rgb || enc.input.subsampling != rgb)
        return 0;
    return enc.output.depth == 0u ||
           (enc.output.depth == 1u && deep && enc.init.standard == STANDARD_HEVC);
}

static void encode_picture(u32 vmid, u32 task, u32 feedbacks)
{
    struct encoder_result r = { 0, 0 };
    u32 intra = enc.picture.type != PICTURE_P, qp, ok = 0, p;

    qp = choose_qp(intra);
    if (enc.magic == MAGIC && enc.init.standard == STANDARD_H264 && format_supported())
        ok = (u32)h264_encode(&enc, vmid, qp, &r);
    if (enc.magic == MAGIC && enc.init.standard == STANDARD_HEVC && format_supported())
        ok = (u32)hevc_encode(&enc, qp, &r);
    if (ok)
        count_bits(intra, qp, (r.bytes - r.padding) << 3);
    if (!feedbacks || !(enc.feedback.address_hi | enc.feedback.address_lo))
        return;
    p = map_data(enc.feedback.address_lo, enc.feedback.address_hi);
    MEM32(p) = task;
    MEM32(p + 4u) = ok;
    MEM32(p + 8u) = 1;
    MEM32(p + 12u) = 0;
    MEM32(p + 16u) = 1;
    MEM32(p + 20u) = enc.stream.offset;
    MEM32(p + 24u) = r.bytes;
    MEM32(p + 28u) = 0;
    MEM32(p + 32u) = r.padding;
    MEM32(p + 36u) = 0;
    flush_data();
}

static void copy(volatile u32 *to, u32 count, u32 p, u32 have)
{
    u32 i;

    for (i = 0; i < count && i < have; i++)
        to[i] = MEM32(p + i * 4u);
}

#define TAKE(member) copy((volatile u32 *)&enc.member, sizeof(enc.member) / 4u, p + 8u, words)

void encode_ib(u32 vmid, u32 lo, u32 hi, u32 dwords)
{
    u32 at = 0, task = 0, feedbacks = 0, open = 0, i;

    if (dwords > 0x10000u)
        return;
    set_job_memory(vmid);
    while (at + 1u < dwords) {
        u32 where = lo + (at << 2), p = map_encoder_ib(vmid, where, hi + (where < lo));
        u32 size = MEM32(p), id = MEM32(p + 4u), words = (size >> 2) - 2u;

        if (size < 8u || (size & 3u) || size > 0x2000u || at + (size >> 2) > dwords)
            break;
        at += size >> 2;
        if (id == OP_WRITE_MEMORY && words >= 3u)
            write_memory(MEM32(p + 8u), MEM32(p + 12u), MEM32(p + 16u));
        if (id != P_SESSION && !open)
            continue; /* Vulkan starts with a packet of its own */
        switch (id) {
        case P_SESSION:
            if (open)
                save_session();
            session.hi = MEM32(p + 12u);
            session.lo = MEM32(p + 16u);
            load_session();
            if (enc.magic != MAGIC)
                clear_session();
            enc.layer &= LAYERS - 1u; /* applications can write to this memory */
            open = 1;
            break;
        case P_TASK:
            task = MEM32(p + 12u);
            feedbacks = MEM32(p + 16u);
            break;
        case OP_INITIALIZE:
            clear_session();
            enc.magic = MAGIC;
            break;
        case OP_CLOSE: clear_session(); break;
        case OP_INIT_RATE: reset_rate(); break;
        case OP_ENCODE: encode_picture(vmid, task, feedbacks); break;
        case P_INIT: TAKE(init); break;
        case P_RATE_SESSION: TAKE(rate_session); break;
        case P_LAYERS: enc.layers = MEM32(p + 12u); break;
        case P_LAYER: /* drivers also name layers without a rate of their own */
            enc.layer = MEM32(p + 8u);
            if (enc.layers && enc.layer >= enc.layers)
                enc.layer = enc.layers - 1u;
            if (enc.layer >= LAYERS)
                enc.layer = LAYERS - 1u;
            break;
        case P_RATE_LAYER: TAKE(rate_layer[enc.layer]); break;
        case P_RATE_PICTURE_EX: TAKE(rate_picture[enc.layer]); break;
        case P_INPUT: TAKE(input); break;
        case P_OUTPUT: TAKE(output); break;
        case P_RATE_PICTURE: /* older form: one value for all types */
            for (i = 0; i < 3u; i++) {
                enc.rate_picture[enc.layer].qp[i] = MEM32(p + 8u);
                enc.rate_picture[enc.layer].range[i].min = MEM32(p + 12u);
                enc.rate_picture[enc.layer].range[i].max = MEM32(p + 16u);
            }
            break;
        case P_QUALITY: TAKE(quality); break;
        case P_HEADER: TAKE(header); break;
        case P_PICTURE: TAKE(picture); break;
        case P_REFRESH: TAKE(refresh); break;
        case P_QP_MAP: TAKE(qp_map); break;
        case P_CONTEXT: TAKE(context); break;
        case P_STREAM: TAKE(stream); break;
        case P_FEEDBACK: TAKE(feedback); break;
        case P_HEVC_SLICES:
        case P_H264_SLICES: TAKE(slices); break;
        case P_HEVC_MISC: TAKE(hevc.misc); break;
        case P_H264_MISC: TAKE(h264.misc); break;
        case P_HEVC_DEBLOCK: TAKE(hevc.deblock); break;
        case P_H264_DEBLOCK: TAKE(h264.deblock); break;
        default:
            if (id >= OP_PRESET_FIRST && id <= OP_PRESET_LAST)
                enc.preset = id - OP_PRESET_FIRST;
            break;
        }
    }
    if (open)
        save_session();
}
