// SPDX-License-Identifier: GPL-2.0-only
/* Encode raw pictures with the packets that Mesa sends.  Where the firmware runs is chosen
 * as in run_jobs.
 * usage: run_enc <fw> <in.yuv> <trace|/dev/null> <out.h264|out.h265> [option=value...] */
#include "device.h"
#include "regs.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RING_DWORDS      1024
#define MAX_STREAM       0x600000
#define CONTEXT_PICTURES 34
#define HEADER_DWORDS    16
#define HEADER_STEPS     16
#define COUNT(a)         (sizeof(a) / sizeof((a)[0]))

/* Offsets in the GPU buffer. */
#define RING_OFFSET     0x0
#define FENCE_OFFSET    0x2000
#define IB_OFFSET       0x10000
#define SESSION_OFFSET  0x100000
#define QP_MAP_OFFSET   0x140000
#define FEEDBACK_OFFSET 0x180000
#define STREAM_OFFSET   0x200000
#define INPUT_OFFSET    0x800000
#define DPB_OFFSET      0x2000000

static struct {
    uint32_t w, h, n;          /* size and number of the pictures */
    uint32_t hevc, ten;        /* codec, 10 bit */
    uint32_t fmt, swz;         /* packing and tiling of the input */
    uint32_t qp, minqp, maxqp; /* quality */
    uint32_t rc, rate, fps;    /* rate control */
    uint32_t skip, ex, vbaq, roi, qpd;
    uint32_t gop, ip, refs, tid; /* ip: every picture is an I picture */
    uint32_t slices, refresh, ofs, rsize;
    uint32_t cabac, initidc, cip, hpel, qpel, sis, amp, sao;
    uint32_t deblock, alpha, beta, cqpo;
    uint32_t preset, pre; /* pre: search in smaller pictures first */
    uint32_t vol, irange, orange, loc;
    uint32_t vmid, rsw, bsofs, bssize;
} opt = {
    .w = 640,
    .h = 480,
    .n = 8,
    .qp = 28,
    .maxqp = 51,
    .rate = 2000000,
    .fps = 30,
    .ex = 1,
    .gop = 30,
    .refs = 1,
    .slices = 1,
    .cabac = 1,
    .hpel = 1,
    .qpel = 1,
    .deblock = 1, /* 0 off, 1 on, 2 not across slices */
    .orange = 1,
    .rsw = 1,
    .bssize = MAX_STREAM,
};

#define OPTION(name) { #name, &opt.name }
static const struct {
    const char *name;
    uint32_t *value;
} options[] = {
    OPTION(w),     OPTION(h),      OPTION(n),       OPTION(hevc),    OPTION(ten),
    OPTION(fmt),   OPTION(swz),    OPTION(qp),      OPTION(minqp),   OPTION(maxqp),
    OPTION(rc),    OPTION(rate),   OPTION(fps),     OPTION(skip),    OPTION(ex),
    OPTION(vbaq),  OPTION(roi),    OPTION(qpd),     OPTION(gop),     OPTION(ip),
    OPTION(refs),  OPTION(tid),    OPTION(slices),  OPTION(refresh), OPTION(ofs),
    OPTION(rsize), OPTION(cabac),  OPTION(initidc), OPTION(cip),     OPTION(hpel),
    OPTION(qpel),  OPTION(sis),    OPTION(amp),     OPTION(sao),     OPTION(deblock),
    OPTION(alpha), OPTION(beta),   OPTION(cqpo),    OPTION(preset),  OPTION(pre),
    OPTION(vol),   OPTION(irange), OPTION(orange),  OPTION(loc),     OPTION(vmid),
    OPTION(rsw),   OPTION(bsofs),  OPTION(bssize),
};

/* What follows from the options. */
static struct {
    uint32_t block;      /* 16 or 64 */
    uint32_t w, h;       /* in whole blocks, the height in 16 lines */
    uint32_t cols, rows; /* blocks */
    uint32_t slice_blocks;
    uint32_t pitch, sample_size, lines;  /* of the input */
    uint32_t dpb_pitch, luma_size, size; /* of a picture in the store */
    uint32_t slots;
} shape;

static struct vcn *c;
static enum mode mode;
static uint64_t base;
static uint32_t ring_pos, task;

