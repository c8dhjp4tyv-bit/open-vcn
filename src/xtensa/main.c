// SPDX-License-Identifier: GPL-2.0-only
/* Rings, driver commands and decode messages.  The numbers are those of the
 * amdgpu kernel driver and Mesa. */
#include "encode.h"

/* The driver writes to registers by their number in its own part of the space (the
 * *_INTERNAL_OFFSET of vcn_v2_0.c). */
enum {
    DRV_RBC_IB_VMID = 0x1e1, DRV_RBC_IB_SIZE = 0x1e2, DRV_CONTEXT_ID = 0x1fd, DRV_GPCOM_VCPU_CMD = 0x503,
    DRV_GPCOM_VCPU_DATA0 = 0x504, DRV_GPCOM_VCPU_DATA1 = 0x505, DRV_ENGINE_CNTL = 0x506, DRV_GP_SCRATCH8 = 0x54a,
    DRV_GP_SCRATCH10 = 0x54c, DRV_RBC_IB_BAR_HIGH = 0x5a6, DRV_RBC_IB_BAR_LOW = 0x5a7, DRV_SCRATCH9 = 0xc01d,
};

/* Commands of the decode ring: from the kernel (bit 31), and from Mesa as RDECODE_CMD_*. */
#define KMD_CMD         0x80000000u
enum { KMD_FENCE = 0, KMD_TRAP = 1, KMD_WRITE_REG = 4, KMD_REG_READ_COND_WAIT = 6 };
enum {
    CMD_MSG_BUFFER = 0, CMD_DPB_BUFFER = 1, CMD_DECODING_TARGET_BUFFER = 2, CMD_FEEDBACK_BUFFER = 3,
    CMD_PROB_TBL_BUFFER = 4, CMD_SESSION_CONTEXT_BUFFER = 5, CMD_BITSTREAM_BUFFER = 0x100,
    CMD_IT_SCALING_TABLE_BUFFER = 0x204, CMD_CONTEXT_BUFFER = 0x206, CMD_WRITE_MEMORY = 0x800,
};
/* VCN_ENC_CMD_* of the encode rings. */
enum { ENC_CMD_IB = 2, ENC_CMD_FENCE = 3, ENC_CMD_TRAP = 4, ENC_CMD_REG_WRITE = 11, ENC_CMD_REG_WAIT = 12 };
/* RDECODE_CODEC_* */
enum { JOB_H264 = 7, JOB_HEVC = 0x10, JOB_VP9 = 0x11 };

/* 16 KB cache windows at 0x60000000 + n * 16 MB.  The driver owns 0 to 2. */
enum { WIN_RING = 3, WIN_IB = 4, WIN_DATA = 5 };
#define WIN_BYTES        0x4000u

#define SHARED_MEM       0x88000000u    /* struct amdgpu_fw_shared */
#define SHARED_QUEUES    57u            /* one mode byte per ring */
#define QUEUE_RESET      1u
#define FENCE_WINDOW     0xc9000000u

/* System registers are reached through an index and a data port. */
#define SOC_INDEX        0x9ff4fffcu
#define SOC_DATA         0x9ff40000u
#define SOC_FLUSH        0x3fbcu
#define SOC_MEMORY_SLEEP 0x68e04u       /* PCTL_MMHUB_DEEPSLEEP */

#define TIMEOUT          400000u         /* polls, about 20 ms */

volatile struct job job;

static volatile struct {
    u32 data0, data1, data2, mask, fence_value;
    struct addr ib;
    u32 in_ib;
} dec;

int wait_set(u32 r, u32 mask)
{
    u32 n;

    for (n = 0; n < TIMEOUT; n++) {
        if (rd(r) & mask)
            return 1;
    }
    return 0;
}

void ctx_wr(u32 index, u32 value)
{
    wr(UVD_CTX_INDEX, index);
    wr(UVD_CTX_DATA, value);
}

