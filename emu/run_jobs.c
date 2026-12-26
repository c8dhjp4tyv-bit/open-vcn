// SPDX-License-Identifier: GPL-2.0-only
/* Decode a job file made by scripts/mkjob.py on the console, through
 * /dev/vcn_hil: firmware in the emulator (default), the original on the real
 * VCPU (NATIVE=1) or our image on the real VCPU (NATIVE=1 OWN=1).  MOCK=1 needs
 * no hardware: it only shows what the firmware does, see ports.c.
 * usage: run_jobs <fw> <file.job> <trace|/dev/null> <out.nv12> */
#include "ports.h"
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include "../kmod/hil/vcn_hil.h"

static uint64_t base;
#define RING   (base)
#define FENCE  (base + 0x2000u)
#define IBVA   (base + 0x10000u)
#define SESVA  (base + 0x100000u)      /* 128K session + hw context */
#define MSGVA  (base + 0x800000u)      /* message, scaling tables, feedback */
#define BSVA   (base + 0x900000u)
#define DPBVA  (base + 0x1000000u)
#define CTXVA  (base + ctx_at)
#define DTVA   (base + target_at)

static struct vcn *c;
static int fd, native, mock, quiet;
static uint64_t ctx_at, target_at;
static uint32_t rp, ibn;

static uint32_t hrd(uint32_t r)
{ struct vcn_hil_reg g = { r, 0 }; if (ioctl(fd, VCN_HIL_RD, &g)) { fprintf(stderr, "rd %x: ", r); perror("ioctl"); } return g.v; }
static void hwr(uint32_t r, uint32_t v)
{ struct vcn_hil_reg g = { r, v }; if (ioctl(fd, VCN_HIL_WR, &g)) { fprintf(stderr, "wr %x: ", r); perror("ioctl"); } }
static uint32_t hport(uint32_t p, uint32_t v)
{ struct vcn_hil_reg g = { p, v }; if (ioctl(fd, VCN_HIL_PORT, &g)) { fprintf(stderr, "port %x: ", p); perror("ioctl"); exit(4); } return g.v; }

static uint32_t mport(uint32_t p, uint32_t v) { return ports_move(c, p, v); }

static void hselect(uint32_t p)
{ struct vcn_hil_reg g = { p, 0 }; if (ioctl(fd, VCN_HIL_SELECT, &g)) perror("select"); }

static void w32(struct vcn *c, uint64_t va, uint32_t v) { gpu_w32(c, 0, va, v); }
static void rw(struct vcn *c, uint32_t v) { w32(c, RING + (rp++ & 1023) * 4, v); }
#define D(o, v) do { rw(c, o); rw(c, v); } while (0)
static void iw(struct vcn *c, uint32_t o, uint32_t v) { w32(c, IBVA + ibn++ * 4, o); w32(c, IBVA + ibn++ * 4, v); }
static void cmd(struct vcn *c, uint32_t id, uint64_t va)
{ iw(c, 0x504, (uint32_t)va); iw(c, 0x505, (uint32_t)(va >> 32)); iw(c, 0x503, id << 1); }
static void m32(struct vcn *c, uint32_t off, uint32_t v) { w32(c, MSGVA + off, v); }

/* What the firmware left in memory: session, message with tables and feedback. */
static uint32_t memory_sum(struct vcn *c)
{
    const uint64_t at[2] = { SESVA, MSGVA };
    uint32_t v = 2166136261u, i, k;

    for (k = 0; k < 2; k++)
        for (i = 0; i < 0x4000; i += 4) v = (v ^ gpu_r32(c, 0, at[k] + i)) * 16777619u;
    return v;
}

static int rd(struct vcn *c, uint32_t r, uint32_t *v) { (void)c; (void)r; (void)v; return 0; }