static uint32_t align(uint32_t v, uint32_t a) { return (v + a - 1) & ~(a - 1); }
static int is_rgb(void) { return opt.fmt > 1; }
static int is_key(uint32_t k) { return k % opt.gop == 0; }
static int is_intra(uint32_t k) { return is_key(k) || opt.ip; }
static int has_block_qp(void) { return opt.rc || opt.qpd || opt.roi; }

/* The job: packets with their size in bytes, their number and their words. */
static uint32_t ib[4096], ib_size, packet_start, task_start;

static void word(uint32_t v) { ib[ib_size++] = v; }
static void address(uint64_t va)
{
    word((uint32_t)(va >> 32));
    word((uint32_t)va);
}
static void begin(uint32_t id)
{
    packet_start = ib_size++;
    word(id);
}
static void end(void) { ib[packet_start] = (ib_size - packet_start) * 4; }

static void packet(uint32_t id, const uint32_t *words, uint32_t count)
{
    begin(id);
    while (count--)
        word(*words++);
    end();
}
#define PACKET(id, ...)                                                                            \
    packet(id, (const uint32_t[]){ __VA_ARGS__ }, sizeof((uint32_t[]){ __VA_ARGS__ }) / 4)

static void operation(uint32_t op)
{
    begin(op);
    end();
}

/* Writer for the bits of headers. */
static struct {
    uint8_t data[4096];
    uint32_t count;
} bits;

static void bits_start(void) { memset(&bits, 0, sizeof(bits)); }

static void u(uint32_t v, uint32_t n)
{
    while (n--) {
        bits.data[bits.count >> 3] |= (uint8_t)((v >> n & 1) << (7 - (bits.count & 7)));
        bits.count++;
    }
}

static void ue(uint32_t v)
{
    uint32_t n = 0;

    while (++n < 32 && (v + 1) >> n)
        ;
    u(0, n - 1);
    u(v + 1, n);
}

static void se(int v) { ue((uint32_t)(v > 0 ? 2 * v - 1 : -2 * v)); }

/* End a NAL unit and write it with its start code and escapes. */
static void write_nal(FILE *out)
{
    uint32_t zeros = 0, i;

    u(1, 1);
    fwrite("\0\0\0\1", 1, 4, out);
    for (i = 0; i < (bits.count + 7) / 8; i++) {
        if (zeros >= 2 && bits.data[i] <= 3) {
            fputc(3, out);
            zeros = 0;
        }
        fputc(bits.data[i], out);
        zeros = bits.data[i] ? 0 : zeros + 1;
    }
}

/* Template of a slice header: bits to copy, and gaps that the firmware fills. */
static struct {
    uint32_t step[HEADER_STEPS][2], steps, words;
} header;

static void header_start(void)
{
    memset(&header, 0, sizeof(header));
    begin(P_HEADER);
    bits_start();
}

static void header_copy(void)
{
    const uint8_t *p = bits.data;

    if (!bits.count)
        return;
    for (; p < bits.data + (bits.count + 7) / 8; p += 4, header.words++)
        word((uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]);
    header.step[header.steps][0] = HEADER_COPY;
    header.step[header.steps++][1] = bits.count;
    bits_start();
}

static void header_gap(uint32_t what)
{
    header_copy();
    header.step[header.steps++][0] = what;
}

static void header_end(void)
{
    header_copy();
    while (header.words++ < HEADER_DWORDS)
        word(0);
    for (uint32_t i = 0; i < HEADER_STEPS; i++) {
        word(header.step[i][0]);
        word(header.step[i][1]);
    }
    end();
}

static void cropping(uint32_t right, uint32_t bottom)
{
    u(right || bottom, 1);
    if (right || bottom) {
        ue(0);
        ue(right / 2);
        ue(0);
        ue(bottom / 2);
    }
}