/* Addresses have 48 bits.  The rest comes from an application and may not stick. */
static int same_high(u32 a, u32 b) { return ((a ^ b) & 0xffffu) == 0u; }

/* Show GPU memory in a cache window.  At least 16 KB - 256 bytes of it are
 * usable from the returned address on. */
static u32 map(u32 win, u32 vmid, u32 lo, u32 hi)
{
    u32 cpu = 0x60000000u + (win << 24), shift = (win - 1u) << 2;
    u32 bar = UVD_LMI_VCPU_CACHE3_64BIT_BAR_LOW + ((win - 3u) << 1), n;

    dcache_flush(cpu);
    memw();
    wr(UVD_LMI_VCPU_CACHE_VMIDS_MULTI, (rd(UVD_LMI_VCPU_CACHE_VMIDS_MULTI) & ~(15u << shift)) | ((vmid & 15u) << shift));
    wr(bar, lo & ~255u);
    wr(bar + 1u, hi);
    for (n = 0; n < TIMEOUT; n++) {
        if (rd(bar) == (lo & ~255u) && same_high(rd(bar + 1u), hi))
            break;
    }
    if (n == TIMEOUT)
        engine_stuck();                 /* rather than write to the old address */
    return cpu + (lo & 252u);           /* an unaligned access would stop the processor */
}

u32 map_encoder_ib(u32 vmid, u32 lo, u32 hi) { return map(WIN_IB, vmid, lo, hi); }
u32 map_data(u32 lo, u32 hi) { return map(WIN_DATA, job.vmid, lo, hi); }

/* Write the window back and wait until the data has left the VCPU. */
void flush_data(void)
{
    memw();
    dcache_flush(0x60000000u + (WIN_DATA << 24));
    memw();
    (void)wait_set(UVD_LMI_STATUS, LMI_UMC_WRITE_CLEAN);
}

static void soc_write(u32 reg, u32 value)
{
    MEM32(SOC_INDEX) = reg;
    memw();
    MEM32(SOC_DATA) = value;
    memw();
}

static void soc_wait(u32 reg, u32 mask, u32 value)
{
    u32 n;

    for (n = 0; n < 10u * TIMEOUT; n++) {
        MEM32(SOC_INDEX) = reg;
        memw();
        if ((MEM32(SOC_DATA) & mask) == (value & mask))
            return;
    }
    engine_stuck();                     /* the page tables may be old */
}

/* Fence addresses belong to VMID 0.  The value must be in memory before the
 * interrupt that follows, so wait until all writes are done. */
static void write_fence(u32 lo, u32 hi, u32 value)
{
    u32 n;

    wr(UVD_LMI_VCPU_NC1_64BIT_BAR_LOW, lo & ~255u);
    wr(UVD_LMI_VCPU_NC1_64BIT_BAR_HIGH, hi);
    for (n = 0; n < TIMEOUT; n++) {
        if (rd(UVD_LMI_VCPU_NC1_64BIT_BAR_LOW) == (lo & ~255u) && same_high(rd(UVD_LMI_VCPU_NC1_64BIT_BAR_HIGH), hi))
            break;
    }
    if (n == TIMEOUT)
        engine_stuck();
    MEM32(FENCE_WINDOW + (lo & 252u)) = value;
    memw();
    if (!wait_set(UVD_LMI_STATUS, LMI_UMC_WRITE_CLEAN))
        engine_stuck();                 /* no interrupt before the value is in memory */
    soc_write(SOC_FLUSH, 1u);
}

/* With dynamic power gating the driver leaves it to us which blocks have power. */
enum { POWER_NONE = 0x2aaaa0, POWER_DECODE = 0x2a5550, POWER_ENCODE = 0x155560 };

