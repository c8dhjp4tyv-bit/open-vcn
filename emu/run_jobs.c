// SPDX-License-Identifier: GPL-2.0-only
/* Decode a job file made by scripts/mkjob*.py.  The firmware runs in the emulator and
 * drives the console's engine.  NATIVE=1 runs the driver's firmware on the real VCPU,
 * NATIVE=1 OWN=1 runs <fw> there, and MOCK=1 needs no hardware.  See device.h.
 *
 * A job file is a struct job_file, for VP9 the first probability tables, and for each
 * picture the size of the message, the size of the data, and both. */
#include "device.h"
#include "ports.h"
#include "regs.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define JOB_MAGIC 0x424a4356 /* "VCJB" */

struct job_file {
    uint32_t magic;
    uint32_t width, height;
    uint32_t pitch, lines;
    uint32_t target_size;
    uint32_t pictures;
    uint32_t codec; /* JOB_*, and a flag above bit 8: the message ends with scaling lists */
};

/* The high bits of the data size: 1 first, 3 second field of a picture. */
#define DATA_SIZE(v)   ((v) & 0x3fffffff)
#define DATA_FIELD(v)  ((v) >> 30)

#define RING_DWORDS    1024
#define MAX_MESSAGE    0x1800
#define MAX_DATA       0x600000
#define VP9_TABLES     2304
#define VP9_PROBS      2560 /* for each picture */
#define SCALING_BYTES  992
#define CONTEXT_OFFSET 0x120000 /* behind the session buffer */
#define DPB_OFFSET     0x1000000

/* Where things are in the GPU buffer. */
static struct {
    uint64_t ring, fence, ib, session;
    uint64_t message, scaling, feedback, probs;
    uint64_t data, dpb, context, target;
} mem;

static struct vcn *c;
static enum mode mode;
static int quiet;
static uint32_t ring_pos, ib_pos;

static uint64_t align(uint64_t v, uint64_t a) { return (v + a - 1) & ~(a - 1); }

static void w32(uint64_t va, uint32_t v) { gpu_w32(c, 0, va, v); }

static void copy_to_gpu(uint64_t va, const uint32_t *data, uint32_t bytes)
{
    for (uint32_t i = 0; i < bytes; i += 4)
        w32(va + i, data[i / 4]);
}

/* Both take pairs of register and value. */
static void ring(uint32_t r, uint32_t v)
{
    w32(mem.ring + (ring_pos++ % RING_DWORDS) * 4, r);
    w32(mem.ring + (ring_pos++ % RING_DWORDS) * 4, v);
}

static void ib(uint32_t r, uint32_t v)
{
    w32(mem.ib + ib_pos++ * 4, r);
    w32(mem.ib + ib_pos++ * 4, v);
}

static void ib_buffer(uint32_t command, uint64_t va)
{
    ib(DRV_GPCOM_VCPU_DATA0, (uint32_t)va);
    ib(DRV_GPCOM_VCPU_DATA1, (uint32_t)(va >> 32));
    ib(DRV_GPCOM_VCPU_CMD, command << 1);
}

static void kernel_command(uint32_t command) { ring(DRV_GPCOM_VCPU_CMD, KMD_CMD | command << 1); }

/* The ring as vcn_v2_0.c fills it. */
static void fill_ring(uint32_t seq)
{
    while (ib_pos & 15)
        ib(DRV_NO_OP, 0);
    ring(DRV_GPCOM_VCPU_DATA0, 0);
    kernel_command(KMD_PACKET_START);
    ring(DRV_RBC_IB_VMID, 0);
    ring(DRV_RBC_IB_BAR_LOW, (uint32_t)mem.ib);
    ring(DRV_RBC_IB_BAR_HIGH, (uint32_t)(mem.ib >> 32));
    ring(DRV_RBC_IB_SIZE, ib_pos);
    ring(DRV_CONTEXT_ID, seq);
    ring(DRV_GPCOM_VCPU_DATA0, (uint32_t)mem.fence);
    ring(DRV_GPCOM_VCPU_DATA1, (uint32_t)(mem.fence >> 32));
    kernel_command(KMD_FENCE);
    ring(DRV_GPCOM_VCPU_DATA0, 0);
    ring(DRV_GPCOM_VCPU_DATA1, 0);
    kernel_command(KMD_TRAP);
    kernel_command(KMD_PACKET_END);
    while (ring_pos & 15)
        ring(DRV_NO_OP, 0);
    ib_pos = 0;
}

