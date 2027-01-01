// SPDX-License-Identifier: GPL-2.0-only
#include "xtemu.h"
#include "regs.h"
#include <stdlib.h>
#include <string.h>

#define FW_SIZE    0x1000000
#define STACK_SIZE 0x1000000
#define CTX_SIZE   0x1000000
#define MM_R0      0x9feffe00u

static uint32_t le32(const uint8_t *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}
static void se32(uint8_t *p, uint32_t v)
{
    p[0] = v;
    p[1] = v >> 8;
    p[2] = v >> 16;
    p[3] = v >> 24;
}

struct vcn *vcn_new(void)
{
    struct vcn *c = calloc(1, sizeof(*c));
    c->fw = calloc(1, FW_SIZE);
    c->stack = calloc(1, STACK_SIZE);
    c->ctx = calloc(1, CTX_SIZE);
    c->soc = calloc(0x100000, 4);
    c->pc = 0x60000180;
    c->ps = 0x1f;
    return c;
}

void vcn_free(struct vcn *c)
{
    while (c->pages) {
        struct gpu_page *n = c->pages->next;
        free(c->pages->mem);
        free(c->pages);
        c->pages = n;
    }
    free(c->fw);
    free(c->stack);
    free(c->ctx);
    free(c->soc);
    free(c);
}

/* Container: 0x100-byte file header, payload whose first 0x100 bytes sit
 * below cache window 0. */
int vcn_load(struct vcn *c, const char *path)
{
    FILE *f = fopen(path, "rb");
    long n;
    if (!f)
        return -1;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    if (n < 0x200 || n > (long)FW_SIZE) {
        fclose(f);
        return -1;
    }
    fseek(f, 0x200, SEEK_SET);
    n = (long)fread(c->fw, 1, (size_t)n - 0x200, f);
    fclose(f);
    return n > 0 ? 0 : -1;
}

void gpu_map(struct vcn *c, uint32_t vmid, uint64_t va, uint32_t len)
{
    uint64_t p;
    for (p = va & ~0xfffull; p < va + len; p += 0x1000) {
        struct gpu_page *g;
        for (g = c->pages; g; g = g->next)
            if (g->va == p && g->vmid == vmid)
                break;
        if (g)
            continue;
        g = calloc(1, sizeof(*g));
        g->va = p;
        g->vmid = vmid;
        g->mem = calloc(1, 0x1000);
        g->next = c->pages;
        c->pages = g;
    }
}

uint8_t *gpu_ptr(struct vcn *c, uint32_t vmid, uint64_t va)
{
    struct gpu_page *g, **pp;
    if (c->bo && va >= c->bo_va && va < c->bo_va + c->bo_size)
        return c->bo + (va - c->bo_va);
    for (pp = &c->pages; (g = *pp); pp = &g->next)
        if (g->va == (va & ~0xfffull) && g->vmid == vmid) {
            *pp = g->next;
            g->next = c->pages;
            c->pages = g; /* move to front */
            return g->mem + (va & 0xfff);
        }
    return NULL;
}
uint32_t gpu_r32(struct vcn *c, uint32_t vmid, uint64_t va)
{
    uint8_t *p = gpu_ptr(c, vmid, va);
    return p ? le32(p) : 0;
}
void gpu_w32(struct vcn *c, uint32_t vmid, uint64_t va, uint32_t v)
{
    uint8_t *p = gpu_ptr(c, vmid, va);
    if (p)
        se32(p, v);
}

static void fault(struct vcn *c, enum xt_stop s, uint32_t a)
{
    if (!c->stop) {
        c->stop = s;
        c->fault_addr = a;
        c->fault_pc = c->pc;
    }
}

