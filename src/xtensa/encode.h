/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ENCODE_H
#define ENCODE_H

#include "vcn.h"

#define HEADER_DWORDS   16u
#define HEADER_STEPS    16u

/* What the driver's packets say.  It sends most of them only once, so this
 * lives in the session buffer between two jobs.  Each member holds the words
 * of one packet in the order of Mesa's ac_vcn_enc.h. */
struct encoder {
    u32 magic;
    u32 init[8];            /* standard, width, height, padding x and y, pre-encode mode, chroma, display */
    u32 rate_session[2];    /* method, buffer level */
    u32 rate_layer[4][8];   /* for each temporal layer: bits/s, peak, fps, fps divisor, buffer, bits per picture, peak bits, fraction */
    u32 rate_picture[4][15]; /* QP I P B, min max I P B, max size I P B, filler, skip, enforce */
    u32 input[7];           /* colour volume, space, range, subsampling, location, depth, packing */
    u32 output[4];          /* volume, range, location, depth */
    u32 slices[2];          /* mode, blocks per slice */
    u32 misc[8];            /* H.264: constrained intra, CABAC, init idc, half, quarter, profile, level
                             * HEVC: smallest block, no AMP, smoothing, constrained intra, CABAC init,
                             * half, quarter, QP per block */
    u32 deblock[7];         /* H.264: disable, alpha, beta, cb offset, cr offset
                             * HEVC: across slices, disable, beta, tc, cb offset, cr offset, no SAO */
    u32 header[HEADER_DWORDS + 2u * HEADER_STEPS];
    u32 picture[11];        /* type, max size, luma hi lo, chroma hi lo, pitches, tiling, reference, output */
    u32 context[76];        /* address hi lo, tiling, pitches, number, offsets of the pictures ... */
    u32 stream[5];          /* mode, address hi lo, size, offset */
    u32 feedback[5];        /* mode, address hi lo, size, data size */
    u32 refresh[3];         /* mode, offset, size */
    u32 quality[5];         /* spread bits by activity, scene change, key distance, two passes, reserved */
    u32 qp_map[4];          /* type, address hi lo, pitch: a signed word for each block */
    u32 preset;
    /* rate control */
    u32 layers, layer;      /* number of temporal layers, the current one */
    u32 last_qp[4][2], last_bits[4][2]; /* I, P */
    u32 surplus[4];                     /* signed: bits spent above the target */
    /* HEVC: 64x64 blocks that took many bits in the last picture, 64 for each row */
    u32 detail[64][2], since_full;
};

#define LAYERS          4u
#define STANDARD_HEVC   0u
#define STANDARD_H264   1u
#define PACKING_NV12    0u
#define PACKING_P010    1u
#define PACKING_RGB     4u              /* 4, 7: 8 bit, 5, 8: 10 bit */
#define PICTURE_P       1u
#define PICTURE_I       2u

struct encoder_result { u32 bytes, padding; };

/* Return 1 when the picture was encoded. */
int h264_encode(volatile struct encoder *e, u32 vmid, u32 qp, struct encoder_result *r);
int hevc_encode(volatile struct encoder *e, u32 qp, struct encoder_result *r);

/* main.c */
u32 map_encoder_ib(u32 vmid, u32 lo, u32 hi);
void set_job_memory(u32 vmid);

/* encode.c */
void encode_ib(u32 vmid, u32 lo, u32 hi, u32 dwords);

#endif
