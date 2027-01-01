/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Registers of the VCN 2 engine, by the number used in the kernel's
 * vcn_2_0_0_offset.h.
 *
 * UVD_ and MDM_ are AMD's names from the headers of the kernel.  Where the
 * header of VCN 2.0 leaves a register out and the one of VCN 2.5 has it, the
 * whole group is there with the same distance between its members.
 *
 * VCN_ names are ours.  They say what a register does in our experiments, not
 * what AMD calls it.  A number at the end tells apart registers of the same
 * kind.  VCN_UNKNOWN_ registers have to be written, and we do not know why.
 */
#ifndef VCN_REGS_H
#define VCN_REGS_H

#define BIT(n) (1u << (n))

/* Clocks, power and reset. */
#define UVD_CTX_INDEX             0x1e8
#define UVD_CTX_DATA              0x1e9
#define UVD_CGC_GATE              0x1ea
#define CGC_GATE_SYS              BIT(0)
#define CGC_GATE_UDEC             BIT(1)
#define CGC_GATE_MPEG2            BIT(2)
#define CGC_GATE_REGS             BIT(3)
#define CGC_GATE_RBC              BIT(4)
#define CGC_GATE_LMI_MC           BIT(5)
#define CGC_GATE_LMI_UMC          BIT(6)
#define CGC_GATE_IDCT             BIT(7)
#define CGC_GATE_MPRD             BIT(8)
#define CGC_GATE_MPC              BIT(9)
#define CGC_GATE_LBSI             BIT(10)
#define CGC_GATE_LRBBM            BIT(11)
#define CGC_GATE_UDEC_RE          BIT(12)
#define CGC_GATE_UDEC_CM          BIT(13)
#define CGC_GATE_UDEC_IT          BIT(14)
#define CGC_GATE_UDEC_DB          BIT(15)
#define CGC_GATE_UDEC_MP          BIT(16)
#define CGC_GATE_WCB              BIT(17)
#define CGC_GATE_VCPU             BIT(18)
#define CGC_GATE_SCPU             BIT(19)
#define CGC_GATE_MMSCH            BIT(20)
#define UVD_CGC_STATUS            0x1eb
#define CGC_ALL_DEC_ACTIVE        BIT(31)
#define UVD_CGC_CTRL              0x1ec
#define CGC_DYN_CLOCK_MODE        BIT(0)
#define CGC_CLK_GATE_DLY_TIMER(n) ((n) << 2)
#define CGC_CLK_OFF_DELAY(n)      ((n) << 6)
#define UVD_SOFT_RESET            0x260
#define SOFT_RESET_LBSI           BIT(1)
#define SOFT_RESET_UDEC           BIT(4)
#define SOFT_RESET_MPC            BIT(8)
#define SOFT_RESET_EFC            BIT(9)
#define SOFT_RESET_MPRD           BIT(11)
#define SOFT_RESET_IDCT           BIT(12)
#define SOFT_RESET_MIF            BIT(15)
#define SOFT_RESET_LCM            BIT(16)
#define SOFT_RESET_SUVD           BIT(17)
#define SOFT_RESET_LBSI_DONE      BIT(18)
#define SOFT_RESET_MPC_DONE       BIT(22)
#define SOFT_RESET_MPRD_DONE      (BIT(23) | BIT(24))
#define SOFT_RESET_IDCT_DONE      BIT(25)
#define SOFT_RESET_MIF_DONE       BIT(26)
#define SOFT_RESET_SUVD_DONE      (BIT(28) | BIT(29) | BIT(31))
#define UVD_LCM_CGC_CNTRL         0x2e3 /* listed for VCN 2.5 */
#define LCM_CGC_FORCE_OFF         BIT(18)
#define LCM_CGC_FORCE_ON          BIT(19)
#define LCM_CGC_OFF_DELAY(n)      ((n) << 20)
#define LCM_CGC_ON_DELAY(n)       ((n) << 28)
#define UVD_SUVD_CGC_GATE         0x5a4
#define SUVD_SRE                  BIT(0)
#define SUVD_SIT                  BIT(1)
#define SUVD_SMP                  BIT(2)
#define SUVD_SCM                  BIT(3)
#define SUVD_SDB                  BIT(4)
#define SUVD_SRE_H264             BIT(5)
#define SUVD_SRE_HEVC             BIT(6)
#define SUVD_SIT_H264             BIT(7)
#define SUVD_SIT_HEVC             BIT(8)
#define SUVD_SCM_H264             BIT(9)
#define SUVD_SCM_HEVC             BIT(10)
#define SUVD_SDB_H264             BIT(11)
#define SUVD_SDB_HEVC             BIT(12)
#define SUVD_SCLR                 BIT(13)
#define SUVD_UVD_SC               BIT(14)
#define SUVD_ENT                  BIT(15)
#define SUVD_IME                  BIT(16)
#define SUVD_SIT_HEVC_DEC         BIT(17)
#define SUVD_SIT_HEVC_ENC         BIT(18)
#define SUVD_SITE                 BIT(19)
#define SUVD_SRE_VP9              BIT(20)
#define SUVD_SCM_VP9              BIT(21)
#define SUVD_SIT_VP9_DEC          BIT(22)
#define SUVD_SDB_VP9              BIT(23)
#define SUVD_IME_HEVC             BIT(24)
#define SUVD_EFC                  BIT(25)
#define SUVD_ALL                  0x1ffffff /* all but EFC */
#define UVD_SUVD_CGC_CTRL         0x5a6
#define VCN_POWER_FENCE           0x5bd  /* cuts off blocks without power (?) */
#define UVD_PGFSM_CONFIG          0xc080 /* 2 bits for each block: 1 on, 2 off */
#define UVD_PGFSM_STATUS          0xc081 /* 0 on, 2 off */
#define UVD_POWER_STATUS          0xc084
#define POWER_STATUS_PG_EN        BIT(8)
#define UVD_SCRATCH9              0xc09d
#define UVD_GFX10_ADDR_CONFIG     0xc0ca