/* Non-register memory: returns a host pointer or NULL. */
static uint8_t *mem_ptr(struct vcn *c, uint32_t a)
{
    static uint8_t sink[8];
    uint32_t win = (a >> 24) - 0x60, vmid;
    uint64_t va;
    uint8_t *p;

    if (win == 0)
        return c->fw + (a & 0xffffff);
    if (win == 1)
        return c->stack + (a & 0xffffff);
    if (win == 2)
        return c->ctx + (a & 0xffffff);
    if (win >= 3 && win <= 8) {
        uint32_t r = 0x5b2 + (win - 3) * 2; /* CACHE3..8 BAR */
        va = ((uint64_t)c->mmio[r + 1] << 32 | c->mmio[r]) + (a & 0xffffff);
        vmid = c->mmio[UVD_LMI_VCPU_CACHE_VMIDS_MULTI] >> ((win - 1) * 4) & 0xf;
    } else if (a >= 0xc9000000u && a < 0xca000000u) { /* NC1 */
        va = ((uint64_t)c->mmio[UVD_LMI_VCPU_NC1_64BIT_BAR_HIGH] << 32 |
              c->mmio[UVD_LMI_VCPU_NC1_64BIT_BAR_LOW]) +
             (a & 0xffffff);
        vmid = c->ctxreg[0x99] >> 4 & 0xf;
    } else if (a >= 0x88000000u && a < 0x89000000u) { /* NC0 */
        va = ((uint64_t)c->mmio[UVD_LMI_VCPU_NC0_64BIT_BAR_HIGH] << 32 |
              c->mmio[UVD_LMI_VCPU_NC0_64BIT_BAR_LOW]) +
             (a & 0xffffff);
        vmid = c->ctxreg[0x99] & 0xf;                 /* NC0 VMID */
    } else if (a >= 0x8a000000u && a < 0x90000000u) { /* NC2..NC7 */
        uint32_t n = (a >> 24) - 0x8a;
        va = ((uint64_t)c->encreg[0x211 + 2 * n] << 32 | c->encreg[0x210 + 2 * n]) + (a & 0xffffff);
        vmid = c->mmio[UVD_LMI_VCPU_NC_VMIDS_MULTI] >> ((n + 1) * 4) & 0xf;
    } else {
        return NULL;
    }
    p = gpu_ptr(c, vmid, va);
    if (!p) {
        if (!c->gpu_fault++) {
            c->gpu_fault_va = va;
            c->gpu_fault_vmid = vmid;
        }
        memset(sink, 0, sizeof(sink));
        return sink + (a & 3);
    }
    return p;
}

static int is_mmio(uint32_t a) { return a >= 0x9ff00000u && a < 0xa0000000u; }

/* Registers that belong to the VCPU side (ring pointers, cache windows,
 * status, host interrupts).  With real hardware attached they stay in the
 * model, because the real VCPU is parked and the kernel owns them. */
static int hw_reg(struct vcn *c, uint32_t r)
{
    if (!c->hw || r < 0x80)
        return 0;
    if (r >= 0xc000 && r < 0xc100)
        return 1;
    if (r >= 0xc00)
        return 0;
    if (r == UVD_LMI_VCPU_CACHE_VMID || r == UVD_MASTINT_EN || (r >= 0x222 && r <= 0x223) ||
        r == UVD_GPCOM_SYS_CMD || (r >= 0x242 && r <= 0x257) || r == UVD_CXW_WR ||
        (r >= 0x261 && r <= 0x269) || r == UVD_STATUS || r == UVD_CONTEXT_ID ||
        (r >= 0x583 && r <= 0x585) || (r >= 0x5ac && r <= 0x5bd) || (r >= 0x5e1 && r <= 0x5ea) ||
        (r >= 0x620 && r <= 0x623) || (r >= 0x626 && r <= 0x629))
        return 0;
    if ((r == UVD_ENC_REG_DATA) && c->mmio[UVD_ENC_REG_INDEX] >= 0x210 &&
        c->mmio[UVD_ENC_REG_INDEX] <= 0x21b)
        return 0;
    return 1;
}