static int fence_arrived(uint32_t seq) { return gpu_r32(c, 0, mem.fence) == seq; }

static int run_native(uint32_t seq)
{
    uint32_t t;

    __sync_synchronize();
    device_write(UVD_RBC_RB_WPTR, ring_pos % RING_DWORDS);
    for (t = 0; t < 1500 && !fence_arrived(seq); t++)
        usleep(100);
    if (t == 1500 || !quiet)
        printf("job %u: %s %u us rptr %x wptr %x\n", seq, t < 1500 ? "fence" : "NO FENCE", t * 100,
               device_read(UVD_RBC_RB_RPTR), device_read(UVD_RBC_RB_WPTR));
    return t < 1500;
}

static int run_emulated(uint32_t seq)
{
    uint64_t end = c->icount + 30000000;
    uint32_t done = c->job_done;
    int fence;

    c->mmio[UVD_RBC_RB_WPTR] = ring_pos % RING_DWORDS;
    /* AMD's firmware runs these jobs twice and gives no fence. */
    while (!c->stop && c->icount < end && !fence_arrived(seq) && c->job_done < done + 2)
        xt_run(c, 50);
    xt_run(c, 60000);
    fence = fence_arrived(seq);
    printf("job %u: %s done=%u stop=%s pc=%08x\n", seq, fence ? "fence" : "no fence",
           c->job_done - done, xt_stop_name(c->stop), c->fault_pc);
    return !c->stop && (fence || c->job_done > done);
}

static int submit(uint32_t seq)
{
    if (c->trace)
        fprintf(c->trace, "=== job %u\n", seq);
    fill_ring(seq);
    return mode == MODE_NATIVE ? run_native(seq) : run_emulated(seq);
}

/* The largest store and context that the messages of the file ask for. */
static void find_sizes(FILE *f, const struct job_file *job, uint32_t *dpb, uint32_t *context)
{
    static uint32_t m[MAX_MESSAGE / 4];
    long start = ftell(f);
    int vp9 = job->codec == JOB_VP9;
    uint32_t size[2], k, i, at;

    *dpb = *context = 0;
    if (vp9)
        fseek(f, VP9_TABLES, SEEK_CUR);
    for (k = 0; k < job->pictures; k++) {
        if (fread(size, 4, 2, f) != 2 || size[0] > sizeof(m) || fread(m, 1, size[0], f) != size[0])
            break;
        fseek(f, (long)DATA_SIZE(size[1]) + (vp9 ? VP9_PROBS : 0), SEEK_CUR);
        /* m[2] parts, each with its type and its offset */
        for (i = 0; i < m[2] && 28 + i * 16 < size[0]; i++) {
            at = m[7 + i * 4] / 4;
            if (m[6 + i * 4] != 2 || at + 10 > size[0] / 4)
                continue;
            if (m[at + 5] > *dpb)
                *dpb = m[at + 5];
            if (m[at + 9] > *context)
                *context = m[at + 9];
        }
    }
    fseek(f, start, SEEK_SET);
}

/* Returns the size of the whole buffer. */
static uint64_t place_buffers(FILE *f, const struct job_file *job)
{
    uint32_t dpb, context;

    find_sizes(f, job, &dpb, &context);
    mem.ring = 0;
    mem.fence = 0x2000;
    mem.ib = 0x10000;
    mem.session = 0x100000;
    mem.context = CONTEXT_OFFSET;
    mem.message = 0x800000;
    mem.data = 0x900000;
    mem.dpb = DPB_OFFSET;
    mem.target = align(DPB_OFFSET + (uint64_t)dpb, 0x10000);
    if (context > mem.message - mem.context) {
        mem.context = mem.target;
        mem.target = align(mem.context + context, 0x10000);
    }
    mem.feedback = mem.message + 0x1800;
    mem.probs = mem.message + 0x2000;
    return mem.target + job->target_size;
}