/* Processor, rings and the driver. */
#define UVD_TOP_CTRL                      0x207 /* codec */
#define CODEC_VP9                         9
#define CODEC_H264                        0xb
#define CODEC_HEVC                        0xc
#define CODEC_ENCODE                      0x10
#define UVD_LMI_VCPU_CACHE_VMIDS_MULTI    0x222
#define UVD_GPCOM_SYS_CMD                 0x23f
#define UVD_GPCOM_SYS_DATA0               0x240
#define UVD_GPCOM_SYS_DATA1               0x241
#define UVD_VCPU_NONCACHE_OFFSET1         0x256
#define UVD_VCPU_NONCACHE_SIZE1           0x257
#define UVD_VCPU_CNTL                     0x258
#define VCPU_CLK_EN                       BIT(9)
#define VCPU_SUVD_EN                      BIT(19)
#define VCPU_PRB_TIMEOUT_VAL(n)           ((n) << 20)
#define UVD_CXW_WR                        0x25f
#define CXW_WR_STAT                       BIT(31)
#define UVD_LMI_RBC_RB_VMID               0x263
#define UVD_RBC_RB_RPTR                   0x264
#define UVD_RBC_RB_WPTR                   0x265
#define UVD_RBC_RB_CNTL                   0x269
#define UVD_JOB_DONE                      0x26e
#define UVD_STATUS                        0x26f
#define STATUS_READY                      2
#define STATUS_DECODE                     0x24 /* bit 2 tells the driver that we are busy */
#define STATUS_ENCODE                     0x44
#define UVD_ENGINE_CNTL                   0x586
#define UVD_LMI_VCPU_CACHE3_64BIT_BAR_LOW 0x5b2 /* high is the next one; next window + 2 */
#define UVD_VERSION                       0x5c9 /* major << 16, minor */
#define VERSION_2_2                       0x20002
#define VERSION_PS5                       0x2001b
#define UVD_RB_BASE_LO2                   0x5e1
#define UVD_RB_BASE_HI2                   0x5e2
#define UVD_RB_SIZE2                      0x5e3
#define UVD_RB_RPTR2                      0x5e4
#define UVD_RB_WPTR2                      0x5e5
#define UVD_RB_BASE_LO                    0x5e6
#define UVD_RB_BASE_HI                    0x5e7
#define UVD_RB_SIZE                       0x5e8
#define UVD_RB_RPTR                       0x5e9
#define UVD_RB_WPTR                       0x5ea
#define UVD_LMI_VCPU_NC1_64BIT_BAR_HIGH   0x620
#define UVD_LMI_VCPU_NC1_64BIT_BAR_LOW    0x621
#define UVD_LMI_RBC_RB_64BIT_BAR_HIGH     0x628
#define UVD_LMI_RBC_RB_64BIT_BAR_LOW      0x629

/* Memory interface. */
#define UVD_LMI_CTRL                  0x226
#define LMI_WRITE_CLEAN_TIMER(n)      (n)
#define LMI_WRITE_CLEAN_TIMER_EN      BIT(8)
#define LMI_REQ_MODE                  BIT(9)
#define LMI_MASK_MC_URGENT            BIT(12)
#define LMI_DATA_COHERENCY_EN         BIT(13)
#define LMI_CRC_RESET                 BIT(14)
#define LMI_VCPU_DATA_COHERENCY_EN    BIT(21)
#define UVD_LMI_STATUS                0x227
#define LMI_READ_CLEAN                BIT(0)
#define LMI_UMC_WRITE_CLEAN           BIT(5)
#define UVD_LMI_PERFMON_CTRL          0x22a
#define UVD_MPC_PITCH                 0x238
#define UVD_MPC_SET_MUXA0             0x239
#define UVD_MPC_SET_ALU               0x23e
#define UVD_MIF_CURR_UV_ADDR_CONFIG   0x344 /* these six are listed for VCN 2.5 */
#define UVD_MIF_REF_UV_ADDR_CONFIG    0x345
#define UVD_MIF_RECON1_UV_ADDR_CONFIG 0x346
#define UVD_MIF_CURR_ADDR_CONFIG      0x352
#define UVD_MIF_REF_ADDR_CONFIG       0x353
#define UVD_MIF_RECON1_ADDR_CONFIG    0x385
#define VCN_MEM_BUSY                  0x38c
#define VCN_SURFACE_INDEX             0x39d /* see VCN_SURFACE_* */
#define VCN_SURFACE_DATA              0x39e
#define VCN_SAMPLE_FORMAT_3A7         0x3a7 /* how the memory clients pack 8 or 10 bits */
#define VCN_SAMPLE_FORMAT_3A9         0x3a9
#define VCN_SAMPLE_FORMAT_3AA         0x3aa
#define VCN_SAMPLE_FORMAT_3AB         0x3ab
#define VCN_SAMPLE_FORMAT_3AC         0x3ac
#define VCN_SAMPLE_FORMAT_39F         0x39f

