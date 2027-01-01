/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef PORTS_H
#define PORTS_H
#include "xtemu.h"

/* The next picture: `hevc` is the part of the message with its headers. */
void ports_picture(uint32_t codec, const uint8_t *data, uint32_t len, uint32_t width,
                   uint32_t height, const uint32_t *hevc);
uint32_t ports_move(struct vcn *c, uint32_t port, uint32_t in);
int ports_rd(struct vcn *c, uint32_t r, uint32_t *v);
#endif