static void power(u32 config, u32 fence)
{
    u32 off = config & 0x2aaaaau, on = config & 0x155555u, n;

    if (!(rd(UVD_POWER_STATUS) & POWER_STATUS_PG_EN))
        return;
    wr(VCN_POWER_FENCE, fence);
    (void)rd(VCN_POWER_FENCE);
    wr(UVD_POWER_STATUS, rd(UVD_POWER_STATUS) | 2u);
    wr(UVD_PGFSM_CONFIG, config);
    for (n = 0; n < TIMEOUT; n++) {
        if ((rd(UVD_PGFSM_STATUS) & (off | on | on << 1)) == off)
            break;
    }
}

static void begin_work(u32 status)
{
    MEM32(SOC_INDEX) = SOC_MEMORY_SLEEP;
    memw();
    soc_write(SOC_MEMORY_SLEEP, MEM32(SOC_DATA) | 0x80000000u);
    wr(UVD_STATUS, STATUS_READY | status);
}

static void end_work(void)
{
    MEM32(SOC_INDEX) = SOC_MEMORY_SLEEP;
    memw();
    soc_write(SOC_MEMORY_SLEEP, MEM32(SOC_DATA) & ~0x80000000u);
    wr(UVD_STATUS, STATUS_READY);
}

/* The engine does not answer.  Stay busy and give no fence: the driver then
 * runs into its timeout and resets everything.  To go on would let it switch
 * off an engine that still works. */
void engine_stuck(void)
{
    for (;;)
        ;
}

enum { MSG_CREATE = 0, MSG_DECODE = 1 };
enum { PART_DECODE = 2, PART_AVC = 6, PART_HEVC = 13, PART_VP9 = 14, PART_STORE = 16 };

static u32 copy_part(volatile u32 *to, u32 bytes, u32 m, u32 off)
{
    u32 k;

    if ((off & 3u) || off >= WIN_BYTES - 256u - bytes)
        return 0;
    for (k = 0; k < bytes / 4u; k++)
        to[k] = MEM32(m + off + k * 4u);
    return 1;
}

static void read_message(u32 lo, u32 hi)
{
    u32 m = map(WIN_DATA, job.vmid, lo, hi);
    u32 parts = MEM32(m + 8u), type = MEM32(m + 12u), i;

    job.ready = 0;
    if (type == MSG_CREATE) {
        job.fresh = 1;
        if (job.session.lo | job.session.hi) {          /* forget what an older session left */
            MEM32(map_data(job.session.lo, job.session.hi)) = 0;
            flush_data();
        }
    }
    if (type != MSG_DECODE)
        return;
    /* the driver sends the addresses after the message, but not all of them always */
    job.dpb.lo = job.dpb.hi = job.ctx.lo = job.ctx.hi = job.scaling.lo = job.scaling.hi = 0;
    job.bs.lo = job.bs.hi = job.target.lo = job.target.hi = 0;
    job.has_avc = job.has_hevc = job.has_vp9 = job.has_store = 0;
    for (i = 0; i < parts && i < 16u; i++) {
        u32 id = MEM32(m + 24u + i * 16u), off = MEM32(m + 28u + i * 16u), p = m + off;

        if (id == PART_DECODE && !(off & 3u) && off < WIN_BYTES - 448u) {
            job.codec = MEM32(p);
            job.width = MEM32(p + 8u);
            job.height = MEM32(p + 12u);
            job.bs_size = MEM32(p + 16u);
            job.dpb_size = MEM32(p + 20u);
            job.target_size = MEM32(p + 24u);
            job.ctx_size = MEM32(p + 36u);
            job.dpb_pitch = MEM32(p + 72u);
            job.pitch = MEM32(p + 100u);
            job.uv_pitch = MEM32(p + 104u);
            job.chroma_offset = MEM32(p + 144u);
            job.luma_offset = MEM32(p + 136u);
            job.flags = MEM32(p + 4u);
            job.dpb_swizzle = MEM32(p + 84u);
            job.dpb_mode = MEM32(p + 88u);
            job.swizzle = MEM32(p + 112u);
            job.mode = MEM32(p + 116u);
            job.ready = 1;
        } else if (id == PART_AVC) {
            job.has_avc = copy_part(job.avc, sizeof(job.avc), m, off);
        } else if (id == PART_HEVC) {
            job.has_hevc = copy_part(job.hevc, sizeof(job.hevc), m, off);
        } else if (id == PART_VP9) {
            job.has_vp9 = copy_part(job.vp9, sizeof(job.vp9), m, off);
        } else if (id == PART_STORE) {
            job.has_store = copy_part(job.store, sizeof(job.store), m, off);
        }
    }
    job.feedback_number = MEM32(m + 20u);
    job.feedback.lo = job.feedback.hi = 0;
}