/* Copies between memory and the engine. */
#define VCN_TABLE_COPY_340    0x340 /* VP9 probabilities */
#define VCN_TABLE_COPY_341    0x341
#define VCN_TABLE_COPY_342    0x342
#define VCN_CTX_READ_OFFSET0  0x3a0
#define VCN_CTX_READ_OFFSET1  0x3a1
#define VCN_CTX_READ_SIZE     0x3a2
#define VCN_CTX_WRITE_OFFSET0 0x3a3
#define VCN_CTX_WRITE_OFFSET1 0x3a4
#define VCN_CTX_WRITE_SIZE    0x3a5
#define VCN_DMA_SLOT          0x5ab
#define MDM_DMA_CMD           0x5c0
#define MDM_DMA_STATUS        0x5c1
#define MDM_DMA_CTL           0x5c2
#define MDM_BYPASS            BIT(0)
#define MDM_FOUR_CMD          BIT(1)
#define MDM_ENCODE_MODE       BIT(2)
#define MDM_VP9_DEC_MODE      BIT(3)
#define MDM_ENC_PIPE_BUSY     0x5c3
#define BUSY_IME              BIT(0)
#define BUSY_SMP              BIT(1)
#define BUSY_SIT              BIT(2)
#define BUSY_SDB              BIT(3)
#define BUSY_ENT              BIT(4)
#define BUSY_ENT_HEADER       BIT(5)
#define BUSY_RD_CUR           BIT(7)
#define BUSY_RD_REF           BIT(8)
#define BUSY_EFC              BIT(12)
#define BUSY_MIF_RD_CUR       BIT(16)

/* Surfaces. */
#define VCN_TARGET_PITCH         0x292 /* uv << 17, y */
#define VCN_TARGET_CHROMA_OFFSET 0x29b
#define VCN_SOURCE_LAYOUT        0x351
#define VCN_SOURCE_LUMA_OFFSET   0x358
#define VCN_SOURCE_CHROMA_OFFSET 0x359
#define VCN_REF_LUMA_OFFSET      0x35a
#define VCN_REF_CHROMA_OFFSET    0x35b
#define VCN_DPB_LUMA_OFFSET      0x35e
#define VCN_DPB_CHROMA_OFFSET    0x35f
#define VCN_SOURCE_PITCH         0x360
#define VCN_REF_PITCH            0x361
#define VCN_DPB_PITCH            0x362
#define VCN_MOTION_READ_OFFSET   0x363
#define VCN_MOTION_READ_ROW      0x364
#define VCN_RECON_FIELD          0x380 /* 0 frame, 2 top, 0x102 bottom */
#define VCN_RECON_LAYOUT         0x384
#define LAYOUT_NOT_REFERENCE     BIT(24)
#define LAYOUT_16_BIT            0xc000000
#define VCN_RECON_LUMA_OFFSET    0x388
#define VCN_RECON_CHROMA_OFFSET  0x389
#define VCN_RECON_PITCH          0x38a
#define VCN_MOTION_WRITE_OFFSET  0x38f
#define VCN_MOTION_WRITE_ROW     0x390
#define VCN_INPUT_FORMAT         0x3a6
#define VCN_SWIZZLE_975          0x975
#define VCN_SWIZZLE_976          0x976
#define VCN_ADDR_CONFIG_977      0x977 /* takes the whole value */
#define VCN_SWIZZLE_978          0x978

/* Base addresses.  This is the low half, the high half is the register before. */
#define VCN_BASE_CTX_5EF       0x5ef
#define VCN_BASE_CTX_5F1       0x5f1
#define VCN_BASE_CTX_5F3       0x5f3
#define VCN_BASE_CTX_5F5       0x5f5
#define VCN_BASE_STREAM        0x607
#define VCN_BASE_MOTION_609    0x609
#define VCN_BASE_RECON_60B     0x60b
#define VCN_BASE_REF_60D       0x60d
#define VCN_BASE_SOURCE_CHROMA 0x60f
#define VCN_BASE_TABLES        0x611 /* scaling lists, probabilities; luma of the encoder's source */
#define VCN_BASE_MOTION_613    0x613
#define VCN_BASE_BITSTREAM     0x625
#define VCN_BASE_REF_62B       0x62b
#define VCN_BASE_RECON_635     0x635
#define VCN_BASE_REF_637       0x637
#define VCN_BASE_REF_639       0x639
#define VCN_BASE_REF_63B       0x63b
#define VCN_BASE_REF_63D       0x63d

/* Events. */
#define VCN_EVENT_ENABLE 0x5a1
#define EVENT_SLICE_DONE BIT(24)
#define VCN_EVENT_STATUS 0x5a2
#define VCN_EVENT_ACK    0x5a3

/* Line buffers, more below. */
#define VCN_TILE_INDEX   0x336
#define VCN_TILE_DATA    0x337
#define VCN_BUFFER_INDEX 0x33c /* see VCN_BUFFER_* */
#define VCN_BUFFER_DATA  0x33d
#define VCN_BUFFER_CTRL  0x33f