static void h264_headers(FILE *out)
{
    bits_start();
    u(0x67, 8);
    u(opt.cabac ? 77 : 66, 8); /* profile_idc */
    u(opt.cabac ? 0 : 0xc0, 8);
    u(51, 8); /* level_idc */
    ue(0);
    ue(4); /* log2_max_frame_num_minus4 */
    ue(2); /* pic_order_cnt_type */
    ue(opt.refs);
    u(0, 1);
    ue(shape.w / 16 - 1);
    ue(shape.h / 16 - 1);
    u(1, 1); /* frame_mbs_only_flag */
    u(1, 1); /* direct_8x8_inference_flag */
    cropping(shape.w - opt.w, shape.h - opt.h);
    u(0, 1);
    write_nal(out);

    bits_start();
    u(0x68, 8);
    ue(0);
    ue(0);
    u(opt.cabac, 1);
    u(0, 1);
    ue(0);
    ue(0); /* one picture in each list */
    ue(0);
    u(0, 1);
    u(0, 2); /* no weights */
    se(0);
    se(0);
    se((int)opt.cqpo);
    u(1, 1); /* deblocking_filter_control_present_flag */
    u(opt.cip, 1);
    u(0, 1);
    write_nal(out);
}

static void h264_slice_header(uint32_t k)
{
    header_start();
    u(is_key(k) ? 0x65 : 0x61, 8);
    header_gap(H264_GAP_FIRST_MB);
    ue(is_intra(k) ? 7 : 5); /* slice_type */
    ue(0);
    u((k % opt.gop) & 255, 8); /* frame_num */
    if (is_key(k))
        ue((k / opt.gop) & 1); /* idr_pic_id */
    if (!is_intra(k)) {
        u(1, 1);
        ue(0); /* num_ref_idx_l0_active_minus1 */
        u(0, 1);
    }
    u(0, is_key(k) ? 2 : 1); /* dec_ref_pic_marking() */
    if (opt.cabac && !is_intra(k))
        ue(opt.initidc);
    header_gap(H264_GAP_QP_DELTA);
    ue(opt.deblock ? opt.deblock - 1 : 1);
    if (opt.deblock) {
        se((int)opt.alpha);
        se((int)opt.beta);
    }
    header_end();
}

static void profile_tier_level(void)
{
    u(0, 2);
    u(0, 1);
    u(opt.ten ? 2 : 1, 5); /* Main 10 or Main */
    u(opt.ten ? 0x20000000 : 0x60000000, 32);
    u(0x9, 4); /* progressive, frames only */
    u(0, 32);
    u(0, 12);
    u(153, 8); /* level 5.1 */
}

static void hevc_vps(FILE *out)
{
    bits_start();
    u(0x4001, 16);
    u(0, 4);
    u(3, 2);
    u(0, 6);
    u(0, 3);
    u(1, 1);
    u(0xffff, 16);
    profile_tier_level();
    u(1, 1);
    ue(opt.refs);
    ue(0);
    ue(0);
    u(0, 6);
    ue(0);
    u(0, 1);
    u(0, 1);
    write_nal(out);
}

static void hevc_sps(FILE *out)
{
    bits_start();
    u(0x4201, 16);
    u(0, 4);
    u(0, 3);
    u(1, 1);
    profile_tier_level();
    ue(0);
    ue(1); /* 4:2:0 */
    ue(shape.w);
    ue(shape.h);
    cropping(shape.w - opt.w, shape.h - opt.h);
    ue(opt.ten * 2);
    ue(opt.ten * 2);
    ue(4); /* 8 bits of the order count */
    u(1, 1);
    ue(opt.refs);
    ue(0);
    ue(0);
    ue(0); /* coding blocks: 8 to 64 */
    ue(3);
    ue(0); /* transform blocks: 4 to 32 */
    ue(3);
    ue(4);
    ue(4);
    u(0, 1);
    u(!!opt.amp, 1);
    u(!!opt.sao, 1);
    u(0, 1);
    ue(1); /* one reference picture set: the previous picture */
    ue(1);
    ue(0);
    ue(0);
    u(1, 1);
    u(0, 1);
    u(0, 1);
    u(!!opt.sis, 1);
    u(0, 1);
    u(0, 1);
    write_nal(out);
}