static void run_job(void)
{
    u32 ok = 0, p;

    if (!job.ready)
        return;
    job.ready = 0;
    wr(UVD_ENGINE_CNTL, 1u);
    power(POWER_DECODE, 0x1c0u);
    if (job.codec == JOB_H264 && job.has_avc)
        ok = (u32)h264_decode();
    if (job.codec == JOB_HEVC && job.has_hevc)
        ok = (u32)hevc_decode();
    if (job.codec == JOB_VP9 && job.has_vp9)
        ok = (u32)vp9_decode();
    if (job.feedback.lo | job.feedback.hi) {
        p = map_data(job.feedback.lo, job.feedback.hi);
        MEM32(p + 12u) = job.feedback_number;
        MEM32(p + 20u) = ok;
        flush_data();
    }
}

/* For the driver's events: one word of the job's own memory. */
void write_memory(u32 lo, u32 hi, u32 value)
{
    MEM32(map_data(lo, hi)) = value;
    flush_data();
}

static void dec_command(u32 word)
{
    u32 a = dec.data0, b = dec.data1;

    switch (word) {
    /* from the kernel */
    case KMD_CMD | (KMD_FENCE << 1):
        write_fence(a, b, dec.fence_value);
        break;
    case KMD_CMD | (KMD_TRAP << 1):
        wr(UVD_GPCOM_SYS_DATA0, a);
        wr(UVD_GPCOM_SYS_DATA1, b);
        wr(UVD_GPCOM_SYS_CMD, 0);
        break;
    case KMD_CMD | (KMD_WRITE_REG << 1):
        soc_write(a, b);
        break;
    case KMD_CMD | (KMD_REG_READ_COND_WAIT << 1):
        soc_wait(a, dec.mask, b);
        break;
    /* from Mesa */
    case CMD_MSG_BUFFER << 1:
        read_message(a, b);
        break;
    case CMD_DPB_BUFFER << 1:
        job.dpb.lo = a; job.dpb.hi = b;
        break;
    case CMD_DECODING_TARGET_BUFFER << 1:
        job.target.lo = a; job.target.hi = b;
        break;
    case CMD_FEEDBACK_BUFFER << 1:
        job.feedback.lo = a; job.feedback.hi = b;
        break;
    case CMD_BITSTREAM_BUFFER << 1:
        job.bs.lo = a; job.bs.hi = b;
        break;
    case CMD_SESSION_CONTEXT_BUFFER << 1:
        job.session.lo = a; job.session.hi = b;
        break;
    case CMD_PROB_TBL_BUFFER << 1:
    case CMD_IT_SCALING_TABLE_BUFFER << 1:
        job.scaling.lo = a; job.scaling.hi = b;
        break;
    case CMD_CONTEXT_BUFFER << 1:
        job.ctx.lo = a; job.ctx.hi = b;
        break;
    case CMD_WRITE_MEMORY << 1:
        write_memory(a, b, dec.data2);
        break;
    }
}

static void dec_pair(u32 reg, u32 value);