static void move_buffers(uint64_t base)
{
    uint64_t *at = (uint64_t *)&mem;

    for (size_t i = 0; i < sizeof(mem) / sizeof(*at); i++)
        at[i] += base;
}

static void start_ring(const char *trace)
{
    if (mode == MODE_NATIVE) {
        device_write(UVD_LMI_RBC_RB_64BIT_BAR_LOW, (uint32_t)mem.ring);
        device_write(UVD_LMI_RBC_RB_64BIT_BAR_HIGH, (uint32_t)(mem.ring >> 32));
        device_write(UVD_RBC_RB_RPTR, 0);
        device_write(UVD_RBC_RB_WPTR, 0);
        return;
    }
    device_boot(c, trace);
    c->mmio[UVD_LMI_RBC_RB_64BIT_BAR_LOW] = (uint32_t)mem.ring;
    c->mmio[UVD_LMI_RBC_RB_64BIT_BAR_HIGH] = (uint32_t)(mem.ring >> 32);
    c->mmio[UVD_RBC_RB_CNTL] = 0x11010100 | 12; /* 2^12 bytes */
}

static int create_session(const struct job_file *job)
{
    int vp9 = job->codec == JOB_VP9;
    /* rvcn_dec_message_header_t with one part, and rvcn_dec_message_create_t */
    const uint32_t create[] = {
        40,
        56,
        1,
        0,
        0x1234,
        0,
        1,
        40,
        16,
        0,
        job->codec,
        0,
        vp9 ? 8192 : job->width,
        vp9 ? 4352 : job->height,
    };

    copy_to_gpu(mem.message, create, sizeof(create));
    ib_buffer(CMD_SESSION_CONTEXT_BUFFER, mem.session);
    ib_buffer(CMD_MSG_BUFFER, mem.message);
    return submit(1);
}

/* Tell the stand-in for the engine which picture comes. */
static void mock_picture(const struct job_file *job, uint32_t data_size)
{
    const uint32_t *message = (uint32_t *)gpu_ptr(c, 0, mem.message), *hevc = message;

    for (uint32_t i = 0; i < message[2]; i++)
        if (message[6 + i * 4] == 13)
            hevc = message + message[7 + i * 4] / 4;
    ports_picture(job->codec, gpu_ptr(c, 0, mem.data), data_size, job->width, job->height, hevc);
}

/* Copy one picture from the file.  Returns 0 at its end. */
static int load_picture(FILE *f, const struct job_file *job, uint32_t *field)
{
    static uint32_t buf[MAX_DATA / 4 + 1];
    uint32_t size[2], i;

    if (fread(size, 4, 2, f) != 2)
        return 0;
    *field = DATA_FIELD(size[1]);
    size[1] = DATA_SIZE(size[1]);
    if (size[0] > MAX_MESSAGE || size[1] > MAX_DATA)
        return 0;
    if (fread(buf, 1, size[0], f) != size[0])
        return 0;
    copy_to_gpu(mem.message, buf, size[0]);
    if (fread(buf, 1, size[1], f) != size[1])
        return 0;
    copy_to_gpu(mem.data, buf, size[1]);
    if (mode == MODE_MOCK)
        mock_picture(job, size[1]);

    if (job->codec == JOB_VP9) {
        if (fread(buf, 1, VP9_PROBS, f) != VP9_PROBS)
            return 0;
        copy_to_gpu(mem.probs, buf, VP9_PROBS);
    } else {
        for (i = 0; i < SCALING_BYTES; i += 4)
            w32(mem.probs + i, 0x10101010); /* flat scaling lists */
    }
    for (i = 0; i < 64; i += 4)
        w32(mem.feedback + i, i < 8 ? 44 : 0);
    return 1;
}

