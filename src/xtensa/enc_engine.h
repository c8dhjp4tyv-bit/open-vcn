/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ENC_ENGINE_H
#define ENC_ENGINE_H

#include "encode.h"
#include "engine.h"

/* What to wait for in MDM_ENC_PIPE_BUSY. */
#define BUSY_ANY           0x1fff003fu
#define BUSY_FETCH         (BUSY_RD_CUR | BUSY_RD_REF)
#define BUSY_WRITER        (BUSY_SDB | BUSY_ENT | BUSY_ENT_HEADER)
#define BUSY_PIPE          (BUSY_IME | BUSY_SIT | BUSY_WRITER)
#define ACTIVITY_ON        0x6000000u /* in VCN_ACTIVITY_CTRL: measure how busy each block is */
#define ACTIVITY_RULE(ten) ((ten) ? 0xf917020cu : 0xfa97020cu) /* in VCN_ACTIVITY_RULE (?) */

extern const u32 qp_weights[52];
int encoder_is_22(void);
void encoder_begin(u32 codec, u32 suvd_gate, u32 entropy);
void encoder_surfaces(struct encoder *e, u32 p_picture, u32 limit);
void input_layout(struct encoder *e);
void encoder_input(struct encoder *e, u32 convert);
int input_is_rgb(struct encoder *e);
void color_buffers(struct encoder *e, u32 line);
void color_begin(struct encoder *e);
void encoder_timers(void);
int encoder_end(struct encoder_result *r);
u32 encoder_limit(struct encoder *e);
int encoder_accepts(struct encoder *e, u32 limit);
void start_qp_map(struct encoder *e);
u32 block_qp(u32 qp, u32 n, int least);
int give_up(void);
int wait_idle(u32 r, u32 mask);
void push(u32 value, u32 bits);
void push_ue(u32 value);
void fill_byte(void);
int write_header(struct encoder *e, void (*gap)(struct encoder *, u32, u32, int), u32 first,
                 int qp_delta);

#endif
