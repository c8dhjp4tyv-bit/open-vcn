/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ENGINE_H
#define ENGINE_H

#include "vcn.h"

/* Core ports: syntax elements, slice and block events. */
#define PORT_UE          0u
#define PORT_SE          1u
#define PORT_U(n)        (((n) << 8) | 2u)
#define PORT_NAL_READY   4u
#define PORT_CABAC_START 6u
#define PORT_BYTE        0x800u /* next byte of the data as it is */
/* A block starts in two steps: say which one comes next, then name what is around it. */
#define PORT_NEXT_BLOCK_VP9(x, y, next)  (((next) << 24) | ((y) << 16) | ((x) << 8) | 8u)
#define PORT_NEXT_BLOCK_HEVC(x, y, next) (((next) << 24) | ((y) << 16) | ((x) << 8) | 9u)
#define PORT_START_BLOCK                 0xau
#define BLOCK_NUMBER(n)                  ((n) << 8)
#define BLOCK_TILE_TOP                   BIT(14) /* first row of the tile */
#define BLOCK_TILE_BOTTOM                BIT(15) /* last row of the tile */
#define BLOCK_NEXT_BELOW                 BIT(16) /* the next block is not in row 0 */
#define BLOCK_HAS_LEFT                   BIT(20)
#define BLOCK_HAS_ABOVE                  BIT(21)
#define BLOCK_HAS_ABOVE_RIGHT            BIT(22)
#define BLOCK_HAS_ABOVE_LEFT             BIT(23)
#define BLOCK_PICTURE_LEFT               BIT(26)
#define BLOCK_PICTURE_TOP                BIT(27)
#define BLOCK_BEFORE_TILE                BIT(28) /* another tile is to the right */
#define BLOCK_AFTER_TILE                 BIT(29) /* another tile is to the left */
#define BLOCK_TILE_START                 BIT(30)
#define BLOCK_SLICE_START                BIT(31)

static inline u32 ue(void) { return vcpu_port(PORT_UE, 0); }
static inline u32 se(void) { return vcpu_port(PORT_SE, 0); }
static inline u32 u(u32 n) { return vcpu_port(PORT_U(n), 0); }

/* Lists of registers and their values. */
struct setting {
    u32 r, value;
};
void set_all(const struct setting *s, u32 count);
void buffer(u32 index, u32 value);
void buffers(const struct setting *s, u32 count);
#define SET(list)     set_all(list, sizeof(list) / sizeof(list[0]))
#define BUFFERS(list) buffers(list, sizeof(list) / sizeof(list[0]))

/* The size of a line buffer: lines and a kind (?). */
static inline u32 lines(u32 n) { return (n << 4) | 6u; }
void line_buffer(u32 r, u32 size_r, u32 tag, u32 start, u32 count);
void indexed_line_buffer(u32 index, u32 size_index, u32 tag, u32 start, u32 count);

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
void ref_table(u32 which, u32 index);
void load_table(u32 bytes, u32 how);
int block_taken(void);

#endif
