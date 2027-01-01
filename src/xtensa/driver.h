/* SPDX-License-Identifier: GPL-2.0-only */
/* What the amdgpu kernel driver and Mesa send.  The emulator's programs use it too. */
#ifndef DRIVER_H
#define DRIVER_H

/* The driver writes to registers by their number in its own part of the space (the
 * *_INTERNAL_OFFSET of vcn_v2_0.c). */
enum {
    DRV_RBC_IB_VMID = 0x1e1,
    DRV_RBC_IB_SIZE = 0x1e2,
    DRV_CONTEXT_ID = 0x1fd,
    DRV_GPCOM_VCPU_CMD = 0x503,
    DRV_GPCOM_VCPU_DATA0 = 0x504,
    DRV_GPCOM_VCPU_DATA1 = 0x505,
    DRV_ENGINE_CNTL = 0x506,
    DRV_NO_OP = 0x53f,
    DRV_GP_SCRATCH8 = 0x54a,
    DRV_GP_SCRATCH10 = 0x54c,
    DRV_RBC_IB_BAR_HIGH = 0x5a6,
    DRV_RBC_IB_BAR_LOW = 0x5a7,
    DRV_SCRATCH9 = 0xc01d,
};

/* Commands of the decode ring: from the kernel (bit 31), and from Mesa as RDECODE_CMD_*. */
#define KMD_CMD 0x80000000u
enum {
    KMD_FENCE = 0,
    KMD_TRAP = 1,
    KMD_WRITE_REG = 4,
    KMD_REG_READ_COND_WAIT = 6,
    KMD_PACKET_START = 10,
    KMD_PACKET_END = 11,
};
enum {
    CMD_MSG_BUFFER = 0,
    CMD_DPB_BUFFER = 1,
    CMD_DECODING_TARGET_BUFFER = 2,
    CMD_FEEDBACK_BUFFER = 3,
    CMD_PROB_TBL_BUFFER = 4,
    CMD_SESSION_CONTEXT_BUFFER = 5,
    CMD_BITSTREAM_BUFFER = 0x100,
    CMD_IT_SCALING_TABLE_BUFFER = 0x204,
    CMD_CONTEXT_BUFFER = 0x206,
    CMD_WRITE_MEMORY = 0x800,
};
/* VCN_ENC_CMD_* of the encode rings. */
enum {
    ENC_CMD_IB = 2,
    ENC_CMD_FENCE = 3,
    ENC_CMD_TRAP = 4,
    ENC_CMD_REG_WRITE = 11,
    ENC_CMD_REG_WAIT = 12
};
/* RDECODE_CODEC_* */
enum { JOB_H264 = 7, JOB_HEVC = 0x10, JOB_VP9 = 0x11 };

/* Packets of an encode job, from Mesa's ac_vcn_enc.c for VCN 2. */
enum {
    OP_INITIALIZE = 0x01000001,
    OP_CLOSE = 0x01000002,
    OP_ENCODE = 0x01000003,
    OP_INIT_RATE = 0x01000004,
    OP_INIT_RATE_BUFFER = 0x01000005,
    OP_PRESET_FIRST = 0x01000006, /* speed, balance, quality, high quality */
    OP_PRESET_LAST = 0x01000009,
    OP_WRITE_MEMORY = 0x33000001,
    P_SESSION = 1,
    P_TASK = 2,
    P_INIT = 3,
    P_LAYERS = 4,
    P_LAYER = 5,
    P_RATE_SESSION = 6,
    P_RATE_LAYER = 7,
    P_RATE_PICTURE = 8,
    P_QUALITY = 9,
    P_HEADER = 0xb,
    P_INPUT = 0xc,
    P_OUTPUT = 0xd,
    P_PICTURE = 0xf,
    P_REFRESH = 0x10,
    P_CONTEXT = 0x11,
    P_STREAM = 0x12,
    P_QP_MAP = 0x14,
    P_FEEDBACK = 0x15,
    P_LATENCY = 0x18,
    P_RATE_PICTURE_EX = 0x1d,
    P_H264_SLICES = 0x200001,
    P_H264_MISC = 0x200002,
    P_H264_PICTURE = 0x200003,
    P_H264_DEBLOCK = 0x200004,
    P_HEVC_SLICES = 0x100001,
    P_HEVC_MISC = 0x100002,
    P_HEVC_DEBLOCK = 0x100003,
};

/* Steps of a slice header: copy bits of the packet, or fill a gap the driver left. */
enum {
    HEADER_END = 0,
    HEADER_COPY = 1,
    HEVC_GAP_DEPENDENT_SLICE_END = 0x10000,
    HEVC_GAP_FIRST_SLICE = 0x10001,
    HEVC_GAP_SEGMENT = 0x10002,
    HEVC_GAP_QP_DELTA = 0x10003,
    HEVC_GAP_SAO = 0x10004,
    HEVC_GAP_ACROSS = 0x10005,
    HEVC_GAP_ADDRESS = 0x10006,
    HEVC_GAP_DEPENDENT = 0x10007,
    H264_GAP_FIRST_MB = 0x20000,
    H264_GAP_QP_DELTA = 0x20001,
};

#endif
