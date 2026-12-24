/* SPDX-License-Identifier: GPL-2.0-only */
/* Reset code of the VCN firmware: processor setup, caches, stack. */

    .section .literal.start, "a"
    .align 4
.Lstack: .word 0x6100ff00               /* top of cache window 1, 128 KB */
.Lbss:  .word _bss_start
.Lbss_end: .word _bss_end

    .section .text.start, "ax"
    .globl _start
_start:
    movi    a0, 0
    wsr.intenable a0
    wsr.lcount  a0
    wsr.windowbase a0
    rsync
    movi    a2, 1
    wsr.windowstart a2                  /* call0 code: one window, never moved */
    movi    a2, 0xf                     /* all interrupts masked */
    wsr.ps  a2
    rsync

    /* After power-up the caches hold anything, and lines that look locked cannot be
     * dropped.  They would write to random places later.  Unlock all of it first: 24 KB
     * for instructions, 16 KB for data. */
    movi    a3, 0
    movi    a2, 384
1:  .byte   0xd2, 0x73, 0x03            /* iiu a3, 0 */
    addi    a3, a3, 64
    addi    a2, a2, -1
    bnez    a2, 1b
    movi    a3, 0
    movi    a2, 256
1:  .byte   0x82, 0x73, 0x03            /* diu a3, 0 */
    addi    a3, a3, 64
    addi    a2, a2, -1
    bnez    a2, 1b
    dsync
    isync

    movi    a3, 0                       /* now drop it */
    movi    a2, 384
1:  iii     a3, 0
    addi    a3, a3, 64
    addi    a2, a2, -1
    bnez    a2, 1b
    movi    a3, 0
    movi    a2, 256
1:  dii     a3, 0
    addi    a3, a3, 64
    addi    a2, a2, -1
    bnez    a2, 1b
    dsync
    isync

    /* One attribute per 512 MB: 4 is cached, 2 is uncached. */
    movi    a4, 4
    movi    a5, 6
    slli    a5, a5, 28                  /* 0x60000000: firmware and windows */
    witlb   a4, a5
    isync
    wdtlb   a4, a5
    movi    a4, 2
    movi    a5, 8
    slli    a5, a5, 28                  /* 0x80000000: registers, shared memory */
    wdtlb   a4, a5
    movi    a5, 12
    slli    a5, a5, 28                  /* 0xc0000000: fence window */
    wdtlb   a4, a5
    dsync

    /* The driver can restart the processor without loading the image again. */
    movi    a4, 0
    l32r    a2, .Lbss
    l32r    a3, .Lbss_end
    j       4f
3:  s32i    a4, a2, 0
    addi    a2, a2, 4
4:  bltu    a2, a3, 3b

    l32r    a1, .Lstack
    call0   fw_main
2:  j       2b

/* void dcache_flush(u32 addr): write back and drop one 16 KB window. */
    .text
    .align 4
    .globl dcache_flush
dcache_flush:
    movi    a3, 256
1:  dhwbi   a2, 0
    addi    a2, a2, 64
    addi    a3, a3, -1
    bnez    a3, 1b
    dsync
    ret

/*
 * u32 vcpu_port(u32 port, u32 value): select a port of the VCPU core and
 * move one word through it.  The assembler does not know the two
 * instructions.
 */
    .align 4
    .globl vcpu_port
vcpu_port:
    .byte   0x00, 0x32, 0xa6            /* select port a2 */
    .byte   0x30, 0x10, 0xa6            /* move a3 */
    mov     a2, a3
    ret

/* void vcpu_select(u32 port): only select it.  For some ports this starts
 * the work and the move waits for the end. */
    .align 4
    .globl vcpu_select
vcpu_select:
    .byte   0x00, 0x32, 0xa6
    ret

/* u32 vcpu_result(void): move a word through the port selected last. */
    .align 4
    .globl vcpu_result
vcpu_result:
    movi    a3, 0
    .byte   0x30, 0x10, 0xa6            /* move a3 */
    mov     a2, a3
    ret

/* The encoder has a port of its own.
 * void enc_select(u32 port); u32 enc_move(u32 value); u32 enc_wait(u32 value) */
    .align 4
    .globl enc_select
enc_select:
    .byte   0x00, 0x72, 0xa6
    ret
    .align 4
    .globl enc_move
enc_move:
    .byte   0x20, 0x60, 0xa6
    ret
    .align 4
    .globl enc_wait
enc_wait:
    .byte   0x20, 0x50, 0xa6
    ret
