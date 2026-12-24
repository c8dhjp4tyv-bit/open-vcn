/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ENGINE_H
#define ENGINE_H

#include "vcn.h"

/* Core ports: syntax elements, slice and block events. */
#define PORT_UE                 0u
#define PORT_SE                 1u
#define PORT_U(n)               (((n) << 8) | 2u)
#define PORT_NAL_READY          4u
#define PORT_CABAC_START        6u

static inline u32 ue(void) { return vcpu_port(PORT_UE, 0); }
static inline u32 se(void) { return vcpu_port(PORT_SE, 0); }
static inline u32 u(u32 n) { return vcpu_port(PORT_U(n), 0); }

#define R_LAYOUT  0x384u    /* tiling of the target */

void begin_common(u32 codec, u32 suvd_gate);
void clocks_ready(void);
void soft_reset(u32 units);
void reset_units(void);
void setup_bitstream(void);
void setup_surfaces(void);
void enable_picture_units(u32 mode, u32 residual_mode, u32 output_mode);
void set_base(u32 r, u32 lo, u32 hi);
void table(u32 index, u32 value);
u32 layout(void);
int layout_supported(u32 flags);
void start_reader(void);
void clear_events(void);
void end_picture(void);
int units_idle(void);
int wait_clear(u32 r);
int memory_idle(void);
void set_filter_size(u32 w8, u32 h4);

#endif