static int submit(struct vcn *c, uint32_t seq)
{
    uint32_t t, d0 = c->job_done;
    uint64_t end;
    int fence;

    while (ibn & 15) iw(c, getenv("PADC") ? 0x1ff : 0x53f, 0);
    if (c->trace) fprintf(c->trace, "=== job %u\n", seq);
    D(0x504, 0); D(0x503, 0x80000014);
    D(0x1e1, 0); D(0x5a7, (uint32_t)IBVA); D(0x5a6, (uint32_t)(IBVA >> 32)); D(0x1e2, ibn);
    if (getenv("PADA")) while (rp & 15) D(0x53f, 0);
    if (getenv("PADB")) { D(0x53f, 0); D(0x53f, 0); D(0x53f, 0); D(0x53f, 0); }
    D(0x1fd, seq); D(0x504, (uint32_t)FENCE); D(0x505, (uint32_t)(FENCE >> 32)); D(0x503, 0x80000000);
    D(0x504, 0); D(0x505, 0); D(0x503, 0x80000002); D(0x503, 0x80000016);
    while (rp & 0xf) D(0x53f, 0);
    ibn = 0;
    if (native) {
        __sync_synchronize();
        hwr(0x265, rp & 1023);
        for (t = 0; t < 1500 && gpu_r32(c, 0, FENCE) != seq; t++) usleep(100);
        if (!quiet) { uint32_t q; printf("fb"); for (q = 0; q < 12; q++) printf(" %x", gpu_r32(c, 0, MSGVA + 0x1800 + q * 4)); puts(""); }
        if (t == 1500 || !quiet)
            printf("job %u: %s %u us rptr %x wptr %x\n", seq, t < 1500 ? "fence" : "NO FENCE", t * 100, hrd(0x264), hrd(0x265));
        return t < 1500;
    }
    c->mmio[0x265] = rp & 1023;
    /* The original firmware runs these jobs twice and gives no fence. */
    end = c->icount + 30000000u;
    while (!c->stop && c->icount < end && gpu_r32(c, 0, FENCE) != seq && c->job_done < d0 + 2u) {
        if (getenv("CALLS") && c->job_done >= d0 + (atoi(getenv("CALLS")) & 1)) c->call_log = 1;
        xt_run(c, 50);
    }
    c->call_log = 0;
    xt_run(c, 60000);
    fence = gpu_r32(c, 0, FENCE) == seq;
    printf("job %u: %s done=%u stop=%s pc=%08x\n", seq, fence ? "fence" : "no fence", c->job_done - d0,
           xt_stop_name(c->stop), c->fault_pc);
    return !c->stop && (fence || c->job_done > d0);
}

/* Place the buffers for the sizes in the decode messages.  Returns the end. */
static uint64_t place(FILE *f, uint32_t pictures, int vp9, uint32_t target)
{
    static uint32_t m[0x1800 / 4];
    uint32_t len[2], k, i, at, dpb = 0, ctx = 0;
    long start = ftell(f);

    if (vp9) fseek(f, 2304, SEEK_CUR);
    for (k = 0; k < pictures; k++) {
        if (fread(len, 4, 2, f) != 2) break;
        len[1] &= 0x3fffffffu;
        if (len[0] > sizeof(m) || fread(m, 1, len[0], f) != len[0]) break;
        fseek(f, (long)len[1] + (vp9 ? 2560 : 0), SEEK_CUR);
        for (i = 0; i < m[2] && 28 + i * 16 < len[0]; i++) {
            at = m[7 + i * 4] / 4;
            if (m[6 + i * 4] != 2 || at + 10 > len[0] / 4) continue;
            if (m[at + 5] > dpb) dpb = m[at + 5];
            if (m[at + 9] > ctx) ctx = m[at + 9];
        }
    }
    fseek(f, start, SEEK_SET);
    at = 0x1000000u;
    ctx_at = 0x120000u;                                      /* behind the session buffer, when it fits */
    target_at = ((uint64_t)at + dpb + 0xffffu) & ~0xffffull;
    if (ctx > 0x6e0000u) {
        ctx_at = target_at;
        target_at = (ctx_at + ctx + 0xffffu) & ~0xffffull;
    }
    return target_at + target;
}

