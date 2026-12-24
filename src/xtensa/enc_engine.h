/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ENC_ENGINE_H
#define ENC_ENGINE_H

#include "encode.h"
#include "engine.h"

struct setting { u32 r, value; };
void set_all(const struct setting *s, u32 count);
void buffer(u32 index, u32 value);
void buffers(const struct setting *s, u32 count);
#define SET(list) set_all(list, sizeof(list) / sizeof(list[0]))
#define BUFFERS(list) buffers(list, sizeof(list) / sizeof(list[0]))

/* Busy bits of the encoder's units. */
#define R_BUSY          0x5c3u
#define R_COLOUR_BUSY   0x781u
#define BUSY_ANY        0x1fff003fu
#define BUSY_FETCH      0x180u      /* 0x80 source, 0x100 reference */
#define BUSY_WRITER     0x38u
#define BUSY_PIPE       0x3du
#define ACTIVITY_ON  0x6000000u /* in R=0x19d: measure how busy each block is */
#define ACTIVITY_RULE(ten) ((ten) ? 0xf917020cu : 0xfa97020cu) /* in R=0x19e (?) */
#define WRITER_MODE  0x6c1u     /* 0x200 escapes start codes, 0xff is the fill pattern */

extern const u32 qp_weights[52];
int encoder_is_22(void);
void encoder_begin(u32 codec, u32 clocks, u32 entropy);
void encoder_surfaces(volatile struct encoder *e, u32 p_picture, u32 limit);
void input_layout(volatile struct encoder *e);
void encoder_input(volatile struct encoder *e, u32 convert);
int input_is_rgb(volatile struct encoder *e);
void color_buffers(volatile struct encoder *e, u32 line);
void color_begin(volatile struct encoder *e);
void encoder_timers(void);
int encoder_end(struct encoder_result *r);
u32 encoder_limit(volatile struct encoder *e);
int encoder_accepts(volatile struct encoder *e, u32 limit);
void start_qp_map(volatile struct encoder *e);
u32 block_qp(u32 qp, u32 n, int least);
int give_up(void);
int wait_idle(u32 r, u32 mask);
void push(u32 value, u32 bits);
void push_ue(u32 value);
void fill_byte(void);
int write_header(volatile struct encoder *e, void (*gap)(volatile struct encoder *, u32, u32, int), u32 first, int qp_delta);

#endif