static uint32_t mmio_rd1(struct vcn *c, uint32_t a);
static uint32_t mmio_rd(struct vcn *c, uint32_t a)
{
    uint32_t id =
        a == 0x9ff40000u ? 0x10000 | (c->soc_index >> 2 & 0xffff) : (a - MM_R0) >> 2 & 0xffff;
    FILE *t = c->trace;
    uint32_t v;

    if (id == c->poll_reg)
        c->poll_n++;
    else {
        c->poll_reg = id;
        c->poll_n = 0;
    }
    if (c->poll_n > 3)
        c->trace = NULL; /* fold poll loops */
    v = mmio_rd1(c, a);
    c->trace = t;
    if (c->poll_limit && c->poll_n >= c->poll_limit && !(a != 0x9ff40000u && hw_reg(c, id))) {
        v = (c->poll_n - c->poll_limit) / 8 & 1 ? 0 : 0xffffffffu;
        if (!c->poll_seen[id]) {
            c->poll_seen[id] = 1;
            if (t)
                fprintf(t, "POLL %05x pc=%08x\n", id, c->pc);
        }
    }
    return v;
}
static uint32_t mmio_rd1(struct vcn *c, uint32_t a)
{
    uint32_t r = (a - MM_R0) >> 2, v = 0;

    if (a == 0x9ff40000u) {
        v = c->soc[c->soc_index >> 2 & 0xfffff];
        if (c->trace)
            fprintf(c->trace, "SR %05x = %08x\n", c->soc_index, v);
        return v;
    }
    if (a == 0x9ff4fffcu)
        return c->soc_index;
    if (hw_reg(c, r)) {
        v = c->hw_rd(r);
    } else if (r < 0x4000) {
        if (c->rd && c->rd(c, r, &v))
            ;
        else if (r == UVD_CTX_DATA)
            v = c->ctxreg[c->mmio[UVD_CTX_INDEX] & 0xffff];
        else if (r == UVD_ENC_REG_DATA)
            v = c->encreg[c->mmio[UVD_ENC_REG_INDEX] & 0xffff];
        else
            v = c->mmio[r];
    } else if (a < 0x9ff40000u) {
        v = le32(c->mmio2 + (a - 0x9ff00000u));
        if (a >= 0x9ff30150u && a <= 0x9ff30164u)
            v = (uint32_t)(c->icount >> 4);
    }
    if (c->trace)
        fprintf(c->trace, "R  %04x = %08x @%08x\n", r, v, c->pc);
    return v;
}

static void mmio_wr(struct vcn *c, uint32_t a, uint32_t v)
{
    uint32_t r = (a - MM_R0) >> 2;

    if (a == 0x9ff4fffcu) {
        c->soc_index = v;
        return;
    }
    if (a == 0x9ff40000u) {
        if (c->trace)
            fprintf(c->trace, "SW %05x = %08x\n", c->soc_index, v);
        c->soc[c->soc_index >> 2 & 0xfffff] = v;
        return;
    }
    if (c->trace && r != UVD_CTX_INDEX) {
        if (r == UVD_CTX_DATA)
            fprintf(c->trace, "CW %04x = %08x\n", c->mmio[UVD_CTX_INDEX], v);
        else
            fprintf(c->trace, "W  %04x = %08x\n", r, v);
    }
    if (r >= 0x4000) {
        if (a < 0x9ff40000u)
            se32(c->mmio2 + (a - 0x9ff00000u), v);
        return;
    }
    if (r == UVD_JOB_DONE && v == 1)
        c->job_done++;
    if (hw_reg(c, r))
        c->hw_wr(r, v);
    if (r == UVD_LMI_VCPU_CACHE_VMID && (v & 0xf)) { /* window 0 VMID */
        if (!c->gpu_fault++) {
            c->gpu_fault_va = 0x60000000;
            c->gpu_fault_vmid = v & 0xf;
        }
    }
    if (r == UVD_GPCOM_SYS_CMD)
        c->irq_count[124]++; /* GPCOM_SYS_CMD */
    if (r == UVD_CXW_WR && !(v >> 31))
        c->irq_count[v & 0xff]++; /* CXW_WR */
    if (r == UVD_CTX_DATA)
        c->ctxreg[c->mmio[UVD_CTX_INDEX] & 0xffff] = v;
    else if (r == UVD_ENC_REG_DATA)
        c->encreg[c->mmio[UVD_ENC_REG_INDEX] & 0xffff] = v;
    else
        c->mmio[r] = v;
}

