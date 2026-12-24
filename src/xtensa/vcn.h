/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef VCN_H
#define VCN_H

typedef unsigned int u32;
typedef unsigned char u8;

/*
 * The compiler is big-endian and the processor is little-endian (see
 * scripts/build_fw.py).  Memory that is read in other units than it was
 * written must be volatile, or the compiler picks the wrong bytes.
 */
#define MEM32(a)  (*(volatile u32 *)(a))
#define MEM8(a)   (*(volatile u8 *)(a))

/* Engine register by the number used in the kernel's vcn_2_0_0_offset.h. */
#define REG(r)    MEM32(0x9feffe00u + ((r) << 2))

/* UVD_GFX10_ADDR_CONFIG, in the part of the registers the driver uses. */
#define R_ADDR_CONFIG      0xc0cau
#define R_SCRATCH9         0xc09du

#define R_VERSION          0x5c9u    /* major << 16 | minor */
#define VERSION_2_2        0x20002u
#define VERSION_PS5        0x2001bu

#define R_CTX_INDEX        0x1e8u
#define R_CTX_DATA         0x1e9u
#define R_CGC_GATE         0x1eau
#define R_CGC_STATUS       0x1ebu
#define R_CGC_CTRL         0x1ecu
#define R_CACHE_VMIDS      0x222u
#define R_LMI_CTRL         0x226u
#define R_LMI_STATUS       0x227u
#define R_MPC_PITCH        0x238u
#define R_GPCOM_SYS_CMD    0x23fu
#define R_GPCOM_SYS_DATA0  0x240u
#define R_GPCOM_SYS_DATA1  0x241u
#define R_NC1_OFFSET       0x256u
#define R_NC1_SIZE         0x257u
#define R_CXW_WR           0x25fu
#define R_SOFT_RESET       0x260u
#define R_RB_VMID          0x263u
#define R_RB_RPTR          0x264u
#define R_RB_WPTR          0x265u
#define R_RB_CNTL          0x269u
#define R_JOB_DONE         0x26eu
#define R_STATUS           0x26fu
#define STATUS_READY       2u
#define STATUS_DECODE      0x24u        /* bit 2 tells the driver that we are busy */
#define STATUS_ENCODE      0x44u
#define R_POWER_CONFIG     0xc080u      /* 2 bits per block: 1 on, 2 off */
#define R_POWER_STATE      0xc081u      /* 0 on, 2 off */
#define R_POWER_STATUS     0xc084u
#define R_POWER_FENCE      0x5bdu       /* cuts off blocks without power (?) */
#define R_ENGINE_CNTL      0x586u
#define R_SUVD_CGC_GATE    0x5a4u
#define R_CACHE3_BAR       0x5b2u    /* low, high; next window + 2 */
#define R_NC1_BAR_HIGH     0x620u
#define R_NC1_BAR_LOW      0x621u
#define R_RB_BAR_HIGH      0x628u
#define R_RB_BAR_LOW       0x629u

static inline void memw(void) { __asm__ __volatile__("memw" ::: "memory"); }
static inline void wr(u32 r, u32 v) { REG(r) = v; memw(); }
static inline u32 rd(u32 r) { return REG(r); }

struct addr { u32 lo, hi; };

/* Everything the driver told us about the current decode job. */
struct job {
    u32 vmid;
    u32 ready;
    u32 fresh;                      /* first picture of a session */
    u32 codec, width, height;
    u32 bs_size, dpb_size, target_size, ctx_size;
    u32 dpb_pitch, pitch, uv_pitch, chroma_offset, luma_offset;
    u32 flags, dpb_swizzle, dpb_mode, swizzle, mode;
    u32 feedback_number;
    struct addr bs, dpb, target, ctx, scaling, feedback, session;
    u32 has_avc;
    u32 avc[281];                   /* rvcn_dec_message_avc_t */
    u32 has_hevc;
    u32 hevc[74];                   /* rvcn_dec_message_hevc_t */
    u32 has_vp9;
    u32 vp9[30];                    /* rvcn_dec_message_vp9_t */
    u32 has_store;
    u32 store[8];                   /* start of rvcn_dec_message_dynamic_dpb_t */
};
extern volatile struct job job;

/* start.S */
void dcache_flush(u32 addr);
u32 vcpu_port(u32 port, u32 value);
void vcpu_select(u32 port);
u32 vcpu_result(void);
void enc_select(u32 port);
u32 enc_move(u32 value);
u32 enc_wait(u32 value);

/* main.c */
int wait_set(u32 r, u32 mask);
void engine_stuck(void);
void ctx_wr(u32 index, u32 value);
u32 map_data(u32 lo, u32 hi);           /* 16 KB of the job's memory */
void flush_data(void);
void write_memory(u32 lo, u32 hi, u32 value);

/* Return 1 when the whole picture was decoded. */
int h264_decode(void);
int hevc_decode(void);
int vp9_decode(void);

#endif
