// SPDX-License-Identifier: GPL-2.0-only
/* Boot a firmware container and run ring traffic like the amdgpu driver.
 * usage: run <container> [trace-file] */
#include "xtemu.h"
#include <stdlib.h>
#include <string.h>

#define RING 0x100000u
#define FENCE 0x401800u
#define IBVA 0xffff80010cfdc000ull

static int fails;
static void ck(int ok, const char *m) { printf("%s: emu: %s\n", ok ? "PASS" : "FAIL", m); fails += !ok; }

static int rd(struct vcn *c, uint32_t r, uint32_t *v)
{
    if (r == 0x227) { *v = 0x7f; return 1; }                /* LMI_STATUS: clean */
    if (r == 0x1e9 && c->mmio[0x1e8] == 0xa5) { *v = 0x4cf0000; return 1; }
    return 0;
}

static int healthy(struct vcn *c, const char *where)
{
    if (c->stop) printf("  stop in %s: %s addr=%08x pc=%08x\n", where, xt_stop_name(c->stop), c->fault_addr, c->fault_pc);
    if (c->gpu_fault) printf("  gpu fault in %s: vmid %u va %llx\n", where, c->gpu_fault_vmid, (unsigned long long)c->gpu_fault_va);
    return !c->stop && !c->gpu_fault;
}

static uint32_t rp;
static void ring_w(struct vcn *c, uint32_t base, uint32_t v) { gpu_w32(c, 0, base + (rp++ & 1023) * 4, v); }
#define D(o, v) do { ring_w(c, RING, o); ring_w(c, RING, v); } while (0)

#define SHARED 0x500000u
static void sh8(struct vcn *c, uint32_t off, uint8_t v) { *gpu_ptr(c, 0, SHARED + off) = v; }

/* Program the encode ring in the driver's order while the firmware runs.
 * The ring still holds old jobs of another VMID; none may run again. */
static void restart_test(struct vcn *c)
{
    uint32_t base = RING + 0x2000, new_base = RING + 0x4000, i, irq = c->irq_count[119];
    const uint32_t old[] = { 2, 3, 0x138000, 0x8001, 16, 3, 0x777000, 0, 5, 4, 1 };

    for (i = 0; i < 1024; i++) {
        gpu_w32(c, 0, base + i * 4, (i & 63) < 11 ? old[i & 63] : 0);
        gpu_w32(c, 0, new_base + i * 4, 0);
    }
#define STEP xt_run(c, 20000)
    sh8(c, 1, 1); STEP;                                      /* present_flag_0: multi queue */
    sh8(c, 58, 1); STEP;
    c->mmio[0x5e9] = 0x100; STEP; c->mmio[0x5ea] = 0x340; STEP; c->mmio[0x5e9] = 0x340; STEP;
    c->mmio[0x5e6] = new_base; STEP; c->mmio[0x5e7] = 0; STEP; c->mmio[0x5e8] = 1024; STEP;
    sh8(c, 58, 0); STEP;
    ck(healthy(c, "ring restart") && c->irq_count[119] == irq, "no stale job runs while the driver resets a ring");
}

/* What applications can send.  Nothing of it may stop the processor or
 * reach memory and registers of others. */
static uint32_t fence_no = 0x100;

static int decode_ib(struct vcn *c, uint64_t at, const uint32_t *ib, uint32_t n)
{
    uint32_t i;

    for (i = 0; i < n; i++) gpu_w32(c, 1, IBVA + i * 4, ib[i]);
    rp = c->mmio[0x265];
    fence_no++;
    D(0x1e1, 1); D(0x5a7, (uint32_t)at); D(0x5a6, (uint32_t)(at >> 32)); D(0x1e2, n);
    D(0x1fd, fence_no); D(0x504, FENCE); D(0x505, 0); D(0x503, 0x80000000);
    while (rp & 0xf) D(0x53f, 0);
    c->mmio[0x265] = rp & 1023;
    xt_run(c, 60000000);
    return !c->stop && gpu_r32(c, 0, FENCE) == fence_no;
}

static int encode_ib(struct vcn *c, uint64_t at, const uint32_t *ib, uint32_t n)
{
    uint32_t base = c->mmio[0x5e6], i;

    for (i = 0; i < n; i++) gpu_w32(c, 1, IBVA + i * 4, ib[i]);
    fence_no++;
    {
        uint32_t seq[] = { 2, 1, (uint32_t)at, (uint32_t)(at >> 32), n, 3, FENCE, 0, fence_no };
        rp = c->mmio[0x5ea];
        for (i = 0; i < sizeof(seq) / 4; i++) ring_w(c, base, seq[i]);
        while (rp & 63) ring_w(c, base, 0);
    }
    c->mmio[0x5ea] = rp & 1023;
    xt_run(c, 60000000);
    return !c->stop && gpu_r32(c, 0, FENCE) == fence_no;
}