/* Which buffer belongs to which unit (?). */
#define VCN_BUFFER_MAP_423 0x423
#define VCN_BUFFER_MAP_443 0x443
#define VCN_BUFFER_MAP_489 0x489
#define VCN_BUFFER_MAP_48A 0x48a
#define VCN_BUFFER_MAP_48B 0x48b
#define VCN_BUFFER_MAP_494 0x494
#define VCN_BUFFER_MAP_495 0x495
#define VCN_BUFFER_MAP_49B 0x49b
#define VCN_BUFFER_MAP_4B1 0x4b1
#define VCN_BUFFER_MAP_4C7 0x4c7
#define VCN_BUFFER_MAP_4FA 0x4fa
#define VCN_BUFFER_MAP_50E 0x50e
#define VCN_BUFFER_MAP_50F 0x50f
#define VCN_BUFFER_MAP_52C 0x52c
#define VCN_BUFFER_MAP_52D 0x52d
#define VCN_BUFFER_MAP_6CF 0x6cf
#define VCN_BUFFER_MAP_6D0 0x6d0
#define VCN_BUFFER_MAP_703 0x703
#define VCN_BUFFER_MAP_704 0x704
#define VCN_BUFFER_MAP_705 0x705

/* Reader and parser. */
#define VCN_READER_POSITION          0x28a
#define VCN_READER_SIZE              0x28c
#define VCN_READER_START_CODE        0x28e
#define VCN_PARSER_EVENT             0x401
#define VCN_PARSER_CTRL              0x402
#define VCN_PARSER_STATUS            0x403
#define VCN_READER_CTRL              0x405
#define VCN_READER_STATUS            0x406
#define READER_READY                 0x3fc00000
#define VCN_PARSER_DONE              0x407
#define VCN_PARSER_PENDING           0x409
#define VCN_H264_PICTURE             0x40c /* width in blocks << 8, CABAC */
#define VCN_H264_SLICE               0x40d
#define H264_SLICE_MBAFF             BIT(3)
#define H264_SLICE_CABAC_INIT(n)     ((n) << 4)
#define H264_SLICE_QP(n)             ((n) << 8)
#define H264_SLICE_INDEX(n)          ((n) << 16)
#define VCN_READER_RESET             0x41a
#define VCN_PARSER_SIZE              0x41d
#define VCN_HEVC_SPS                 0x41e
#define HEVC_SPS_DEPTH(n)            ((n) * 0x11) /* above 8 bit, luma and chroma */
#define HEVC_SPS_PCM                 BIT(10)
#define HEVC_SPS_PCM_LUMA_BITS(n)    ((n) << 11)
#define HEVC_SPS_PCM_CHROMA_BITS(n)  ((n) << 15)
#define HEVC_SPS_AMP                 BIT(19)
#define HEVC_SPS_DEPTH_INTRA(n)      ((n) << 20)
#define HEVC_SPS_DEPTH_INTER(n)      ((n) << 23)
#define VCN_HEVC_BLOCK_SIZES         0x41f
#define HEVC_CTB(n)                  (n)        /* log2, above 8 */
#define HEVC_MIN_CB(n)               ((n) << 2) /* log2, above 8 */
#define HEVC_MAX_TB(n)               ((n) << 4) /* log2, above 4 */
#define HEVC_MIN_TB(n)               ((n) << 6) /* log2, above 4 */
#define HEVC_PCM_MAX(n)              ((n) << 8)
#define HEVC_PCM_MIN(n)              ((n) << 10)
#define HEVC_TBS_IN_ROW(n)           ((n) << 12) /* log2 */
#define HEVC_TBS_IN_CTB(n)           (0x8000u << (n))
#define VCN_HEVC_PPS                 0x420
#define HEVC_PPS_SIGN_HIDING         BIT(0)
#define HEVC_PPS_TRANSFORM_SKIP      BIT(1)
#define HEVC_PPS_CU_QP_DELTA         BIT(2)
#define HEVC_PPS_LOG2_QG(n)          ((n) << 3) /* in units of the smallest transform */
#define HEVC_PPS_TRANSQUANT_BYPASS   BIT(16)
#define HEVC_PPS_WPP                 BIT(17)
#define HEVC_PPS_LOG2_CTB(n)         ((n) << 21)
#define VCN_HEVC_SLICE               0x421
#define HEVC_SLICE_SAO(n)            ((n) << 2) /* 1 luma, 2 chroma */
#define HEVC_SLICE_L0(n)             ((n) << 4) /* entries - 1 */
#define HEVC_SLICE_L1(n)             ((n) << 8)
#define HEVC_SLICE_MVD_L1_ZERO(n)    ((n) << 12)
#define HEVC_SLICE_CABAC_INIT(n)     ((n) << 13)
#define HEVC_SLICE_MERGE(n)          ((n) << 14)
#define HEVC_SLICE_FILTER_ACROSS(n)  ((n) << 17)
#define VCN_HEVC_SLICE_QP            0x422
#define VCN_PARSER_RESET             0x424
#define VCN_H264_PPS                 0x429
#define H264_PPS_DIRECT_8X8          BIT(1)
#define H264_PPS_FIELD               BIT(2)
#define H264_PPS_CB_QP(n)            (((n) & 31) << 3)
#define H264_PPS_CR_QP(n)            (((n) & 31) << 8)
#define H264_PPS_TRANSFORM_8X8       0x2001
#define H264_PPS_BUFFER_MODE(n)      ((n) << 24)
#define VCN_H264_SLICE_QP            0x42a
#define VCN_H264_DEBLOCK             0x42b
#define H264_DEBLOCK_ALPHA(n)        (((n) & 31) << 21) /* offsets as in the standard */
#define H264_DEBLOCK_BETA(n)         (((n) & 31) << 25)
#define H264_DEBLOCK_IDC(n)          ((n) << 30)
#define VCN_H264_HEIGHT              0x42f
#define VCN_PARSER_POSITION          0x430
#define VCN_VP9_FRAME                0x440
#define VP9_FRAME_INTER              BIT(0)
#define VP9_FRAME_INTRA_ONLY         BIT(1)
#define VP9_FRAME_LAST_INTER         BIT(2) /* the last frame was no key frame */
#define VP9_FRAME_PARALLEL           BIT(5)
#define VP9_FRAME_SEGMENTS           BIT(6)
#define VP9_FRAME_SEGMENT_MAP        BIT(7)
#define VP9_FRAME_SEGMENT_TEMPORAL   BIT(8)
#define VP9_FRAME_HIGH_PRECISION     BIT(9)
#define VP9_FRAME_TX_MODE(n)         ((n) << 10)
#define VP9_FRAME_REFERENCE_MODE(n)  ((n) << 13)
#define VP9_FRAME_COMPOUND_FIRST(n)  ((n) << 15)
#define VP9_FRAME_COMPOUND_SECOND(n) ((n) << 17)
#define VP9_FRAME_COMPOUND_FIXED(n)  ((n) << 19)
#define VP9_FRAME_SIGN_BIAS(n)       ((n) << 22)
#define VP9_FRAME_INTERPOLATION(n)   ((n) << 25)
#define VP9_FRAME_HAVE_MAP           BIT(28)
#define VP9_FRAME_RESILIENT          BIT(29)
#define VCN_VP9_QUANT                0x441
#define VP9_QUANT_LOSSLESS           BIT(0)
#define VP9_QUANT_BASE(n)            ((n) << 8)
#define VP9_QUANT_DEPTH(n)           ((n) << 16)