int main(int argc, char **argv)
{
    struct vcn_hil_info info;
    static uint32_t hdr[8], len[2], buf[2 << 20];
    uint32_t i, k, ok = 0, good = 0, field, lists;
    FILE *f, *o;

    c = vcn_new();
    if (argc < 5 || vcn_load(c, argv[1]) || !(f = fopen(argv[2], "rb")) || !(o = fopen(argv[4], "wb"))) {
        fprintf(stderr, "usage: run_jobs <fw> <file.job> <trace> <out.nv12>\n");
        return 2;
    }
    if (fread(hdr, 4, 8, f) != 8 || hdr[0] != 0x424a4356) return 2;
    native = getenv("NATIVE") != NULL;
    mock = getenv("MOCK") != NULL;
    lists = hdr[7] >> 8;                 /* the message block ends with scaling lists */
    hdr[7] &= 0xff;
    quiet = hdr[6] > 12;
    if (mock) {
        info.gpu_addr = 0xf416f00000ull;
        info.bo_size = (uint32_t)place(f, hdr[6], hdr[7] == 0x11, hdr[5]);
        goto begin;
    }
    fd = open("/dev/vcn_hil", O_RDWR);
    if (getenv("OWN")) {
        static uint8_t fw[512 << 10];
        FILE *ff = fopen(argv[1], "rb");
        struct vcn_hil_fw u = { (uintptr_t)fw, 0, 0 };
        u.len = (uint32_t)fread(fw, 1, sizeof(fw), ff);
        fclose(ff);
        if (ioctl(fd, VCN_HIL_LOAD, &u)) { perror("load"); return 3; }
    }
    alarm(50);
    if (fd < 0 || ioctl(fd, native ? VCN_HIL_BEGIN_NATIVE : VCN_HIL_BEGIN, &info)) { perror("vcn_hil"); return 3; }
begin:
    c->bo = mock ? calloc(1, info.bo_size) : mmap(NULL, info.bo_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, VCN_HIL_MMAP_BO);
    if (c->bo == MAP_FAILED) { perror("mmap"); return 3; }
    if (place(f, hdr[6], hdr[7] == 0x11, hdr[5]) > info.bo_size) { fprintf(stderr, "picture too large\n"); return 2; }
    c->bo_va = base = info.gpu_addr;
    c->bo_size = info.bo_size;
    c->hw = !native && !mock; c->hw_rd = hrd; c->hw_wr = hwr; c->rd = mock ? ports_rd : rd; c->poll_limit = 1000;
    if (mock) c->port = mport;
    else if (!native) { c->port = hport; c->select = hselect; }
    if (native) {
        hwr(0x629, (uint32_t)RING); hwr(0x628, (uint32_t)(RING >> 32)); hwr(0x264, 0); hwr(0x265, 0);
    } else {
        for (i = 0; i < 300 && !(c->mmio[0x26f] & 2); i++) xt_run(c, 200000);
        xt_run(c, 200000);
        c->trace = fopen(argv[3], "w");
        c->mmio[0x629] = (uint32_t)RING; c->mmio[0x628] = (uint32_t)(RING >> 32);
        c->mmio[0x269] = 0x11010100 | 12;
    }
    {
        const uint32_t create[14] = { 40, 56, 1, 0, 0x1234, 0, 1, 40, 16, 0, hdr[7] ? hdr[7] : 7, 0, hdr[7] == 0x11 ? 8192 : hdr[1], hdr[7] == 0x11 ? 4352 : hdr[2] };
        for (i = 0; i < 14; i++) m32(c, i * 4, create[i]);
    }
    cmd(c, 5, SESVA); cmd(c, 0, MSGVA);
    if (!submit(c, 1)) return 1;
    if (hdr[7] == 0x11) {                                    /* VP9: probability tables */
        if (fread(buf, 1, 2304, f) != 2304) return 2;
        for (i = 0; i < 2304; i += 4) w32(c, CTXVA + i, buf[i / 4]);
    }
    for (k = 0; k < hdr[6]; k++) {
        if (fread(len, 4, 2, f) != 2) break;
        field = len[1] >> 30;                                /* 1 first, 3 second field of a picture */
        len[1] &= 0x3fffffffu;
        if (len[0] > 0x1800 || len[1] > 0x600000) break;
        if (fread(buf, 1, len[0], f) != len[0]) break;
        for (i = 0; i < len[0]; i += 4) m32(c, i, buf[i / 4]);
        if (fread(buf, 1, len[1], f) != len[1]) break;
        for (i = 0; i < len[1]; i += 4) w32(c, BSVA + i, buf[i / 4]);
        if (mock) {
            const uint32_t *m = (uint32_t *)gpu_ptr(c, 0, MSGVA), *hevc = m;
            for (i = 0; i < m[2]; i++) if (m[6 + i * 4] == 13) hevc = m + m[7 + i * 4] / 4;
            ports_picture(hdr[7] ? hdr[7] : 7, gpu_ptr(c, 0, BSVA), len[1], hdr[1], hdr[2], hevc);
        }
        if (hdr[7] == 0x11) {
            if (fread(buf, 1, 2560, f) != 2560) break;
            for (i = 0; i < 2560; i += 4) m32(c, 0x2000 + i, buf[i / 4]);
        } else
            for (i = 0; i < 992; i += 4) m32(c, 0x2000 + i, 0x10101010);
        for (i = 0; i < 64; i += 4) m32(c, 0x1800 + i, i < 8 ? 44 : 0);
        if (field != 3) memset(gpu_ptr(c, 0, DTVA), 0, hdr[5]);
        cmd(c, 5, SESVA); cmd(c, 0, MSGVA); cmd(c, 1, DPBVA); cmd(c, 0x206, CTXVA);
        cmd(c, hdr[7] == 0x11 ? 4 : 0x204, MSGVA + (lists ? 0x1000 : 0x2000)); cmd(c, 3, MSGVA + 0x1800); cmd(c, 0x100, BSVA); cmd(c, 2, DTVA);
        if (!getenv("NOCNTL")) iw(c, 0x506, 1);
        ok += (uint32_t)submit(c, k + 2);
        good += gpu_r32(c, 0, MSGVA + 0x1800 + 20);          /* what the firmware reports */
        if (mock && c->trace) fprintf(c->trace, "M  %08x\n", memory_sum(c));
        if (c->stop) break;
        if (field != 1) fwrite(gpu_ptr(c, 0, DTVA), 1, hdr[5], o);
    }
    printf("%u of %u frames finished, %u complete\n", ok, hdr[6], good);
    fclose(o);
    if (c->trace) fclose(c->trace);
    return ok != hdr[6];
}
