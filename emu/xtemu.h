/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Small little-endian Xtensa interpreter with a VCN 2.0 memory model.
 * It runs the real firmware image (call0 or windowed ABI) so the binary,
 * not only the C source, can be tested, and register traces compared.
 */
#ifndef XTEMU_H
#define XTEMU_H
#include <stdint.h>
#include <stdio.h>

#define XT_NAR 65536u

enum xt_stop { XT_RUN = 0, XT_ILL, XT_UNALIGNED, XT_BADADDR, XT_BREAK, XT_RETURNED };

struct gpu_page { uint64_t va; uint32_t vmid; uint8_t *mem; struct gpu_page *next; };

struct vcn;
struct vcn {
    uint32_t ar[XT_NAR + 16], wb;      /* unbounded register window stack */
    uint32_t pc, sar, lbeg, lend, lcount, br, ps, ccount, intenable;
    uint32_t sr[256];
    uint64_t icount;
    enum xt_stop stop;
    uint32_t fault_addr, fault_pc;

    uint8_t *fw, *stack, *ctx;         /* cache windows 0, 1, 2 */
    uint32_t mmio[0x4000];             /* indexed by register number R */
    uint8_t mmio2[0x40000];            /* other blocks up to 0x9ff40000 */
    uint32_t ctxreg[0x10000];          /* UVD_CTX_INDEX space */
    uint32_t encreg[0x10000];          /* UVD_ENC_REG_INDEX space */
    uint32_t soc_index;                /* indirect SOC register port */
    uint32_t *soc;                     /* 0x100000 dwords */
    struct gpu_page *pages;

    int call_log;                      /* also log calls and returns */
    FILE *trace;                       /* register trace, or NULL */
    /* Device model hooks; return nonzero when the access was handled. */
    int (*rd)(struct vcn *, uint32_t r, uint32_t *v);
    int (*wr)(struct vcn *, uint32_t r, uint32_t v);
    int (*soc_wr)(struct vcn *, uint32_t reg, uint32_t v);
    void *user;
    int hw;                            /* 1: real registers through hw_rd/hw_wr */
    uint32_t (*hw_rd)(uint32_t r);
    void (*hw_wr)(uint32_t r, uint32_t v);
    uint32_t (*port)(uint32_t port, uint32_t v);  /* VCPU core ports, or NULL */
    void (*select)(uint32_t port);     /* port selected but never used */
    uint32_t (*enc_port)(uint32_t kind, uint32_t v);  /* 0 select, 1 move, 2 wait */
    uint32_t port_sel, port_pending;
    uint8_t *bo; uint64_t bo_va; uint32_t bo_size;  /* real GPU buffer */
    /* Polling breaker: a register read many times in a row gets forced
     * all-ones / zero answers, so idle-hardware waits finish. */
    uint32_t poll_reg, poll_n, poll_limit;
    uint8_t poll_seen[0x20000];
    uint32_t job_done;                 /* writes of 1 to UVD_JOB_DONE */
    uint32_t irq_count[256];           /* interrupts by source id */
    uint32_t gpu_fault;                /* accesses to unmapped GPU pages */
    uint64_t gpu_fault_va; uint32_t gpu_fault_vmid;
};

struct vcn *vcn_new(void);
void vcn_free(struct vcn *);
int vcn_load(struct vcn *, const char *container);
void gpu_map(struct vcn *, uint32_t vmid, uint64_t va, uint32_t len);
uint8_t *gpu_ptr(struct vcn *, uint32_t vmid, uint64_t va);
uint32_t gpu_r32(struct vcn *, uint32_t vmid, uint64_t va);
void gpu_w32(struct vcn *, uint32_t vmid, uint64_t va, uint32_t v);
void xt_step(struct vcn *);
void xt_run(struct vcn *, uint64_t max_insns);
const char *xt_stop_name(enum xt_stop);
#endif