static void run_ib(u32 dwords)
{
    u32 lo = dec.ib.lo, hi = dec.ib.hi, p = 0, i;

    if (dec.in_ib || dwords > 0x10000u)
        return;
    /* nothing of an older job may be used */
    job.ready = 0;
    job.session.lo = job.session.hi = job.bs.lo = job.bs.hi = job.dpb.lo = job.dpb.hi = 0;
    job.target.lo = job.target.hi = job.ctx.lo = job.ctx.hi = job.scaling.lo = job.scaling.hi = 0;
    job.feedback.lo = job.feedback.hi = 0;
    dec.in_ib = 1;
    for (i = 0; i + 1u < dwords; i += 2u) {
        u32 in_window = (i << 2) % 0x3000u;

        if (in_window == 0) {
            u32 at = lo + (i << 2);
            p = map(WIN_IB, job.vmid, at, hi + (at < lo));
        }
        dec_pair(MEM32(p + in_window), MEM32(p + in_window + 4u));
    }
    dec.in_ib = 0;
}

/* The decode ring holds (register, value) pairs with the numbers from the
 * driver's vcn_v2_0.c. */
static void dec_pair(u32 reg, u32 value)
{
    /* An indirect buffer comes from an application.  It must not reach what
     * belongs to the kernel: other VMIDs, fences and system registers. */
    if (dec.in_ib) {
        u32 r = reg & 0xffffu;

        if ((r < DRV_GPCOM_VCPU_CMD || r > DRV_ENGINE_CNTL) && r != DRV_GP_SCRATCH10)
            return;
        if (r == DRV_GPCOM_VCPU_CMD && (value >> 31))
            return;
    }
    switch (reg & 0xffffu) {
    case DRV_GPCOM_VCPU_CMD: dec_command(value); break;
    case DRV_GPCOM_VCPU_DATA0: dec.data0 = value; break;
    case DRV_GPCOM_VCPU_DATA1: dec.data1 = value; break;
    case DRV_GP_SCRATCH8: dec.mask = value; break;
    case DRV_GP_SCRATCH10: dec.data2 = value; break;
    case DRV_CONTEXT_ID: dec.fence_value = value; break;
    case DRV_RBC_IB_VMID: job.vmid = value & 15u; break;
    case DRV_RBC_IB_BAR_LOW: dec.ib.lo = value; break;
    case DRV_RBC_IB_BAR_HIGH: dec.ib.hi = value; break;
    case DRV_RBC_IB_SIZE: run_ib(value); break;
    case DRV_ENGINE_CNTL:
        if (value & 1u)
            run_job();
        break;
    case DRV_SCRATCH9:                  /* the driver's ring test */
        wr(UVD_SCRATCH9, value);
        break;
    }
}

/* Is there work?  While the driver sets a ring up, its registers do not
 * belong together yet; a flag in shared memory says so. */
static int ring_has_work(u32 queue, u32 rptr_reg, u32 wptr_reg)
{
    u32 rptr = rd(rptr_reg), wptr = rd(wptr_reg);

    if (rptr == wptr || (MEM8(SHARED_MEM + SHARED_QUEUES + queue) & QUEUE_RESET))
        return 0;
    return rptr == rd(rptr_reg) && wptr == rd(wptr_reg);
}

static void poll_decode(void)
{
    u32 ring, mask, at, end;

    if (!ring_has_work(0, UVD_RBC_RB_RPTR, UVD_RBC_RB_WPTR))
        return;
    mask = ((1u << (rd(UVD_RBC_RB_CNTL) & 31u)) >> 2) - 1u;
    if (mask < 15u || mask >= WIN_BYTES / 4u)
        return;
    at = rd(UVD_RBC_RB_RPTR) & mask;
    end = rd(UVD_RBC_RB_WPTR) & mask & ~1u;
    ring = map(WIN_RING, rd(UVD_LMI_RBC_RB_VMID), rd(UVD_LMI_RBC_RB_64BIT_BAR_LOW), rd(UVD_LMI_RBC_RB_64BIT_BAR_HIGH));
    begin_work(STATUS_DECODE);
    while (at != end) {
        dec_pair(MEM32(ring + at * 4u), MEM32(ring + at * 4u + 4u));
        at = (at + 2u) & mask;
    }
    wr(UVD_RBC_RB_RPTR, end);
    end_work();
}