static uint32_t load(struct vcn *c, uint32_t a, int n)
{
    uint8_t *p;
    if (a & (uint32_t)(n - 1)) {
        fault(c, XT_UNALIGNED, a);
        return 0;
    }
    if (is_mmio(a)) {
        uint32_t v = mmio_rd(c, a & ~3) >> ((a & 3) * 8);
        return n == 4 ? v : v & ((1u << (n * 8)) - 1);
    }
    if (!(p = mem_ptr(c, a))) {
        fault(c, XT_BADADDR, a);
        return 0;
    }
    return n == 4 ? le32(p) : n == 2 ? (uint32_t)(p[0] | p[1] << 8) : p[0];
}

static void store(struct vcn *c, uint32_t a, uint32_t v, int n)
{
    uint8_t *p;
    if (a & (uint32_t)(n - 1)) {
        fault(c, XT_UNALIGNED, a);
        return;
    }
    if (is_mmio(a)) {
        if (n == 4)
            mmio_wr(c, a, v);
        else
            fault(c, XT_BADADDR, a);
        return;
    }
    if (!(p = mem_ptr(c, a))) {
        fault(c, XT_BADADDR, a);
        return;
    }
    p[0] = v;
    if (n > 1)
        p[1] = v >> 8;
    if (n > 2) {
        p[2] = v >> 16;
        p[3] = v >> 24;
    }
}

#define A(n)     c->ar[c->wb + (n)]
#define SX(v, b) ((int32_t)((uint32_t)(v) << (32 - (b))) >> (32 - (b)))

static void do_call(struct vcn *c, int n, uint32_t ret, uint32_t target)
{
    if (n == 0)
        A(0) = ret;
    else {
        A(4 * n) = (uint32_t)n << 30 | (ret & 0x3fffffff);
        c->ps = (c->ps & ~0x30000) | (uint32_t)n << 16;
    }
    c->pc = target;
}

static void do_retw(struct vcn *c)
{
    uint32_t a0 = A(0), n = a0 >> 30;
    if (n == 0 || c->wb < 4 * n) {
        fault(c, XT_RETURNED, a0);
        return;
    }
    c->pc = (a0 & 0x3fffffff) | (c->pc & 0xc0000000u);
    c->wb -= 4 * n;
}

static uint32_t rsr(struct vcn *c, uint32_t n)
{
    switch (n) {
    case 0: return c->lbeg;
    case 1: return c->lend;
    case 2: return c->lcount;
    case 3: return c->sar;
    case 4: return c->br;
    case 72: return c->wb / 4;
    case 228: return c->intenable;
    case 230: return c->ps;
    case 234: return (uint32_t)c->icount + c->ccount;
    default: return c->sr[n];
    }
}
static void wsr(struct vcn *c, uint32_t n, uint32_t v)
{
    switch (n) {
    case 0: c->lbeg = v; break;
    case 1: c->lend = v; break;
    case 2: c->lcount = v; break;
    case 3: c->sar = v & 63; break;
    case 4: c->br = v; break;
    case 72: c->wb = v * 4; break;
    case 228: c->intenable = v; break;
    case 230: c->ps = v; break;
    case 234: c->ccount = v - (uint32_t)c->icount; break;
    default: c->sr[n] = v;
    }
}

static const int32_t b4c[16] = { -1, 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 16, 32, 64, 128, 256 };
static const uint32_t b4cu[16] = {
    32768, 65536, 2, 3, 4, 5, 6, 7, 8, 10, 12, 16, 32, 64, 128, 256
};

