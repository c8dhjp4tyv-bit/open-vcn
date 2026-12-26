// SPDX-License-Identifier: GPL-2.0-only
/*
 * Helper firmware for kmod/hil: reports ready and leaves the engine alone.
 * It does single accesses for the host, for registers and core ports that
 * only the VCPU can reach.  Scratch registers are the mailbox:
 * CMD 1 read, 2 write, 3 port transfer, 4 port select, 5 to 7 the encoder
 * port; 0 when done.
 */
#include "vcn.h"

#define R_CMD   0x5d6u
#define R_ADDR  0x5d7u
#define R_DATA  0x5d8u

void fw_main(void)
{
    wr(UVD_STATUS, rd(UVD_STATUS) | 2u);
    for (;;) {
        u32 op = rd(R_CMD), a = rd(R_ADDR);

        if (op == 0u || op > 7u)
            continue;
        a = rd(R_ADDR);
        if (op == 5u)
            enc_select(a);
        else if (op == 6u)
            wr(R_DATA, enc_move(rd(R_DATA)));
        else if (op == 7u)
            wr(R_DATA, enc_wait(rd(R_DATA)));
        else if (op == 4u)
            vcpu_select(a);
        else if (op == 3u)
            wr(R_DATA, vcpu_port(a, rd(R_DATA)));
        else if (a >= 0x9ff00000u && a < 0x9ff40000u && op == 1u)
            wr(R_DATA, MEM32(a));
        else if (a >= 0x9ff00000u && a < 0x9ff40000u)
            MEM32(a) = rd(R_DATA);
        memw();
        wr(R_CMD, 0);
    }
}