static void hostile_test(struct vcn *c)
{
    const uint32_t secret = FENCE + 0x400, hi = (uint32_t)(IBVA >> 32);
    const uint32_t msg = (uint32_t)IBVA + 0x1000, ses = (uint32_t)IBVA + 0x2000, fb = (uint32_t)IBVA + 0x3000;
    const uint32_t kernel_cmds[] = {
        0x1fd, 0xbadc0de, 0x504, secret, 0x505, 0, 0x503, 0x80000000,           /* fence, VMID 0 */
        0x504, 0x3f000, 0x505, 0x12345678, 0x503, 0x80000008,                   /* system register */
        0x1e1, 0, 0x504, secret, 0x505, 0, 0x54c, 0xbadc0de, 0x503, 0x1000,     /* another VMID */
    };
    const uint32_t event[] = { 0x504, msg, 0x505, hi, 0x54c, 0x1234567, 0x503, 0x1000 };
    const uint32_t odd[] = { 0x504, ses + 1, 0x505, hi, 0x503, 5 << 1, 0x504, msg + 2, 0x505, hi, 0x503, 0, 0x506, 1 };
    const uint32_t radv[] = {
        16, 0x30000001, 2, 0, 20, 0x33000001, fb + 0x40, hi, 0x7654321,         /* engine, write memory */
        24, 1, 0x10014, hi, ses, 1, 20, 2, 0, 77, 1, 8, 0x01000001,             /* session, task, initialize */
        28, 0x15, 0, hi, fb, 16, 40, 8, 0x01000003,                             /* feedback, encode without a size */
    };
    const uint32_t looped[] = { 24, 1, 0x10014, hi, ses, 1, 0, 0, 0, 0, 0xffffffff, 3 };
    uint32_t i, ok;

    gpu_w32(c, 0, secret, 1);
    c->soc[0x3f000 >> 2] = 1;
    ok = decode_ib(c, IBVA, kernel_cmds, sizeof(kernel_cmds) / 4);
    ck(ok && gpu_r32(c, 0, secret) == 1 && c->soc[0x3f000 >> 2] == 1, "an application cannot use the kernel's commands");
    c->gpu_fault = 0;                                        /* its own VMID has nothing at that address */
    ok = decode_ib(c, IBVA, event, sizeof(event) / 4);
    ck(ok && gpu_r32(c, 1, IBVA + 0x1000) == 0x1234567, "decode IB writes an event");
    for (i = 0; i < 64; i++) gpu_w32(c, 1, IBVA + 0x1000 + i * 4, 0x01010101u * i + 57);
    ok = decode_ib(c, IBVA, odd, sizeof(odd) / 4) && decode_ib(c, IBVA + 2, odd, sizeof(odd) / 4) &&
         encode_ib(c, IBVA + 2, looped, sizeof(looped) / 4) && encode_ib(c, IBVA, looped, sizeof(looped) / 4);
    ck(ok, "odd addresses and sizes do not stop the processor");
    c->gpu_fault = 0;
    for (i = 0; i < 0x400; i++) gpu_w32(c, 1, IBVA + 0x2000 + i * 4, 0x03020103u * (i & 1u) + 2u);
    for (i = 0; i < 16; i++) gpu_w32(c, 1, IBVA + 0x3000 + i * 4, 0xffffffff);
    ok = encode_ib(c, IBVA, radv, sizeof(radv) / 4);
    ck(ok && gpu_r32(c, 1, IBVA + 0x3000) == 77 && gpu_r32(c, 1, IBVA + 0x3004) == 0, "a refused encode job reports its failure");
    ck(gpu_r32(c, 1, IBVA + 0x3040) == 0x7654321, "encode IB in Vulkan's form, with an event");
    ck(healthy(c, "hostile input"), "hostile input without exceptions or GPU faults");
}