/* Residual data and intra prediction. */
#define VCN_RESIDUAL_EVENT     0x481
#define VCN_RESIDUAL_CTRL      0x482
#define RESIDUAL_TAKE_LISTS    BIT(9)
#define VCN_RESIDUAL_STATUS    0x483
#define RESIDUAL_LISTS_TAKEN   BIT(11)
#define VCN_RESIDUAL_PITCH     0x484
#define VCN_RESIDUAL_FORMAT    0x485
#define HEVC_RESIDUAL_DEPTH(n) ((n) * 0x11)
#define HEVC_RESIDUAL_SCALING  BIT(8)
#define VCN_RESIDUAL_SIZE      0x486
#define VCN_INTRA_MODE         0x487
#define INTRA_CONSTRAINED      BIT(0)
#define HEVC_INTRA_CTB(log2)   (2u << (log2))
#define HEVC_INTRA_SMOOTHING   BIT(8)
#define VCN_RESIDUAL_SLICE     0x488
#define VCN_SCALING_DC0        0x48c
#define VCN_SCALING_DC1        0x48f

/* Prediction from other pictures. */
#define VCN_INTER_EVENT              0x4c1
#define VCN_INTER_CTRL               0x4c2
#define VCN_INTER_STATUS             0x4c3
#define VCN_REF_SIZE_INDEX           0x4c4
#define VCN_REF_SIZE_DATA            0x4c5
#define VCN_INTER_PITCH              0x4c6
#define VCN_INTER_SIZE               0x4c8
#define VCN_INTER_LISTS              0x4c9
#define INTER_WEIGHTS(n)             (n) /* 1 implicit, 3 explicit */
#define INTER_L0(n)                  ((n) << 2)
#define INTER_L1(n)                  ((n) << 8)
#define INTER_TOP_FIELD              0x14000
#define INTER_BOTTOM_FIELD           0x18000
#define VCN_INTER_MODE               0x4ca
#define HEVC_INTER_COL_L0            0x3000 /* list of the picture that lends its motion */
#define HEVC_INTER_COL_L1            0x1000
#define HEVC_INTER_ONLY_PAST         BIT(14)
#define HEVC_INTER_PARALLEL_MERGE(n) ((n) << 15) /* log2 */
#define HEVC_INTER_MERGE(n)          ((n) << 21)
#define H264_INTER_MBAFF             BIT(0)
#define H264_INTER_IMPLICIT          BIT(8)
#define H264_INTER_SPATIAL(n)        ((n) << 9)
#define VCN_INTER_BLOCKS             0x4cb
#define VCN_REF_TABLE                0x4cd
#define REF_TABLE_WEIGHTS            0x41
#define REF_TABLE_POCS               0x43
#define REF_TABLE_OFFSETS            0x45
#define VCN_REF_TABLE_INDEX          0x4ce
#define VCN_REF_TABLE_DATA           0x4cf
#define VCN_CUR_POC0                 0x4d0 /* of the frame or the top field */
#define VCN_CUR_POC1                 0x4d1 /* of the bottom field */
#define VCN_COL_POC0                 0x4d2 /* of the picture that lends its motion */
#define VCN_COL_POC1                 0x4d3
#define VCN_COL_KIND                 0x4d4
#define VCN_REF_LIST0                0x4d5
#define VCN_REF_LIST1                0x4e5

