// SPDX-License-Identifier: GPL-2.0-only
/* H.264 encoder.  The engine does the work block by block; the firmware sets
 * it up, starts each block and writes the slice header.  "?" as in engine.c. */
#include "enc_engine.h"

/* Motion search: how many candidates to try and how far to refine. */
static void motion_search(volatile struct encoder *e, u32 w, u32 h)
{
    static const struct { u32 r[9]; } presets[2] = {
        { { 0x404017e, 0x4041010, 0x180e6840, 0, 0x7e0000, 0x9001807e, 1 } },          /* speed; what AMD has for balance is slower and worse */
        { { 0x4040000, 0x4042424, 0x000e6840, 0x100000, 0x700000, 0x90010070, 0 } },   /* quality */
    };
    const u32 *p = presets[e->preset >= 2u].r;

    wr(0x688u, (h >> 2 << 16) | w);
    wr(0x68bu, p[0]);
    wr(0x68au, p[1]);
    wr(0x689u, p[1]);
    wr(0x695u, p[2]);
    wr(0x69du, 4);
    wr(0x69eu, 4);
    wr(0x69du, 5);
    wr(0x69eu, 0);
    wr(0x694u, 0x190u);
    wr(0x68du, p[3]);
    wr(0x68fu, p[3]);
    wr(0x691u, p[3]);
    wr(0x696u, 0x41bu);
    wr(0x693u, 0x200u);
    wr(0x692u, p[4]);
    wr(0x4c8u, (h >> 3 << 16) | w);
    wr(0x4cbu, 0x8000000u | (h >> 2 << 16) | w);
    wr(0x4c9u, 4);
    wr(0x4cau, 0x10400u);
    wr(0x4feu, 0x38u);
    wr(0x4ffu, p[5] | (e->misc[3] ? 0u : 0x200u) | (e->misc[4] ? 0u : 0x400u));
    wr(0x4feu, 0x40u);
    wr(0x4ffu, 0x11371702u);
    wr(0x4feu, 0x58u);
    wr(0x4ffu, p[6]);
}

/* The line buffers share one memory.  Most positions grow with the width. */
static void line_buffers(volatile struct encoder *e, u32 w, u32 p_picture)
{
    static const struct setting fixed_a[] = {
        { 0x304, 0x810000 }, { 0x310, 0x400 }, { 0x32d, 0x1000000 },
    };
    static const struct setting fixed_b[] = {
        { 0x330, 0x2804 }, { 0x31e, 0xa000000 }, { 0x326, 0xa04 }, { 0x31f, 0xa0000a0 }, { 0x327, 0xa04 },
    };
    static const struct setting fixed_c[] = {
        { 0x10, 0x140101c8 }, { 0x18, 0x286 }, { 0x3b, 0x22010000 }, { 0x43, 0x446 }, { 0x3c, 0x14010088 }, { 0x44, 0x286 },
    };
    static const struct setting fixed_d[] = {
        { 0x320, 0x4010218 }, { 0x328, 0x206 }, { 0x321, 0x2010258 }, { 0x329, 0x86 }, { 0x322, 0x2010268 }, { 0x32a, 0x86 },
    };
    static const struct setting fixed_e[] = {
        { 0x3d, 0x40100d8 }, { 0x45, 0x206 }, { 0x3e, 0x2010118 }, { 0x46, 0x86 }, { 0x3f, 0x2010128 }, { 0x47, 0x86 },
    };
    static const struct setting search_a[] = {
        { 0x2f4, 0x1c002 }, { 0x31c, 0x10000278 }, { 0x324, 0x7003 }, { 0x31d, 0x10000978 }, { 0x325, 0x7003 },
    };
    static const struct setting search_b[] = {
        { 0x48, 0x20000000 }, { 0x4c, 0x1c002 }, { 0x49, 0x10001c00 }, { 0x4d, 0x1507003 }, { 0x11, 0x15011078 }, { 0x19, 0x2a6 },
    };
    u32 mbw = w >> 4, w8 = w >> 3, w3 = 3u * w8, end;

    SET(fixed_a);
    wr(0x331u, (w8 << 4) | 6u);
    wr(0x305u, 0x3000080u);
    wr(0x311u, (w3 << 4) | 6u);
    wr(0x32cu, 0x14000000u | w8);
    SET(fixed_b);
    wr(0x307u, 0x10000080u + w3);
    wr(0x313u, 0x2806u);
    wr(0x308u, 0x10000300u + w3);
    wr(0x314u, 0x1806u);
    wr(0x2e7u, 0x2000000u);
    wr(0x2f7u, (w8 << 5) | 6u);
    buffer(0x22, (w8 << 22) | (0x280u + w8));
    buffer(0x2e, (mbw << 4) | 6u);
    wr(0x306u, 0x1010480u + w3);
    wr(0x312u, 0x26u);
    wr(0x323u, 0x22010140u);
    wr(0x32bu, 0x446u);
    BUFFERS(fixed_c);
    SET(fixed_d);
    BUFFERS(fixed_e);
    wr(0x32fu, 0x8000280u + 3u * mbw);
    wr(0x333u, (mbw << 8) | 6u);
    if (input_is_rgb(e))
        color_buffers(e, 0x484u + w3);
    if (p_picture) {
        end = 0x280u + 19u * mbw;
        wr(0x2e4u, 0x20000000u | (w >> 2));
        SET(search_a);
        wr(0x309u, (input_is_rgb(e) ? 0x10000504u : 0x10000484u) + w3);
        wr(0x315u, 0x7003u);
        BUFFERS(search_b);
        buffer(0x20, 0x4000000u | end);
        buffer(0x2c, 0x406u);
        buffer(0x21, 0x4000000u | (end + 0x40u));
        buffer(0x2d, 0x206u);
        wr(0x32eu, 0x8810000u | (end + 0x60u));
        wr(0x332u, 0x116u);
    }
    wr(0x338u, (w << 16) | 0x3c0edu);
}