int main(int argc, char **argv)
{
    struct vcn *c = vcn_new();
    uint32_t i, k;

    if (argc < 2 || vcn_load(c, argv[1])) { fprintf(stderr, "usage: run container [trace]\n"); return 2; }
    if (argc > 2) c->trace = fopen(argv[2], "w");
    c->rd = rd;
    if (getenv("POLL")) c->poll_limit = 1000;
    c->mmio[0x623] = SHARED;                                 /* fw_shared */
    gpu_map(c, 0, SHARED, 0x1000);
    gpu_w32(c, 0, SHARED, 1u << 8);                          /* multi queue flag */
    gpu_map(c, 0, RING, 0x8000);
    gpu_map(c, 0, FENCE & ~0xfffu, 0x1000);
    gpu_map(c, 1, IBVA, 0x4000);
    xt_run(c, getenv("POLL") ? 60000000 : 3000000);
    ck(healthy(c, "boot"), "boot without exceptions");
    ck(c->mmio[0x26f] & 2, "VCPU_REPORT set in UVD_STATUS");

    /* decode ring, as set up by vcn_v2_0_start() */
    c->mmio[0x629] = RING; c->mmio[0x628] = 0; c->mmio[0x263] = 0;
    c->mmio[0x264] = 0; c->mmio[0x265] = 0; c->mmio[0x269] = 0x11010100 | 12;
    for (i = 0; i < 16; i += 2) { gpu_w32(c, 1, IBVA + i * 4, 0x53f); gpu_w32(c, 1, IBVA + i * 4 + 4, 0); }
    for (k = 1; k <= 40; k++) {                              /* wraps the ring */
        D(0x504, 0); D(0x503, 0x80000014);
        D(0x504, 0x69cb4); D(0x505, 0x6fd0b001); D(0x503, 0x80000008);
        D(0x504, 0x69cb4); D(0x505, 0x6fd0b001); D(0x54a, 0xffffffff); D(0x503, 0x8000000c);
        D(0x1e1, 1); D(0x5a7, (uint32_t)IBVA); D(0x5a6, (uint32_t)(IBVA >> 32)); D(0x1e2, 16);
        D(0x1fd, k); D(0x504, FENCE); D(0x505, 0); D(0x503, 0x80000000);
        D(0x504, 0); D(0x505, 0); D(0x503, 0x80000002); D(0x503, 0x80000016);
        while (rp & 0xf) D(0x53f, 0);
        c->mmio[0x265] = rp & 1023;
        xt_run(c, 2000000);
        if (c->stop || gpu_r32(c, 0, FENCE) != k) break;
    }
    if (!getenv("POLL")) {                                   /* the driver's ring test reads SCRATCH9 */
        const uint8_t *p = c->mmio2 + (0x9feffe00u + 0xc09du * 4u - 0x9ff00000u);

        D(0xc01d, 0xdeadbeef);
        while (rp & 0xf) D(0x53f, 0);
        c->mmio[0x265] = rp & 1023;
        xt_run(c, 2000000);
        ck(!c->stop && p[0] == 0xef && p[1] == 0xbe && p[2] == 0xad && p[3] == 0xde, "the driver's ring test");
    }
    ck(healthy(c, "decode ring"), "decode ring without exceptions or GPU faults");
    ck(k == 41, "decode fences written through VMID 0, ring wraps");
    printf("  %u of 40 decode jobs, irq124=%u rptr=%x wptr=%x\n", k - 1, c->irq_count[124], c->mmio[0x264], c->mmio[0x265]);
    ck(c->irq_count[124] == 40, "decode trap raises interrupt source 124");
    ck(c->mmio[0x264] == c->mmio[0x265], "decode rptr reaches wptr");

    for (i = 0; i < 2; i++) {                                /* encode rings */
        uint32_t base = RING + 0x2000 + i * 0x1000, f = FENCE + 0xa0 * (i + 1);
        uint32_t wreg = i ? 0x5e5 : 0x5ea, rreg = i ? 0x5e4 : 0x5e9;
        c->mmio[i ? 0x5e1 : 0x5e6] = base; c->mmio[i ? 0x5e2 : 0x5e7] = 0; c->mmio[i ? 0x5e3 : 0x5e8] = 1024;
        rp = 0;
        ring_w(c, base, 1); while (rp & 63) ring_w(c, base, 0);
        for (k = 1; k <= 40; k++) {
            uint32_t seq[] = { 11, 0x69cb4, 0x1234, 12, 0x69cb4, 0xffffffff, 0x1234,
                               3, f, 0, k, 4, 1 };
            uint32_t j;
            for (j = 0; j < sizeof(seq) / 4; j++) ring_w(c, base, seq[j]);
            while (rp & 63) ring_w(c, base, 0);
            c->mmio[wreg] = rp & 1023;
            xt_run(c, 2000000);
            if (c->stop || gpu_r32(c, 0, f) != k) break;
        }
        ck(healthy(c, "encode ring") && k == 41, i ? "encode ring 1 fences" : "encode ring 0 fences");
        printf("  irq%u=%u irq124=%u rptr=%x wptr=%x\n", 119 + i, c->irq_count[119 + i], c->irq_count[124], c->mmio[rreg], c->mmio[wreg]);
        ck(c->irq_count[119 + i] == 40 && c->irq_count[124] == 40, i ? "encode ring 1 trap is source 120" : "encode ring 0 trap is source 119");
    }
    if (!getenv("POLL"))                                     /* only our own firmware */
        hostile_test(c);
    restart_test(c);
    if (c->trace) fclose(c->trace);
    printf("RESULT: %s\n", fails ? "EMU TESTS FAILED" : "ALL EMU TESTS PASSED");
    vcn_free(c);
    return fails != 0;
}