/* Motion vectors. */
#define VCN_MV_EVENT       0x501
#define VCN_MV_CTRL        0x502
#define VCN_MV_STATUS      0x503
#define VCN_MV_COL_BLOCK   0x507
#define VCN_MV_POSITION    0x508
#define VCN_MV_SLICE_START 0x510
#define VCN_MV_TILES       0x511
#define VCN_MV_SIZE        0x513
#define VCN_MV_COL_SOURCE  0x514
#define VCN_MV_BLOCKS      0x527
#define VCN_MV_VP9_FRAME   0x52e

/* Deblocking and output. */
#define VCN_DEBLOCK_EVENT     0x541
#define VCN_DEBLOCK_CTRL      0x542
#define VCN_DEBLOCK_STATUS    0x543
#define VCN_DEBLOCK_SIZE      0x545
#define VCN_DEBLOCK_BLOCKS    0x549
#define DEBLOCK_COLS(n)       (((n) - 1) << 4)
#define DEBLOCK_ROWS(n)       (((n) - 1) << 12)
#define DEBLOCK_LOG2_CTB(n)   ((n) << 22) /* above 16 */
#define DEBLOCK_LOG2_TBS(n)   ((n) << 24)
#define VCN_DEBLOCK_SLICE     0x54a
#define VCN_DEBLOCK_PUT       0x54c /* an empty block */
#define VCN_HEVC_DEBLOCK      0x550
#define DEBLOCK_CB_OFFSET(n)  ((n) & 31)
#define DEBLOCK_CR_OFFSET(n)  (((n) & 31) << 5)
#define DEBLOCK_BETA(n)       (((n) & 15) << 10)
#define DEBLOCK_TC(n)         (((n) & 15) << 14)
#define DEBLOCK_OFF           BIT(18)
#define DEBLOCK_ACROSS_TILES  BIT(19)
#define DEBLOCK_ACROSS_SLICES BIT(20)
#define DEBLOCK_MIN_TB(n)     ((n) << 21)
#define DEBLOCK_NOT_PCM       BIT(23)
#define DEBLOCK_SAO(n)        ((n) << 24)
#define VCN_FILTER_START      0x551
#define VCN_DEBLOCK_MODE      0x554
#define VCN_DEBLOCK_RESTART   0x558
#define VCN_H264_ENC_DEBLOCK  0x55a
#define VCN_VP9_FILTER_LEVELS 0x55c /* and the 11 after it */

/* H.264 encoder. */
#define VCN_H264_ENC_START    0x180
#define VCN_H264_ENC_BLOCK_QP 0x181
#define VCN_H264_ENC_SLICE_QP 0x183
#define VCN_H264_ENC_WIDTH    0x185
#define VCN_H264_ENC_REFRESH  0x186
#define VCN_H264_ENC_STATUS   0x187
#define VCN_H264_ENC_WAIT     0x188 /* busy bits this block has to wait for */
#define VCN_H264_ENC_FETCH    0x189
#define VCN_H264_ENC_BLOCKS   0x196
#define VCN_FETCH             0x3bb
#define VCN_ENC_FLUSH         0x4a7

/* Encoder: rate and cost. */
#define VCN_ENC_SLICE_QP  0x190
#define VCN_ACTIVITY_QP   0x198 /* signed, from bit 22 */
#define VCN_ACTIVITY_CTRL 0x19d
#define VCN_ACTIVITY_RULE 0x19e
#define VCN_ACTIVITY_SIZE 0x19f
#define VCN_WEIGHT_INDEX  0x1a4
#define VCN_WEIGHT_DATA   0x1a5

/* Encoder: motion search. */
#define VCN_SEARCH_LIMIT_INDEX 0x4fe
#define VCN_SEARCH_LIMIT_DATA  0x4ff
#define VCN_SEARCH_START       0x680
#define VCN_SEARCH_BLOCK       0x681
#define VCN_SEARCH_RANGE       0x682
#define VCN_SEARCH_SKIP        0x683
#define VCN_SEARCH_NEIGHBORS   0x685
#define VCN_SEARCH_SIZE        0x688
#define VCN_SEARCH_DEPTH_689   0x689
#define VCN_SEARCH_DEPTH_68A   0x68a
#define VCN_SEARCH_DEPTH_68B   0x68b
#define VCN_SEARCH_MERGE       0x692
#define VCN_SEARCH_SHAPES      0x695
#define VCN_SEARCH_CTRL        0x696
#define VCN_SEARCH_TABLE_INDEX 0x69d
#define VCN_SEARCH_TABLE_DATA  0x69e

/* Encoder: prediction and choice of modes. */
#define VCN_MODES_START      0x490
#define VCN_MODES_BLOCK      0x491
#define VCN_MODES_WEIGHT_49D 0x49d
#define VCN_MODES_NEIGHBORS  0x49f
#define VCN_MODES_WEIGHT_4B7 0x4b7
#define VCN_MODES_WEIGHT_4B8 0x4b8
#define VCN_PREDICTION_START 0x4fb
#define VCN_PREDICTION_BLOCK 0x4fc