static void picture(volatile struct encoder *e, u32 w, u32 h, u32 p_picture)
{
    /* memory credits and time limits (?) */
    static const struct setting credits_a[] = {
        { 0x339, 0x15 }, { 0x2cf, 0x480000 }, { 0x3a7, 0x2108000 },
        { 0x3aa, 0x5013 }, { 0x39f, 0x5013 }, { 0x3ac, 0x15 }, { 0x50e, 0x2311 },
    };
    static const struct setting credits_p[] = {
        { 0x686, 0x146830 }, { 0x687, 0xaa9 }, { 0x697, 0x44000 }, { 0x4c7, 0x323534 }, { 0x4f9, 0x3029 }, { 0x4fa, 0x212000 },
    };
    static const struct setting credits_b[] = {
        { 0x489, 0x36000300 }, { 0x48a, 0x350034 }, { 0x48b, 0x29252624 }, { 0x494, 0x44282743 }, { 0x495, 0x23223012 },
        { 0x49b, 0x46000032 }, { 0x4b1, 0x4745 }, { 0x6cf, 0x31282743 }, { 0x6d0, 0x44321012 }, { 0x569, 0x11e345 },
        { 0x54e, 0xcca13 }, { 0x54f, 0x2295324 }, { 0x2e2, 0 },
    };
    static const struct setting clear[] = {
        { 0x1a0, 0x2ffff }, { 0x1a1, 0 },
    };
    static const struct setting clear_b[] = {
        { 0x69d, 0 }, { 0x69e, 0 }, { 0x6d8, 0 }, { 0x4a3, 0 }, { 0x4fe, 0 }, { 0x4ff, 0 }, { 0x552, 0 },
    };
    u32 mbw = w >> 4, mbh = h >> 4, cabac = e->misc[1], i;
    /* In 1/16.  With a lower cost P pictures spend more on motion and save it in
     * what is left over: 10 to 25 % for moving video against 16. */
    u32 value = p_picture ? 9u : 16u;

    wr(0x19fu, (mbh << 21) | (mbw << 12) | 0x111u);
    wr(0x513u, (((h + 63u) & ~63u) << 9) | w);
    wr(0x511u, 4);
    wr(0x510u, 0);
    wr(0x514u, p_picture ? 0u : 0x20u);
    wr(0x502u, 0x4010bu);
    wr(0x486u, 0x80000000u | (h << 16) | w);
    wr(0x485u, 0);
    wr(0x487u, e->misc[0] ? 1u : 0u);
    wr(0x488u, p_picture ? 2u : 4u);
    wr(0x49cu, p_picture ? 0x1100u : 0x100u);
    wr(0x6c7u, (h << 16) | w);
    wr(0x6d1u, (cabac ? 0x3236u : 0x3036u) | ((e->misc[2] & 3u) << 10));
    wr(0x6cbu, p_picture ? 1u : 2u);
    wr(0x6c6u, 1);
    wr(0x6c1u, 0x380u);
    wr(0x549u, 0x200000u | ((mbh - 1u) << 12) | ((mbw - 1u) << 4));
    wr(0x55au, (e->deblock[0] ? 0x300000u : 0x340000u) | ((e->deblock[2] & 15u) << 14) | ((e->deblock[1] & 15u) << 10) |
               ((e->deblock[4] & 31u) << 5) | (e->deblock[3] & 31u));
    wr(0x554u, e->deblock[0] == 1u ? 8u : 0u);
    wr(0x54au, p_picture ? 0u : 2u);
    wr(0x380u, 0);
    wr(0x545u, 0);
    if (p_picture)
        motion_search(e, w, h);

    wr(0x33fu, encoder_is_22() ? 0x80100u : 0x100u);
    buffer(0, 0x00f215c8u);             /* ? */
    buffer(1, 0x0ea30c41u);
    buffer(2, 0x13182dacu);
    SET(credits_a);
    encoder_input(e, 0x2308830u);
    if (p_picture)
        SET(credits_p);
    SET(credits_b);
    buffer(5, 0x3ccb1c19u);
    wr(0x2ceu, 0x9515u);
    line_buffers(e, w, p_picture);
    for (i = 0; i < 52u; i += 4u) {     /* cost of a bit for each QP, four to a word */
        u32 k, v = 0;

        for (k = 0; k < 4u; k++) {
            u32 cost = (qp_weights[i + k] * value + 8u) >> 4;

            v |= (cost ? cost : 1u) << (8u * k);
        }
        k = i >> 2;
        wr(0x1a4u, k < 10u ? k : k + 6u);
        wr(0x1a5u, v);
    }
    SET(clear);
    wr(0x185u, 0xa0140000u | (mbw - 1u));
    wr(0x184u, 0);
    /* a stripe of intra blocks that moves on with each picture */
    wr(0x186u, e->refresh[0] && e->refresh[2] ? (e->refresh[0] & 3u) | ((e->refresh[1] & 0x1ffu) << 2) | (((e->refresh[2] - 1u) & 0x1ffu) << 11) : 0u);
    if (input_is_rgb(e)) {
        color_begin(e);
        wr(0x19du, 0x20f84215u | (((mbh - 1u) & 3u) << 15));
        wr(0x19eu, e->quality[0] ? ACTIVITY_RULE(0) : 0u);
        wr(0x19fu, (mbh << 21) | (mbw << 12) | 0x111u);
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
#define R_FETCH  0x3bbu

/* Blocks of the source that one step loads.  RGB is loaded row by row, so the
 * last step of a row can be short. */
static u32 group(u32 at, u32 mbw, u32 rgb)
{
    u32 left = mbw - at % mbw;

    return rgb && left < 4u ? left : 4u;
}

/* count: blocks of the source or 0; older: also the older picture around `block` */
static u32 fetch(u32 block, u32 mbw, u32 count, u32 older)
{
    u32 last = block + 15u, v = count ? 0x4000000u | (count - 1u) : 0u;

    if (older)
        v |= 0x8000070u | ((last / mbw) << 17) | ((last % mbw) << 8);
    return v;
}

static int flush(u32 what)
{
    int ok = wait_idle(R_BUSY, BUSY_PIPE);

    wr(0x4a7u, what);
    (void)rd(0x4a7u);
    return ok;
}

static int start_slice(u32 mbw, u32 qp, u32 blocks)
{
    int ok;

    wr(0x190u, (qp << 22) | 0x2d983u);
    ok = wait_idle(0x187u, 0x80000000u);
    wr(0x185u, 0x60144000u | (mbw - 1u));
    wr(0x183u, qp << 24);
    wr(0x182u, 0x33b60000u);
    wr(0x194u, 0xffffffffu);
    wr(0x195u, 1);
    wr(0x196u, blocks - 1u);
    return ok;
}

static int acceptable(volatile struct encoder *e, u32 limit)
{
    u32 w = e->init[1], h = e->init[2];

    return w >= 128u && h >= 16u && w <= 4096u && h <= 4096u && !((w | h) & 15u) && encoder_accepts(e, limit);
}

/* On the PS5 the engine stops at the second block of the next slice of a P picture,
 * with AMD's firmware as well, unless the slice before is pushed out like the end of a
 * picture. */
static int end_slice(u32 blocks)
{
    return wait_idle(0x187u, 0x80000000u) & flush(0x5090000u | (blocks & 1u ? 0x40000000u : 0u)) &
           flush(0x4020000u) & flush(0x4020000u) & wait_idle(R_BUSY, BUSY_PIPE);
}

int h264_encode(volatile struct encoder *e, u32 vmid, u32 qp, struct encoder_result *r)
{
    u32 w = e->init[1], h = e->init[2], p_picture = e->picture[0] == PICTURE_P, mbw = w >> 4, mbh = h >> 4;
    u32 blocks = mbw * mbh, position, start, i, rgb = (u32)input_is_rgb(e), loaded, ahead, count, older, busy = rgb ? 0x1180u : BUSY_FETCH, first = 0, end = 0;
    u32 per_slice = e->slices[0] == 0u && e->slices[1] >= 4u ? e->slices[1] : blocks, limit = encoder_limit(e);
    u32 apart = p_picture && rd(R_VERSION) == VERSION_PS5;
    int ok;

    (void)vmid;
    if (!acceptable(e, limit))
        return 0;
    /* a slice needs three blocks for its header; the last one gets what is left */
    if (blocks % per_slice && blocks % per_slice < 3u)
        per_slice = blocks;
    start_qp_map(e);
    encoder_begin(0x1bu, p_picture ? 0xfdf272e1u : 0xfdf372e5u, e->misc[1] ? 0x80u : 0u);
    encoder_surfaces(e, p_picture, limit);
    picture(e, w, h, p_picture);

    ok = wait_idle(R_BUSY, BUSY_ANY) & wait_idle(0x38cu, 2u);
    position = ((mbh - 1u) << 9) | (mbw - 1u);
    /* with ACTIVITY_ON the engine changes the QP by itself */
    wr(0x19du, (rgb ? 0x20184215u : 0x184215u) | (e->quality[0] ? ACTIVITY_ON : 0u) | (((mbh - 1u) & 3u) << 15));
    if (rgb)
        ok &= wait_idle(R_COLOUR_BUSY, ~0u);
    table(0x15, ((e->init[4] & 15u) << 22) | ((e->init[3] >> 3 & 1u) << 18) | position);
    table(0x16, (rgb ? 0x4a00000u : 0xa00000u) | (rgb && e->output[2] ? 0x1000000u : 0u) | position);
    if (rgb) {
        input_layout(e);
        table(0x25, 0);
        table(0x23, 0x100u);
        table(0x24, 0x100u);
    }
    table(0x17, 0x3e0740u);
    wr(R_FETCH, 0x80000000u);
    ok &= wait_idle(R_BUSY, busy);
    if (rgb) {                          /* the colours take one more step */
        wr(R_FETCH, 0x4000003u);
        ok &= wait_idle(R_BUSY, busy);
    }
    wr(R_FETCH, p_picture ? 0xc000063u : 0x4000003u);
    ok &= wait_idle(R_BUSY, busy);
    loaded = 8u + group(8, mbw, rgb);
    wr(R_FETCH, (p_picture ? 0xc000770u : 0x4000000u) | (loaded - 9u));
    ok &= wait_idle(R_BUSY, busy);
    wr(0x506u, 0);
    if (!ok)
        return give_up();

    ahead = loaded;
    start = p_picture ? 0x7f10000u : 0xbc10000u;
    for (i = 0; ok && i < blocks; i++) {
        if (i == end) {
            if (i && apart) {
                (void)rd(0x180u);
                ok &= end_slice(end - first);
                if (!ok)
                    break;
                fill_byte();
                ok &= write_header(e, header_gap, i, (int)block_qp(qp, i, 0) - 26);
            }
            first = end;
            end = blocks - first > per_slice ? first + per_slice : blocks;
            if (!start_slice(mbw, block_qp(qp, first, 0), end - first)) {
                ok = 0;
                break;
            }
        }
        (void)rd(0x180u);               /* the last start has arrived; ports do not wait for it */
        enc_select(0);                  /* waits while three blocks are under way */
        (void)enc_wait(0);              /* bits so far */
        (void)enc_wait(0);              /* bit 0: last block of the slice */
        wr(0x181u, block_qp(qp, i, 0) << 6);
        count = loaded - i == ahead ? group(loaded, mbw, rgb) : 0u;
        older = p_picture && (i & 7u) == 0u;
        loaded += count;
        wr(0x188u, 0x3du | (count ? 0x80u : 0u) | (count && rgb ? 0x1000u : 0u) | (older ? 0x100u : 0u));
        if (count || older)
            wr(0x189u, fetch(i, mbw, count, older));
        if (i == first + 2u && !(first && apart)) {     /* now the slice before is written */
            if (first)
                fill_byte();
            ok &= write_header(e, header_gap, first, (int)block_qp(qp, first, 0) - 26);
        }
        wr(0x180u, start | (i + 1u == end ? 0x20000000u : 0u));
    }
    if (!ok)
        return give_up();
    ok &= wait_idle(0x187u, 0x80000000u);
    wr(0x4a8u, 0);
    wr(0x4aau, 0);
    start = p_picture ? 0x4000000u : 0x8000000u;
    ok &= wait_idle(R_BUSY, BUSY_PIPE | (p_picture ? busy : busy & ~0x100u));
    ok &= flush(start | 0x1090000u | ((end - first) & 1u ? 0x40000000u : 0u));
    count = loaded - blocks == ahead ? group(loaded, mbw, rgb) : 0u;
    older = p_picture && (blocks & 7u) == 0u;
    if (count)
        wr(R_FETCH, fetch(blocks, mbw, count, older));
    ok &= flush(start | 0x20000u);
    ok &= flush(start | 0x20000u);

    if (!ok)
        return give_up();
    fill_byte();
    return encoder_end(r);
}