static void hevc_pps(FILE *out)
{
    bits_start();
    u(0x4401, 16);
    ue(0);
    ue(0);
    u(1, 1); /* dependent_slice_segments_enabled_flag */
    u(0, 1);
    u(0, 3);
    u(0, 1);
    u(1, 1); /* cabac_init_present_flag */
    ue(0);
    ue(0);
    se(0);
    u(opt.cip, 1);
    u(0, 1);
    u(has_block_qp(), 1); /* cu_qp_delta_enabled_flag */
    if (has_block_qp())
        ue(0);
    se((int)opt.cqpo);
    se((int)opt.cqpo);
    u(0, 1);
    u(0, 2);
    u(0, 1);
    u(0, 2);
    u(1, 1); /* pps_loop_filter_across_slices_enabled_flag */
    u(1, 1);
    u(0, 1);
    u(!opt.deblock, 1);
    if (opt.deblock) {
        se((int)opt.beta);
        se((int)opt.alpha);
    }
    u(0, 1);
    u(0, 1);
    ue(0);
    u(0, 1);
    u(0, 1);
    write_nal(out);
}

static void hevc_slice_header(uint32_t k)
{
    header_start();
    u((is_key(k) ? 19 : 1) << 9 | 1, 16); /* IDR_W_RADL, TRAIL_R */
    header_gap(HEVC_GAP_FIRST_SLICE);
    if (is_key(k))
        u(0, 1);
    ue(0);
    header_gap(HEVC_GAP_SEGMENT);
    header_gap(HEVC_GAP_DEPENDENT_SLICE_END);
    ue(is_intra(k) ? 2 : 1); /* slice_type */
    if (!is_key(k)) {
        u((k % opt.gop) & 255, 8);
        u(1, 1); /* the set of the SPS */
    }
    if (opt.sao)
        header_gap(HEVC_GAP_SAO);
    if (!is_intra(k)) {
        u(0, 1);
        u(0, 1); /* cabac_init_flag */
        ue(0);   /* 5 merge candidates */
    }
    header_gap(HEVC_GAP_QP_DELTA);
    if (opt.sao)
        header_gap(HEVC_GAP_ACROSS);
    else if (opt.deblock)
        u(1, 1);
    header_end();
}

static void start_job(uint32_t feedback)
{
    ib_size = 0;
    begin(P_SESSION);
    word(0x10014); /* version of the interface */
    address(base + SESSION_OFFSET);
    word(1);
    end();
    task_start = ib_size;
    PACKET(P_TASK, 0, ++task, feedback);
}

static int fence_arrived(uint32_t seq) { return gpu_r32(c, 0, base + FENCE_OFFSET) == seq; }

static int run_native(uint32_t seq)
{
    uint32_t t;

    __sync_synchronize();
    device_write(UVD_RB_WPTR, ring_pos % RING_DWORDS);
    for (t = 0; t < 5000 && !fence_arrived(seq); t++)
        usleep(100);
    printf("task %u: %s %u us\n", seq, t < 5000 ? "fence" : "NO FENCE", t * 100);
    return t < 5000;
}

static int run_emulated(uint32_t seq)
{
    uint64_t start = c->icount;

    c->mmio[UVD_RB_WPTR] = ring_pos % RING_DWORDS;
    while (!c->stop && c->icount < start + 60000000 && !fence_arrived(seq))
        xt_run(c, 50);
    printf("task %u: %s stop=%s pc=%08x insns=%llu\n", seq,
           fence_arrived(seq) ? "fence" : "NO FENCE", xt_stop_name(c->stop), c->fault_pc,
           (unsigned long long)(c->icount - start));
    xt_run(c, 60000);
    return !c->stop && fence_arrived(seq);
}

static void ring(uint32_t v)
{
    gpu_w32(c, 0, base + RING_OFFSET + (ring_pos++ % RING_DWORDS) * 4, v);
}

static int submit(uint32_t seq)
{
    const uint64_t at = base + IB_OFFSET, fence = base + FENCE_OFFSET;
    uint32_t i;

    ib[task_start + 2] = (ib_size - task_start) * 4;
    for (i = 0; i < ib_size; i++)
        gpu_w32(c, 0, at + i * 4, ib[i]);
    if (c->trace)
        fprintf(c->trace, "=== job %u\n", seq);
    ring(ENC_CMD_IB);
    ring(opt.vmid);
    ring((uint32_t)at);
    ring((uint32_t)(at >> 32));
    ring(ib_size);
    ring(ENC_CMD_FENCE);
    ring((uint32_t)fence);
    ring((uint32_t)(fence >> 32));
    ring(seq);
    ring(ENC_CMD_TRAP);
    while (ring_pos & 15)
        ring(0);
    return mode == MODE_NATIVE ? run_native(seq) : run_emulated(seq);
}

