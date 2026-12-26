/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ENCODE_H
#define ENCODE_H

#include "vcn.h"

#define HEADER_DWORDS 16u
#define HEADER_STEPS  16u
#define LAYERS        4u /* temporal */

/* What the driver's packets say.  It sends most of them only once, so this
 * lives in the session buffer between two jobs.  Each member is one packet, with its
 * words in the order of Mesa's ac_vcn_enc.h. */
struct encoder {
    u32 magic;
    struct {
        u32 standard, width, height, padding_x, padding_y, pre_encode_mode, pre_encode_chroma,
            display;
    } init;
    struct {
        u32 method, buffer_level;
    } rate_session;
    struct {
        u32 bits, peak_bits, fps, fps_divisor, buffer_size, bits_per_picture, peak_bits_per_picture,
            fraction;
    } rate_layer[LAYERS];
    struct {
        u32 qp[3]; /* I, P, B */
        struct {
            u32 min, max;
        } range[3];
        u32 max_size[3], filler, skip, enforce;
    } rate_picture[LAYERS];
    struct {
        u32 volume, space, range, subsampling, location, depth, packing;
    } input;
    struct {
        u32 volume, range, location, depth;
    } output;
    struct {
        u32 mode, blocks;
    } slices;
    struct {
        struct {
            u32 constrained_intra, cabac, cabac_init, half_pel, quarter_pel, profile, level;
        } misc;
        struct {
            u32 mode, alpha, beta, cb_offset, cr_offset;
        } deblock;
    } h264;
    struct {
        struct {
            u32 log2_min_cb, no_amp, smoothing, constrained_intra, cabac_init, half_pel,
                quarter_pel;
            u32 qp_per_block;
        } misc;
        struct {
            u32 across_slices, off, beta, tc, cb_offset, cr_offset, no_sao;
        } deblock;
    } hevc;
    u32 header[HEADER_DWORDS + 2u * HEADER_STEPS];
    struct {
        u32 type, max_size, luma_hi, luma_lo, chroma_hi, chroma_lo, luma_pitch, chroma_pitch,
            tiling, reference, output;
    } picture;
    struct {
        u32 address_hi, address_lo, tiling, luma_pitch, chroma_pitch, count;
        struct {
            u32 luma, chroma;
        } pictures[34]; /* offsets */
        u32 rest[2];
    } context;
    struct {
        u32 mode, address_hi, address_lo, size, offset;
    } stream;
    struct {
        u32 mode, address_hi, address_lo, size, data_size;
    } feedback;
    struct {
        u32 mode, offset, size;
    } refresh;
    struct {
        u32 by_activity, scene_change, key_distance, two_passes, reserved;
    } quality;
    struct {
        u32 type, address_hi, address_lo, pitch;
    } qp_map; /* a signed word for each block */
    u32 preset;
    /* rate control */
    u32 layers, layer;                            /* number of temporal layers, the current one */
    u32 last_qp[LAYERS][2], last_bits[LAYERS][2]; /* I, P */
    u32 surplus[LAYERS];                          /* signed: bits spent above the target */
    /* HEVC: 64x64 blocks that took many bits in the last picture, 64 for each row */
    u32 detail[64][2], since_full;
};

#define STANDARD_HEVC 0u
#define STANDARD_H264 1u
#define PACKING_NV12  0u
#define PACKING_P010  1u
#define PACKING_RGB   4u /* 4, 7: 8 bit, 5, 8: 10 bit */
#define PICTURE_P     1u
#define PICTURE_I     2u

struct encoder_result {
    u32 bytes, padding;
};

/* Return 1 when the picture was encoded. */
int h264_encode(volatile struct encoder *e, u32 vmid, u32 qp, struct encoder_result *r);
int hevc_encode(volatile struct encoder *e, u32 qp, struct encoder_result *r);

/* main.c */
u32 map_encoder_ib(u32 vmid, u32 lo, u32 hi);
void set_job_memory(u32 vmid);

/* encode.c */
void encode_ib(u32 vmid, u32 lo, u32 hi, u32 dwords);

#endif