static int decode_picture(const struct job_file *job, uint32_t seq)
{
    ib_buffer(CMD_SESSION_CONTEXT_BUFFER, mem.session);
    ib_buffer(CMD_MSG_BUFFER, mem.message);
    ib_buffer(CMD_DPB_BUFFER, mem.dpb);
    ib_buffer(CMD_CONTEXT_BUFFER, mem.context);
    ib_buffer(job->codec == JOB_VP9 ? CMD_PROB_TBL_BUFFER : CMD_IT_SCALING_TABLE_BUFFER,
              mem.scaling);
    ib_buffer(CMD_FEEDBACK_BUFFER, mem.feedback);
    ib_buffer(CMD_BITSTREAM_BUFFER, mem.data);
    ib_buffer(CMD_DECODING_TARGET_BUFFER, mem.target);
    ib(DRV_ENGINE_CNTL, 1);
    return submit(seq);
}

/* What the firmware left in the session and around the message. */
static uint32_t memory_sum(void)
{
    const uint64_t at[2] = { mem.session, mem.message };
    uint32_t v = 2166136261u;

    for (int k = 0; k < 2; k++)
        for (uint32_t i = 0; i < 0x4000; i += 4)
            v = (v ^ gpu_r32(c, 0, at[k] + i)) * 16777619; /* FNV-1a */
    return v;
}

static int load_vp9_tables(FILE *f)
{
    uint32_t tables[VP9_TABLES / 4];

    if (fread(tables, 1, sizeof(tables), f) != sizeof(tables))
        return -1;
    copy_to_gpu(mem.context, tables, sizeof(tables));
    return 0;
}

int main(int argc, char **argv)
{
    uint32_t k, field, flags, finished = 0, complete = 0;
    struct job_file job;
    uint64_t size;
    FILE *in, *out;

    c = vcn_new();
    if (argc != 5 || vcn_load(c, argv[1]) || !(in = fopen(argv[2], "rb")) ||
        !(out = fopen(argv[4], "wb"))) {
        fprintf(stderr, "usage: run_jobs <fw> <file.job> <trace|/dev/null> <out.nv12>\n");
        return 2;
    }
    if (fread(&job, sizeof(job), 1, in) != 1 || job.magic != JOB_MAGIC) {
        fprintf(stderr, "%s is not a job file\n", argv[2]);
        return 2;
    }
    flags = job.codec >> 8;
    job.codec &= 0xff;
    if (!job.codec)
        job.codec = JOB_H264;
    quiet = job.pictures > 12;

    mode = device_mode();
    size = place_buffers(in, &job);
    if (device_open(c, mode, argv[1], (uint32_t)size))
        return 3;
    if (size > c->bo_size) {
        fprintf(stderr, "picture too large\n");
        return 2;
    }
    mem.scaling = flags ? mem.message + 0x1000 : mem.probs;
    move_buffers(c->bo_va);

    start_ring(argv[3]);
    if (!create_session(&job))
        return 1;
    if (job.codec == JOB_VP9 && load_vp9_tables(in))
        return 2;
    for (k = 0; k < job.pictures && !c->stop && load_picture(in, &job, &field); k++) {
        if (field != 3)
            memset(gpu_ptr(c, 0, mem.target), 0, job.target_size);
        finished += (uint32_t)decode_picture(&job, k + 2);
        complete += gpu_r32(c, 0, mem.feedback + 20); /* what the firmware reports */
        if (mode == MODE_MOCK && c->trace)
            fprintf(c->trace, "M  %08x\n", memory_sum());
        if (field != 1 && !c->stop)
            fwrite(gpu_ptr(c, 0, mem.target), 1, job.target_size, out);
    }
    printf("%u of %u frames finished, %u complete\n", finished, job.pictures, complete);
    fclose(out);
    if (c->trace)
        fclose(c->trace);
    return finished != job.pictures;
}