static int parse_options(int argc, char **argv)
{
    for (int i = 0; i < argc; i++) {
        size_t n = strcspn(argv[i], "="), k;

        for (k = 0; k < COUNT(options); k++)
            if (strlen(options[k].name) == n && !strncmp(options[k].name, argv[i], n))
                break;
        if (k == COUNT(options) || !argv[i][n]) {
            fprintf(stderr, "unknown option %s\n", argv[i]);
            return -1;
        }
        *options[k].value = (uint32_t)strtol(argv[i] + n + 1, NULL, 0);
    }
    return 0;
}

static void find_shape(void)
{
    uint32_t height, chroma_size;

    shape.block = opt.hevc ? 64 : 16;
    shape.w = align(opt.w, shape.block);
    shape.h = align(opt.h, 16);
    shape.cols = shape.w / shape.block;
    shape.rows = align(opt.h, shape.block) / shape.block;
    shape.slice_blocks = (shape.cols * shape.rows + opt.slices - 1) / opt.slices;

    shape.pitch = align(opt.w, 256);
    shape.sample_size = is_rgb() ? 4 : opt.fmt == 1 ? 2 : 1;
    shape.lines = is_rgb() ? opt.h : opt.h * 3 / 2;

    height = align(opt.h, shape.block);
    shape.dpb_pitch = align(shape.w, 256);
    shape.luma_size = shape.dpb_pitch * (height < 256 ? 256 : height);
    chroma_size = align(shape.luma_size / 2, 256);
    if (opt.ten) {
        shape.luma_size *= 2;
        chroma_size *= 2;
        opt.rsw = 0x10000001;
    }
    shape.size = shape.luma_size + chroma_size;
    shape.slots = opt.refs + 1;
}

static int fits(void)
{
    uint64_t input = (uint64_t)shape.pitch * shape.sample_size * shape.lines;
    uint64_t pictures = shape.slots + (opt.pre ? opt.refs + 4 : 0);

    return input <= DPB_OFFSET - INPUT_OFFSET && pictures * shape.size <= c->bo_size - DPB_OFFSET;
}

static void start_ring(const char *trace)
{
    const uint64_t at = base + RING_OFFSET;

    if (mode == MODE_NATIVE) {
        /* The firmware already looks at the driver's ring, which still has old jobs.  Go on
         * where it stands: with new positions they would run again. */
        ring_pos = device_read(UVD_RB_WPTR) % RING_DWORDS;
        device_write(UVD_RB_BASE_LO, (uint32_t)at);
        device_write(UVD_RB_BASE_HI, (uint32_t)(at >> 32));
        device_write(UVD_RB_SIZE, RING_DWORDS);
        return;
    }
    device_boot(c, trace);
    c->mmio[UVD_RB_BASE_LO] = (uint32_t)at;
    c->mmio[UVD_RB_BASE_HI] = (uint32_t)(at >> 32);
    c->mmio[UVD_RB_SIZE] = RING_DWORDS;
}

static void rate_packets(void)
{
    uint32_t bits_per_picture = opt.rate / opt.fps, peak = opt.rc == 2 ? 3 : 2; /* halves */

    PACKET(P_LAYER, 0);
    PACKET(P_RATE_LAYER, opt.rate, opt.rate * peak / 2, opt.fps, 1, opt.rate, bits_per_picture,
           bits_per_picture * peak / 2, 0);
    PACKET(P_LAYER, 0);
    if (opt.ex)
        PACKET(P_RATE_PICTURE_EX, opt.qp, opt.qp, opt.qp, opt.minqp, opt.maxqp, opt.minqp,
               opt.maxqp, opt.minqp, opt.maxqp, 0, 0, 0, 0, opt.skip, opt.rc == 3);
    else
        PACKET(P_RATE_PICTURE, opt.qp, opt.minqp, opt.maxqp, 0, 0, opt.skip, opt.rc == 3);
}