void xt_step(struct vcn *c)
{
    uint32_t pc = c->pc, next, v;
    uint8_t *ip = (pc >> 24) == 0x60 ? c->fw + (pc & 0xffffff) : NULL;
    uint32_t b0, b1, b2, op0, t, s, r, op1, op2, imm8;
    int take = 0;

    if (!ip) {
        fault(c, XT_BADADDR, pc);
        return;
    }
    b0 = ip[0];
    b1 = ip[1];
    b2 = ip[2];
    op0 = b0 & 15;
    t = b0 >> 4;
    s = b1 & 15;
    r = b1 >> 4;
    op1 = b2 & 15;
    op2 = b2 >> 4;
    imm8 = b2;
    next = pc + (op0 >= 8 ? 2 : 3);
    c->pc = next;
    c->icount++;

#define ILL                                                                                        \
    do {                                                                                           \
        c->pc = pc;                                                                                \
        fault(c, XT_ILL, pc);                                                                      \
        return;                                                                                    \
    } while (0)
    switch (op0) {
    case 0:
        switch (op1) {
        case 0:
            switch (op2) {
            case 0:
                if (r == 0) {
                    uint32_t m = t >> 2, n = t & 3;
                    if (m == 2 && n == 0)
                        c->pc = A(0);
                    else if (m == 2 && n == 1) {
                        c->pc = pc;
                        do_retw(c);
                    } else if (m == 2 && n == 2)
                        c->pc = A(s);
                    else if (m == 3)
                        do_call(c, (int)n, next, A(s));
                    else
                        ILL;
                } else if (r == 1)
                    A(t) = A(s);
                else if (r == 2)
                    ; /* sync, memw, nop */
                else if (r == 4) {
                    c->pc = pc;
                    fault(c, XT_BREAK, pc);
                    return;
                } else if (r == 6) {
                    v = c->ps;
                    c->ps = (c->ps & ~15) | s;
                    A(t) = v;
                } else if (r == 7)
                    ; /* waiti */
                else
                    ILL;
                break;
            case 1: A(r) = A(s) & A(t); break;
            case 2: A(r) = A(s) | A(t); break;
            case 3: A(r) = A(s) ^ A(t); break;
            case 4:
                switch (r) {
                case 0: c->sar = A(s) & 31; break;
                case 1: c->sar = 32 - (A(s) & 31); break;
                case 2: c->sar = (A(s) & 3) * 8; break;
                case 3: c->sar = 32 - (A(s) & 3) * 8; break;
                case 4: c->sar = s | (t & 1) << 4; break;
                case 8: c->wb = (c->wb + (uint32_t)SX(t, 4) * 4) % 64; break; /* rotw, reset only */
                case 14: {
                    int32_t x = (int32_t)A(s);
                    if (x < 0)
                        x = ~x;
                    A(t) = x ? (uint32_t)__builtin_clz((uint32_t)x) - 1 : 31;
                    break;
                }
                case 15: A(t) = A(s) ? (uint32_t)__builtin_clz(A(s)) : 32; break;
                default: ILL;
                }
                break;
            case 5: break; /* TLB */
            case 6:
                if (s == 0)
                    A(r) = -A(t);
                else if (s == 1)
                    A(r) = (int32_t)A(t) < 0 ? -A(t) : A(t);
                else
                    ILL;
                break;
            case 8: A(r) = A(s) + A(t); break;
            case 9: A(r) = (A(s) << 1) + A(t); break;
            case 10: A(r) = (A(s) << 2) + A(t); break;
            case 11: A(r) = (A(s) << 3) + A(t); break;
            case 12: A(r) = A(s) - A(t); break;
            case 13: A(r) = (A(s) << 1) - A(t); break;
            case 14: A(r) = (A(s) << 2) - A(t); break;
            case 15: A(r) = (A(s) << 3) - A(t); break;
            default: ILL;
            }
            break;
        case 1:
            switch (op2) {
            case 0:
            case 1:
                v = 32 - ((op2 & 1) << 4 | t);
                A(r) = v > 31 ? 0 : A(s) << v;
                break;
            case 2:
            case 3: A(r) = (uint32_t)((int32_t)A(t) >> ((op2 & 1) << 4 | s)); break;
            case 4: A(r) = A(t) >> s; break;
            case 6:
                v = rsr(c, b1);
                wsr(c, b1, A(t));
                A(t) = v;
                break;
            case 8: A(r) = (uint32_t)((((uint64_t)A(s) << 32) | A(t)) >> c->sar); break;
            case 9: A(r) = c->sar > 31 ? 0 : A(t) >> c->sar; break;
            case 10: A(r) = (uint32_t)(((uint64_t)A(s) << 32) >> c->sar); break;
            case 11: A(r) = (uint32_t)((int32_t)A(t) >> (c->sar > 31 ? 31 : c->sar)); break;
            case 12: A(r) = (A(s) & 0xffff) * (A(t) & 0xffff); break;
            case 13: A(r) = (uint32_t)((int16_t)A(s) * (int16_t)A(t)); break;
            default: ILL;
            }
            break;
        case 2: {
            uint32_t bs = c->br >> s & 1, bt = c->br >> t & 1;
            switch (op2) {
            case 0: v = bs & bt; goto setb;
            case 1: v = bs & !bt; goto setb;
            case 2: v = bs | bt; goto setb;
            case 3: v = bs | !bt; goto setb;
            case 4:
                v = bs ^ bt;
            setb:
                c->br = (c->br & ~(1u << r)) | v << r;
                break;
            case 8: A(r) = A(s) * A(t); break;
            case 10: A(r) = (uint32_t)(((uint64_t)A(s) * A(t)) >> 32); break;
            case 11: A(r) = (uint32_t)(((int64_t)(int32_t)A(s) * (int32_t)A(t)) >> 32); break;
            case 12:
                if (!A(t))
                    ILL;
                A(r) = A(s) / A(t);
                break;
            case 13:
                if (!A(t))
                    ILL;
                A(r) = (uint32_t)((int64_t)(int32_t)A(s) / (int32_t)A(t));
                break;
            case 14:
                if (!A(t))
                    ILL;
                A(r) = A(s) % A(t);
                break;
            case 15:
                if (!A(t))
                    ILL;
                A(r) = (uint32_t)((int64_t)(int32_t)A(s) % (int32_t)A(t));
                break;
            default: ILL;
            }
            break;
        }
        case 3: {
            int32_t a = (int32_t)A(s), b = (int32_t)A(t);
            switch (op2) {
            case 0: A(t) = rsr(c, b1); break;
            case 1: wsr(c, b1, A(t)); break;
            case 2: A(r) = (uint32_t)SX(A(s), t + 8); break;
            case 3: {
                int32_t hi = (1 << (t + 7)) - 1;
                A(r) = (uint32_t)(a > hi ? hi : a < ~hi ? ~hi : a);
                break;
            }
            case 4: A(r) = (uint32_t)(a < b ? a : b); break;
            case 5: A(r) = (uint32_t)(a > b ? a : b); break;
            case 6: A(r) = A(s) < A(t) ? A(s) : A(t); break;
            case 7: A(r) = A(s) > A(t) ? A(s) : A(t); break;
            case 8:
                if (b == 0)
                    A(r) = A(s);
                break;
            case 9:
                if (b != 0)
                    A(r) = A(s);
                break;
            case 10:
                if (b < 0)
                    A(r) = A(s);
                break;
            case 11:
                if (b >= 0)
                    A(r) = A(s);
                break;
            case 12:
                if (!(c->br >> t & 1))
                    A(r) = A(s);
                break;
            case 13:
                if (c->br >> t & 1)
                    A(r) = A(s);
                break;
            case 14: A(r) = 0; break; /* rur */
            case 15: break;           /* wur */
            }
            break;
        }
        case 6: /* core-specific port */
            if (op2 == 10 && r == 3) {
                if (c->port_pending) {
                    if (c->select)
                        c->select(c->port_sel);
                    if (c->trace)
                        fprintf(c->trace, "S  %04x\n", c->port_sel);
                }
                c->port_sel = A(s);
                c->port_pending = 1;
            } else if (op2 == 10 && r == 1 && s == 0) { /* transfer A(t) */
                uint32_t in = A(t);
                static uint32_t lp, lv, rep;
                c->port_pending = 0;
                A(t) = c->port ? c->port(c->port_sel, in) : 0;
                if (lp == c->port_sel && lv == A(t))
                    rep++;
                else
                    rep = 0;
                lp = c->port_sel;
                lv = A(t);
                if (c->trace && rep < 3)
                    fprintf(c->trace, "P  %04x in %08x out %08x pc=%08x\n", lp, in, lv, pc);
            } else if (op2 == 10 && r == 7 && t == 0) {
                if (c->trace)
                    fprintf(c->trace, "ES %08x pc=%08x\n", A(s), pc);
                if (c->enc_port)
                    c->enc_port(0, A(s));
            } else if (op2 == 10 && (r == 5 || r == 6) && s == 0) {
                uint32_t in = A(t);
                if (c->enc_port)
                    A(t) = c->enc_port(r == 6 ? 1 : 2, in);
                if (c->trace)
                    fprintf(c->trace, "%s in %08x out %08x pc=%08x\n", r == 6 ? "EM" : "EW", in,
                            A(t), pc);
            } else
                ILL;
            break;
        case 10:
        case 11: { /* depbits */
            uint32_t sh = (op1 & 1) << 4 | op2, mask = ((2u << r) - 1) << sh;
            A(t) = (A(t) & ~mask) | (A(s) << sh & mask);
            break;
        }
        case 4:
        case 5:
            v = (op1 & 1) << 4 | s;
            A(r) = A(t) >> v & ((2u << op2) - 1);
            break;
        default: ILL;
        }
        break;
    case 1: A(t) = load(c, ((pc + 3) & ~3) + (0xfffc0000u | (b1 | b2 << 8) << 2), 4); break;
    case 2:
        switch (r) {
        case 0:
            v = load(c, A(s) + imm8, 1);
            A(t) = v;
            break;
        case 1:
            v = load(c, A(s) + imm8 * 2, 2);
            A(t) = v;
            break;
        case 2:
        case 11:
            v = load(c, A(s) + imm8 * 4, 4);
            A(t) = v;
            break;
        case 4: store(c, A(s) + imm8, A(t) & 0xff, 1); break;
        case 5: store(c, A(s) + imm8 * 2, A(t) & 0xffff, 2); break;
        case 6:
        case 15: store(c, A(s) + imm8 * 4, A(t), 4); break;
        case 7: break; /* cache operations */
        case 9:
            v = (uint32_t)SX(load(c, A(s) + imm8 * 2, 2), 16);
            A(t) = v;
            break;
        case 10: A(t) = (uint32_t)SX(s << 8 | imm8, 12); break;
        case 12: A(t) = A(s) + (uint32_t)SX(imm8, 8); break;
        case 13: A(t) = A(s) + ((uint32_t)SX(imm8, 8) << 8); break;
        default: ILL;
        }
        break;
    case 3: /* core-specific: a[s] |= a[t] << imm */
        if (r == 15 && b2 < 32)
            A(s) |= A(t) << b2;
        else
            ILL;
        break;
    case 5:
        v = (uint32_t)SX(b0 >> 6 | b1 << 2 | b2 << 10, 18);
        do_call(c, (int)(t & 3), next, (pc & ~3) + 4 + (v << 2));
        break;
    case 6: {
        uint32_t n = t & 3, m = t >> 2, i12 = (uint32_t)SX(r | b2 << 4, 12);
        int32_t a = (int32_t)A(s);
        if (n == 0) {
            take = 1;
            c->pc = pc + 4 + (uint32_t)SX(b0 >> 6 | b1 << 2 | b2 << 10, 18);
            break;
        }
        if (n == 1) {
            take = m == 0 ? a == 0 : m == 1 ? a != 0 : m == 2 ? a < 0 : a >= 0;
            if (take)
                c->pc = pc + 4 + i12;
            break;
        }
        if (n == 2) {
            take = m == 0 ? a == b4c[r] : m == 1 ? a != b4c[r] : m == 2 ? a < b4c[r] : a >= b4c[r];
        } else if (m == 0) { /* entry */
            uint32_t inc = (c->ps >> 16 & 3) * 4, sp = A(s) - ((r | b2 << 4) << 3);
            if (c->wb + inc + 16 >= XT_NAR)
                ILL;
            c->wb += inc;
            A(s) = sp;
            break;
        } else if (m == 1) {
            if (r == 0)
                take = !(c->br >> s & 1);
            else if (r == 1)
                take = c->br >> s & 1;
            else if (r >= 8 && r <= 10) {
                c->lcount = A(s) - 1;
                c->lbeg = next;
                c->lend = pc + 4 + imm8;
                if ((r == 9 && a == 0) || (r == 10 && a <= 0)) {
                    c->lcount = 0;
                    c->pc = c->lend;
                }
                return;
            } else
                ILL;
        } else
            take = m == 2 ? A(s) < b4cu[r] : A(s) >= b4cu[r];
        if (take)
            c->pc = pc + 4 + (uint32_t)SX(imm8, 8);
        break;
    }
    case 7: {
        uint32_t x = A(s), y = A(t);
        switch (r) {
        case 0: take = !(x & y); break;
        case 1: take = x == y; break;
        case 2: take = (int32_t)x < (int32_t)y; break;
        case 3: take = x < y; break;
        case 4: take = (x & y) == y; break;
        case 5: take = !(x >> (y & 31) & 1); break;
        case 6:
        case 7: take = !(x >> (t | (r & 1) << 4) & 1); break;
        case 8: take = (x & y) != 0; break;
        case 9: take = x != y; break;
        case 10: take = (int32_t)x >= (int32_t)y; break;
        case 11: take = x >= y; break;
        case 12: take = (x & y) != y; break;
        case 13: take = x >> (y & 31) & 1; break;
        default: take = x >> (t | (r & 1) << 4) & 1; break;
        }
        if (take)
            c->pc = pc + 4 + (uint32_t)SX(imm8, 8);
        break;
    }
    case 8:
        v = load(c, A(s) + r * 4, 4);
        A(t) = v;
        break;
    case 9: store(c, A(s) + r * 4, A(t), 4); break;
    case 10: A(r) = A(s) + A(t); break;
    case 11: A(r) = A(s) + (t ? t : 0xffffffffu); break;
    case 12:
        if (t < 8) {
            v = (t & 7) << 4 | r;
            A(s) = v >= 96 ? v - 128 : v;
        } else if ((t & 4) ? A(s) != 0 : A(s) == 0) {
            c->pc = pc + 4 + ((t & 3) << 4 | r);
            take = 1;
        }
        break;
    case 13:
        if (r == 0)
            A(t) = A(s);
        else if (r == 15 && t == 0)
            c->pc = A(0);
        else if (r == 15 && t == 1) {
            c->pc = pc;
            do_retw(c);
        } else if (r == 15 && t == 3)
            ;
        else
            ILL;
        break;
    default: ILL;
    }
    if (c->stop)
        return;
    /* A taken branch to LEND leaves the loop. */
    if (!take && c->pc == c->lend && c->lcount && c->pc == next) {
        c->lcount--;
        c->pc = c->lbeg;
    }
}

void xt_run(struct vcn *c, uint64_t max)
{
    uint64_t end = c->icount + max;
    while (!c->stop && c->icount < end)
        xt_step(c);
}

const char *xt_stop_name(enum xt_stop s)
{
    static const char *n[] = {
        "running", "illegal instruction",    "unaligned access", "bad address",
        "break",   "returned from top frame"
    };
    return n[s];
}