/* Encoder: bits. */
#define VCN_STREAM_LIMIT    0x2c0
#define VCN_STREAM_POSITION 0x2d2
#define VCN_WRITER_CMD      0x6c0
#define WRITER_PUSH         1
#define WRITER_CLOSE        2
#define WRITER_FILL         5
#define VCN_WRITER_MODE     0x6c1
#define VCN_WRITER_BITS     0x6c2
#define VCN_WRITER_DATA     0x6c3
#define VCN_WRITER_TOTAL    0x6c5 /* bits so far */
#define VCN_WRITER_SIZE     0x6c7
#define VCN_HEVC_ENC_SPS    0x6c8
#define VCN_HEVC_ENC_PPS    0x6ca
#define VCN_ENC_SLICE_TYPE  0x6cb
#define VCN_BITS_SLICE_QP   0x6cc
#define VCN_BITS_START      0x6cd
#define VCN_BITS_BLOCK      0x6ce
#define VCN_ENTROPY_CTRL    0x6d1
#define VCN_SAO_STATE_OUT   0x6d3
#define VCN_WRITER_STATUS   0x6d7
#define VCN_OUTPUT_START    0x700
#define VCN_OUTPUT_BLOCK    0x701
#define VCN_OUTPUT_MODE     0x706
#define VCN_OUTPUT_SIZE     0x707
#define VCN_SAO_STATE_IN    0x709

/* Encoder: RGB input ("EFC" in the clock and busy bits). */
#define VCN_EFC_BLOCK_SIZE    0x399
#define VCN_EFC_CTRL          0x780
#define VCN_EFC_BUSY          0x781
#define VCN_EFC_FILTER(n)     (0x78a + (n))
#define VCN_EFC_UNITS         0x794
#define VCN_EFC_ROUND_798     0x798
#define VCN_EFC_INDEX         0x79c
#define VCN_EFC_DATA          0x79d
#define VCN_EFC_ROUND_7A0     0x7a0
#define VCN_EFC_POSITION(n)   (0x7a4 + (n))
#define VCN_EFC_MATRIX(n)     (0x7a9 + (n))
#define VCN_EFC_INPUT_MASK(n) (0x7af + (n))
#define VCN_EFC_RANGE(n)      (0x7b6 + (n))
#define VCN_EFC_CURVE(n)      (0x7bc + (n))

/*
 * Line buffers.  The units share memory inside the engine, and each buffer has
 * a register for its start and one for its size.  Four groups have registers of
 * their own, the others are behind VCN_BUFFER_INDEX.
 */
#define VCN_LINE_A(n)      (0x2e4 + (n))
#define VCN_LINE_A_SIZE(n) (0x2f4 + (n))
#define VCN_LINE_B(n)      (0x304 + (n))
#define VCN_LINE_B_SIZE(n) (0x310 + (n))
#define VCN_LINE_C(n)      (0x31c + (n))
#define VCN_LINE_C_SIZE(n) (0x324 + (n))
#define VCN_LINE_D(n)      (0x32c + (n))
#define VCN_LINE_D_SIZE(n) (0x330 + (n))
/* Numbers for VCN_BUFFER_INDEX. */
#define VCN_BUFFER_CREDITS(n) (n) /* (?) */
#define VCN_LINE_E(n)         (0x10 + (n))
#define VCN_LINE_E_SIZE(n)    (0x18 + (n))
#define VCN_LINE_F(n)         (0x20 + (n))
#define VCN_LINE_F_SIZE(n)    (0x2c + (n))
#define VCN_LINE_G(n)         (0x38 + (n))
#define VCN_LINE_G_SIZE(n)    (0x40 + (n))
#define VCN_LINE_H(n)         (0x48 + (n))
#define VCN_LINE_H_SIZE(n)    (0x4c + (n))
#define VCN_LINE_I(n)         (0x50 + (n))
#define VCN_LINE_I_SIZE(n)    (0x58 + (n))

/* Numbers for VCN_SURFACE_INDEX. */
#define VCN_SURFACE_ADDR_CONFIG4  4
#define VCN_SURFACE_SAMPLE_FORMAT 7
#define VCN_SURFACE_ADDR_CONFIG14 14
#define VCN_SURFACE_ENC_PADDING   0x15
#define VCN_SURFACE_ENC_SIZE      0x16
#define VCN_SURFACE_INPUT_ORDER   0x18
#define VCN_SURFACE_EFC_UNITS     0x22
#define VCN_SURFACE_HEIGHT        0x2d
#define VCN_SURFACE_WIDTH         0x2e
#define VCN_SURFACE_UNKNOWN(n)    (n)

/*
 * Numbers for UVD_CTX_INDEX, "ix" as in the kernel.  Each memory client can only
 * reach blocks of 256 bytes in a range of its own.
 */
#define ixUVD_LMI_VMID_INTERNAL  0x99
#define ixUVD_LMI_VMID_INTERNAL2 0x9a
#define ixUVD_LMI_VMID_INTERNAL3 0x162
#define ixVCN_ENC_VMID           0x1b0
#define ixVCN_LMI_IDLE           0xa5
#define LMI_ALL_IDLE             0x4cf0000
#define ixVCN_RANGE(n)           (0x120 + 2 * (n)) /* first block, last block */
#define ixVCN_RANGE_HIGH(n)      (0x1e + (n))      /* bits 40 to 55 of both, in another order */
#define ixVCN_RANGE_ENABLE       0x15c
#define ixVCN_UNKNOWN(n)         (n)