static int open_session(void)
{
    start_job(0);
    operation(OP_INITIALIZE);
    PACKET(P_INIT, opt.hevc ? 0 : 1, shape.w, shape.h, shape.w - opt.w, shape.h - opt.h, opt.pre,
           !!opt.pre, 0);
    PACKET(P_LAYERS, 1, 1);
    PACKET(P_RATE_SESSION, opt.rc, 64);
    PACKET(P_LATENCY, 1000);
    rate_packets();
    operation(OP_INIT_RATE);
    operation(OP_INIT_RATE_BUFFER);
    return submit(1);
}

static int load_picture(FILE *in)
{
    uint32_t bytes = opt.w * shape.sample_size;
    uint64_t at = base + INPUT_OFFSET;

    for (uint32_t i = 0; i < shape.lines; i++, at += shape.pitch * shape.sample_size)
        if (fread(gpu_ptr(c, 0, at), 1, bytes, in) != bytes)
            return 0;
    return 1;
}

static void h264_packets(uint32_t k, FILE *out)
{
    PACKET(P_H264_SLICES, 0, shape.slice_blocks);
    PACKET(P_H264_MISC, opt.cip, opt.cabac, opt.initidc, opt.hpel, opt.qpel, opt.cabac ? 77 : 66,
           51);
    PACKET(P_H264_DEBLOCK, opt.deblock ? opt.deblock - 1 : 1, opt.alpha, opt.beta, opt.cqpo,
           opt.cqpo);
    if (is_key(k))
        h264_headers(out);
    h264_slice_header(k);
}

static void hevc_packets(uint32_t k, FILE *out)
{
    PACKET(P_HEVC_SLICES, 0, shape.slice_blocks, shape.slice_blocks);
    PACKET(P_HEVC_MISC, 0, !opt.amp, opt.sis, opt.cip, 0, opt.hpel, opt.qpel, has_block_qp());
    PACKET(P_HEVC_DEBLOCK, 1, !opt.deblock, opt.beta, opt.alpha, opt.cqpo, opt.cqpo, !opt.sao);
    if (is_key(k)) {
        hevc_vps(out);
        hevc_sps(out);
        hevc_pps(out);
    }
    hevc_slice_header(k);
}

static void picture_packet(uint32_t k)
{
    uint64_t luma = base + INPUT_OFFSET;

    begin(P_PICTURE);
    word(is_intra(k) ? 2 : 1);
    word(opt.bssize - opt.bsofs);
    address(luma);
    address(is_rgb() ? luma : luma + (uint64_t)shape.pitch * shape.sample_size * opt.h);
    word(shape.pitch);
    word(shape.pitch / 2);
    word(opt.swz);
    word(is_intra(k) ? 0xffffffff : (k - 1) % shape.slots);
    word(k % shape.slots);
    end();
}

/* Where the small pictures of the first search end. */
static uint32_t store_offset(void)
{
    uint32_t height = align(opt.h, shape.block);

    return opt.pre ? align(align(shape.w / 4, 256) * height / 4, 256) * 4 : 0;
}

/* Offsets of the pictures in the store. */
static void picture_offsets(uint32_t at, uint32_t count)
{
    for (uint32_t i = 0; i < CONTEXT_PICTURES; i++, at += shape.size) {
        word(i < count ? at : 0);
        word(i < count ? at + shape.luma_size : 0);
    }
}

static void context_packet(void)
{
    uint32_t first = store_offset(), input = first + 2 * shape.slots * shape.size;

    begin(P_CONTEXT);
    address(base + DPB_OFFSET);
    word(opt.rsw);
    word(shape.dpb_pitch);
    word(shape.dpb_pitch);
    word(shape.slots);
    picture_offsets(first, shape.slots);
    word(shape.dpb_pitch);
    word(shape.dpb_pitch);
    picture_offsets(first + shape.slots * shape.size, opt.pre ? shape.slots : 0);
    word(opt.pre ? input : 0); /* NV12 input of the first search */
    word(opt.pre ? input + shape.luma_size : 0);
    word(0);
    word(opt.pre ? input : 0); /* RGB input */
    word(opt.pre ? input + shape.luma_size : 0);
    word(opt.pre ? input + 2 * shape.luma_size : 0);
    end();
}

