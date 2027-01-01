/* SPDX-License-Identifier: GPL-2.0-only */
/* Registers that only the driver and the emulator need.  The firmware has the rest. */
#ifndef EMU_REGS_H
#define EMU_REGS_H

#include "../src/xtensa/driver.h"
#include "../src/xtensa/vcn_regs.h"

#define UVD_LMI_VCPU_CACHE_VMID         0x1fc
#define UVD_MASTINT_EN                  0x200
#define UVD_LMI_VCPU_NC_VMIDS_MULTI     0x223
#define UVD_CONTEXT_ID                  0x27d
#define UVD_ENC_REG_INDEX               0x5da
#define UVD_ENC_REG_DATA                0x5db
#define UVD_LMI_VCPU_NC0_64BIT_BAR_HIGH 0x622
#define UVD_LMI_VCPU_NC0_64BIT_BAR_LOW  0x623

#endif
