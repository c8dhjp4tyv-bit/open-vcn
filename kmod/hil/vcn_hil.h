/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef VCN_HIL_H
#define VCN_HIL_H
#include <linux/ioctl.h>
#include <linux/types.h>
struct vcn_hil_info { __u64 gpu_addr; __u32 bo_size; __u32 reg_base; /* dword index of R=0 */ };
#define VCN_HIL_BEGIN _IOR('V', 1, struct vcn_hil_info)
/* Same, but the driver's own firmware keeps running on the VCPU. */
#define VCN_HIL_BEGIN_NATIVE _IOR('V', 4, struct vcn_hil_info)
/* Firmware container for the next BEGIN_NATIVE instead of the driver's. */
struct vcn_hil_fw { __u64 ptr; __u32 len; __u32 pad; };
#define VCN_HIL_LOAD _IOW('V', 6, struct vcn_hil_fw)
struct vcn_hil_reg { __u32 r; __u32 v; };
#define VCN_HIL_RD _IOWR('V', 2, struct vcn_hil_reg)
#define VCN_HIL_WR _IOW('V', 3, struct vcn_hil_reg)
/* VCPU core port transfer: r = port, v = value in and out. */
#define VCN_HIL_PORT _IOWR('V', 5, struct vcn_hil_reg)
#define VCN_HIL_SELECT _IOWR('V', 7, struct vcn_hil_reg)
/* Encoder port: r = 0 select v, 1 move, 2 wait. */
#define VCN_HIL_ENC _IOWR('V', 8, struct vcn_hil_reg)
#define VCN_HIL_MAX_R 0xc100u
#define VCN_HIL_BO_SIZE (96u << 20)
#define VCN_HIL_MMAP_BO   0ull
#endif