/* A better box in the middle and a worse column at the left. */
static void qp_map_packet(void)
{
    uint64_t at = base + QP_MAP_OFFSET;
    uint32_t x, y;

    for (y = 0; opt.roi && y < shape.rows; y++) {
        for (x = 0; x < shape.cols; x++, at += 4) {
            int inside = x * 4 >= shape.cols && x * 4 < shape.cols * 3 && y * 4 >= shape.rows &&
                         y * 4 < shape.rows * 3;

            gpu_w32(c, 0, at, inside ? -opt.roi : x ? 0 : opt.roi);
        }
    }
    begin(P_QP_MAP);
    word(!opt.roi ? 0 : opt.rc ? 4 : 1);
    address(opt.roi ? base + QP_MAP_OFFSET : 0);
    word(0);
    end();
}

static void output_packets(void)
{
    begin(P_STREAM);
    word(0);
    address(base + STREAM_OFFSET);
    word(opt.bssize);
    word(opt.bsofs);
    end();
    begin(P_FEEDBACK);
    word(0);
    address(base + FEEDBACK_OFFSET);
    word(16);
    word(40);
    end();
}

static uint32_t preset(void)
{
    if (opt.preset == 2)
        return OP_PRESET_FIRST + 2;
    return OP_PRESET_FIRST + (opt.preset == 1 || (opt.hevc && opt.sao));
}

static int encode_picture(uint32_t k, FILE *out)
{
    for (uint32_t i = 0; i < 64; i++)
        gpu_w32(c, 0, base + FEEDBACK_OFFSET + i * 4, 0);
    start_job(1);
    PACKET(P_LAYER, opt.tid);
    PACKET(P_QUALITY, opt.vbaq, 0, 0, !!opt.pre, 0);
    if (opt.hevc)
        hevc_packets(k, out);
    else
        h264_packets(k, out);
    picture_packet(k);
    if (!opt.hevc)
        PACKET(P_H264_PICTURE, 0, 0, 0, 0xffffffff);
    context_packet();
    output_packets();
    PACKET(P_REFRESH, opt.refresh, opt.ofs, opt.rsize);
    qp_map_packet();
    PACKET(P_INPUT, opt.vol, is_rgb(), is_rgb() ? opt.irange : 1, is_rgb(), 0,
           opt.fmt == 1 || opt.fmt == 5 || opt.fmt == 8, opt.fmt);
    PACKET(P_OUTPUT, opt.vol, opt.orange, opt.loc, opt.ten);
    operation(preset());
    operation(OP_ENCODE);
    return submit(k + 2);
}

static uint32_t write_picture(FILE *out)
{
    const uint32_t *feedback = (uint32_t *)gpu_ptr(c, 0, base + FEEDBACK_OFFSET);
    uint32_t size = feedback[1] ? feedback[6] - feedback[8] : 0;

    if (size > MAX_STREAM)
        return 0;
    fwrite(gpu_ptr(c, 0, base + STREAM_OFFSET + opt.bsofs), 1, size, out);
    return size;
}

int main(int argc, char **argv)
{
    uint32_t k, total = 0;
    FILE *in, *out;

    c = vcn_new();
    if (argc < 5 || vcn_load(c, argv[1]) || !(in = fopen(argv[2], "rb")) ||
        !(out = fopen(argv[4], "wb"))) {
        fprintf(stderr, "usage: run_enc <fw> <in.yuv> <trace|/dev/null> <out> [option=value...]\n");
        return 2;
    }
    if (parse_options(argc - 5, argv + 5))
        return 2;
    find_shape();
    mode = device_mode();
    if (device_open(c, mode, argv[1], 96 << 20))
        return 3;
    if (!fits()) {
        fprintf(stderr, "pictures too large\n");
        return 2;
    }
    base = c->bo_va;
    start_ring(argv[3]);
    if (!open_session())
        return 1;
    for (k = 0; k < opt.n && load_picture(in) && encode_picture(k, out); k++)
        total += write_picture(out);

    start_job(0);
    operation(OP_CLOSE);
    submit(opt.n + 2);
    printf("%u of %u pictures, %u bytes\n", k, opt.n, total);
    fclose(out);
    if (c->trace)
        fclose(c->trace);
    return k != opt.n;
}