/* Written with the same values each time.  What they do is unknown. */
#define VCN_UNKNOWN_182 0x182
#define VCN_UNKNOWN_184 0x184
#define VCN_UNKNOWN_194 0x194
#define VCN_UNKNOWN_195 0x195
#define VCN_UNKNOWN_197 0x197
#define VCN_UNKNOWN_199 0x199
#define VCN_UNKNOWN_19B 0x19b
#define VCN_UNKNOWN_1A0 0x1a0
#define VCN_UNKNOWN_1A1 0x1a1
#define VCN_UNKNOWN_218 0x218
#define VCN_UNKNOWN_21A 0x21a
#define VCN_UNKNOWN_21D 0x21d
#define VCN_UNKNOWN_21E 0x21e
#define VCN_UNKNOWN_28F 0x28f
#define VCN_UNKNOWN_2B4 0x2b4
#define VCN_UNKNOWN_2C7 0x2c7
#define VCN_UNKNOWN_2CE 0x2ce
#define VCN_UNKNOWN_2CF 0x2cf
#define VCN_UNKNOWN_2D0 0x2d0
#define VCN_UNKNOWN_2D1 0x2d1
#define VCN_UNKNOWN_2DF 0x2df
#define VCN_UNKNOWN_2E2 0x2e2
#define VCN_UNKNOWN_338 0x338
#define VCN_UNKNOWN_339 0x339
#define VCN_UNKNOWN_33A 0x33a
#define VCN_UNKNOWN_343 0x343
#define VCN_UNKNOWN_350 0x350
#define VCN_UNKNOWN_356 0x356
#define VCN_UNKNOWN_357 0x357
#define VCN_UNKNOWN_35C 0x35c
#define VCN_UNKNOWN_35D 0x35d
#define VCN_UNKNOWN_382 0x382
#define VCN_UNKNOWN_383 0x383
#define VCN_UNKNOWN_38B 0x38b
#define VCN_UNKNOWN_39A 0x39a
#define VCN_UNKNOWN_3B0 0x3b0
#define VCN_UNKNOWN_3BA 0x3ba
#define VCN_UNKNOWN_3BC 0x3bc
#define VCN_UNKNOWN_400 0x400
#define VCN_UNKNOWN_40B 0x40b
#define VCN_UNKNOWN_433 0x433
#define VCN_UNKNOWN_435 0x435
#define VCN_UNKNOWN_49C 0x49c
#define VCN_UNKNOWN_4A3 0x4a3
#define VCN_UNKNOWN_4A8 0x4a8
#define VCN_UNKNOWN_4AA 0x4aa
#define VCN_UNKNOWN_4F6 0x4f6
#define VCN_UNKNOWN_4F8 0x4f8
#define VCN_UNKNOWN_4F9 0x4f9
#define VCN_UNKNOWN_506 0x506
#define VCN_UNKNOWN_512 0x512
#define VCN_UNKNOWN_51C 0x51c
#define VCN_UNKNOWN_531 0x531
#define VCN_UNKNOWN_54E 0x54e
#define VCN_UNKNOWN_54F 0x54f
#define VCN_UNKNOWN_552 0x552
#define VCN_UNKNOWN_569 0x569
#define VCN_UNKNOWN_587 0x587
#define VCN_UNKNOWN_589 0x589
#define VCN_UNKNOWN_5A8 0x5a8
#define VCN_UNKNOWN_5A9 0x5a9
#define VCN_UNKNOWN_5EC 0x5ec
#define VCN_UNKNOWN_5ED 0x5ed
#define VCN_UNKNOWN_686 0x686
#define VCN_UNKNOWN_687 0x687
#define VCN_UNKNOWN_68C 0x68c
#define VCN_UNKNOWN_68D 0x68d
#define VCN_UNKNOWN_68F 0x68f
#define VCN_UNKNOWN_691 0x691
#define VCN_UNKNOWN_693 0x693
#define VCN_UNKNOWN_694 0x694
#define VCN_UNKNOWN_697 0x697
#define VCN_UNKNOWN_6C6 0x6c6
#define VCN_UNKNOWN_6C9 0x6c9
#define VCN_UNKNOWN_6D2 0x6d2
#define VCN_UNKNOWN_6D8 0x6d8
#define VCN_UNKNOWN_708 0x708
#define VCN_UNKNOWN_70A 0x70a
#define VCN_UNKNOWN_796 0x796
#define VCN_UNKNOWN_7A3 0x7a3
#define VCN_UNKNOWN_973 0x973
#define VCN_UNKNOWN_974 0x974
#define VCN_UNKNOWN_9E8 0x9e8
#define VCN_UNKNOWN_9E9 0x9e9
#define VCN_UNKNOWN_9EA 0x9ea
#define VCN_UNKNOWN_9EB 0x9eb
#define VCN_UNKNOWN_9EC 0x9ec
#define VCN_UNKNOWN_9ED 0x9ed
#define VCN_UNKNOWN_9EE 0x9ee

#endif