/* The encoder uses other memory clients than the decoder. */
void set_job_memory(u32 vmid)
{
    job.vmid = vmid;                    /* for map_data */
    ctx_wr(ixUVD_LMI_VMID_INTERNAL, vmid * 0x111100u);
    ctx_wr(ixUVD_LMI_VMID_INTERNAL2, vmid * 0x1111111u);
    ctx_wr(ixUVD_LMI_VMID_INTERNAL3, vmid * 0x11111u);
    ctx_wr(ixVCN_ENC_VMID, vmid * 0x1110011u);
}

/* Encode rings. */
struct enc_ring { u32 base_lo, base_hi, size, rptr, wptr, queue, irq; };

static u32 enc_ring_base, enc_ring_mask, enc_ring_at;

static u32 enc_next(void)
{
    u32 v = MEM32(enc_ring_base + enc_ring_at * 4u);

    enc_ring_at = (enc_ring_at + 1u) & enc_ring_mask;
    return v;
}

static void poll_encode(const struct enc_ring *r)
{
    u32 end, a, b, c;

    if (!ring_has_work(r->queue, r->rptr, r->wptr))
        return;
    enc_ring_mask = rd(r->size) - 1u;
    if (enc_ring_mask < 15u || enc_ring_mask >= WIN_BYTES / 4u)
        return;
    enc_ring_at = rd(r->rptr) & enc_ring_mask;
    end = rd(r->wptr) & enc_ring_mask;
    enc_ring_base = map(WIN_RING, 0, rd(r->base_lo), rd(r->base_hi));
    begin_work(STATUS_ENCODE);
    while (enc_ring_at != end) {
        switch (enc_next()) {
        case ENC_CMD_IB:                /* vmid, address, size */
            a = enc_next(); b = enc_next(); c = enc_next();
            power(POWER_ENCODE, 1u);
            encode_ib(a & 15u, b, c, enc_next());
            power(POWER_NONE, 0x1ffu);
            break;
        case ENC_CMD_FENCE:
            a = enc_next(); b = enc_next(); c = enc_next();
            write_fence(a, b, c);
            break;
        case ENC_CMD_TRAP:
            wr(UVD_CXW_WR, r->irq);
            (void)rd(UVD_CXW_WR);
            wr(UVD_CXW_WR, CXW_WR_STAT);
            (void)rd(UVD_CXW_WR);
            break;
        case ENC_CMD_REG_WRITE:
            a = enc_next(); b = enc_next();
            soc_write(a, b);
            break;
        case ENC_CMD_REG_WAIT:
            a = enc_next(); b = enc_next(); c = enc_next();
            soc_wait(a, b, c);
            break;
        }
    }
    wr(r->rptr, end);
    end_work();
}

void fw_main(void)
{
    static const struct enc_ring general = {
        UVD_RB_BASE_LO, UVD_RB_BASE_HI, UVD_RB_SIZE, UVD_RB_RPTR, UVD_RB_WPTR, 1, 119
    };
    static const struct enc_ring low_latency = {
        UVD_RB_BASE_LO2, UVD_RB_BASE_HI2, UVD_RB_SIZE2, UVD_RB_RPTR2, UVD_RB_WPTR2, 2, 120
    };

    dec.mask = 0xffffffffu;
    job.fresh = 1;
    ctx_wr(ixUVD_LMI_VMID_INTERNAL, 0);                   /* uncached windows use VMID 0 */
    wr(UVD_VCPU_NONCACHE_OFFSET1, 0);
    wr(UVD_VCPU_NONCACHE_SIZE1, 0x1fffffu);
    power(POWER_NONE, 0x1ffu);
    wr(UVD_STATUS, STATUS_READY);         /* tell the driver we are up */
    for (;;) {
        poll_decode();
        poll_encode(&general);
        poll_encode(&low_latency);
    }
}
