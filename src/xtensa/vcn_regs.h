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

#define BIT(n)                           (1u << (n))

/* Clocks, power and reset. */
#define UVD_CTX_INDEX                    0x1e8u
#define UVD_CTX_DATA                     0x1e9u
#define UVD_CGC_GATE                     0x1eau
#define CGC_GATE_SYS                     BIT(0)
#define CGC_GATE_UDEC                    BIT(1)
#define CGC_GATE_MPEG2                   BIT(2)
#define CGC_GATE_REGS                    BIT(3)
#define CGC_GATE_RBC                     BIT(4)
#define CGC_GATE_LMI_MC                  BIT(5)
#define CGC_GATE_LMI_UMC                 BIT(6)
#define CGC_GATE_IDCT                    BIT(7)
#define CGC_GATE_MPRD                    BIT(8)
#define CGC_GATE_MPC                     BIT(9)
#define CGC_GATE_LBSI                    BIT(10)
#define CGC_GATE_LRBBM                   BIT(11)
#define CGC_GATE_UDEC_RE                 BIT(12)
#define CGC_GATE_UDEC_CM                 BIT(13)
#define CGC_GATE_UDEC_IT                 BIT(14)
#define CGC_GATE_UDEC_DB                 BIT(15)
#define CGC_GATE_UDEC_MP                 BIT(16)
#define CGC_GATE_WCB                     BIT(17)
#define CGC_GATE_VCPU                    BIT(18)
#define CGC_GATE_SCPU                    BIT(19)
#define CGC_GATE_MMSCH                   BIT(20)
#define UVD_CGC_STATUS                   0x1ebu
#define CGC_ALL_DEC_ACTIVE               BIT(31)
#define UVD_CGC_CTRL                     0x1ecu
#define CGC_DYN_CLOCK_MODE               BIT(0)
#define CGC_CLK_GATE_DLY_TIMER(n)        ((n) << 2)
#define CGC_CLK_OFF_DELAY(n)             ((n) << 6)
#define UVD_SOFT_RESET                   0x260u
#define SOFT_RESET_LBSI                  BIT(1)
#define SOFT_RESET_UDEC                  BIT(4)
#define SOFT_RESET_MPC                   BIT(8)
#define SOFT_RESET_EFC                   BIT(9)
#define SOFT_RESET_MPRD                  BIT(11)
#define SOFT_RESET_IDCT                  BIT(12)
#define SOFT_RESET_MIF                   BIT(15)
#define SOFT_RESET_LCM                   BIT(16)
#define SOFT_RESET_SUVD                  BIT(17)
#define SOFT_RESET_LBSI_DONE             BIT(18)
#define SOFT_RESET_MPC_DONE              BIT(22)
#define SOFT_RESET_MPRD_DONE             (BIT(23) | BIT(24))
#define SOFT_RESET_IDCT_DONE             BIT(25)
#define SOFT_RESET_MIF_DONE              BIT(26)
#define SOFT_RESET_SUVD_DONE             (BIT(28) | BIT(29) | BIT(31))
#define UVD_LCM_CGC_CNTRL                0x2e3u    /* listed for VCN 2.5 */
#define LCM_CGC_FORCE_OFF                BIT(18)
#define LCM_CGC_FORCE_ON                 BIT(19)
#define LCM_CGC_OFF_DELAY(n)             ((n) << 20)
#define LCM_CGC_ON_DELAY(n)              ((n) << 28)
#define UVD_SUVD_CGC_GATE                0x5a4u
#define SUVD_SRE                         BIT(0)
#define SUVD_SIT                         BIT(1)
#define SUVD_SMP                         BIT(2)
#define SUVD_SCM                         BIT(3)
#define SUVD_SDB                         BIT(4)
#define SUVD_SRE_H264                    BIT(5)
#define SUVD_SRE_HEVC                    BIT(6)
#define SUVD_SIT_H264                    BIT(7)
#define SUVD_SIT_HEVC                    BIT(8)
#define SUVD_SCM_H264                    BIT(9)
#define SUVD_SCM_HEVC                    BIT(10)
#define SUVD_SDB_H264                    BIT(11)
#define SUVD_SDB_HEVC                    BIT(12)
#define SUVD_SCLR                        BIT(13)
#define SUVD_UVD_SC                      BIT(14)
#define SUVD_ENT                         BIT(15)
#define SUVD_IME                         BIT(16)
#define SUVD_SIT_HEVC_DEC                BIT(17)
#define SUVD_SIT_HEVC_ENC                BIT(18)
#define SUVD_SITE                        BIT(19)
#define SUVD_SRE_VP9                     BIT(20)
#define SUVD_SCM_VP9                     BIT(21)
#define SUVD_SIT_VP9_DEC                 BIT(22)
#define SUVD_SDB_VP9                     BIT(23)
#define SUVD_IME_HEVC                    BIT(24)
#define SUVD_EFC                         BIT(25)
#define SUVD_ALL                         0x1ffffffu    /* all but EFC */
#define UVD_SUVD_CGC_CTRL                0x5a6u
#define VCN_POWER_FENCE                  0x5bdu    /* cuts off blocks without power (?) */
#define UVD_PGFSM_CONFIG                 0xc080u    /* 2 bits for each block: 1 on, 2 off */
#define UVD_PGFSM_STATUS                 0xc081u    /* 0 on, 2 off */
#define UVD_POWER_STATUS                 0xc084u
#define POWER_STATUS_PG_EN               BIT(8)
#define UVD_SCRATCH9                     0xc09du
#define UVD_GFX10_ADDR_CONFIG            0xc0cau

/* Processor, rings and the driver. */
#define UVD_TOP_CTRL                     0x207u    /* codec */
#define CODEC_VP9                        9u
#define CODEC_H264                       0xbu
#define CODEC_HEVC                       0xcu
#define CODEC_ENCODE                     0x10u
#define UVD_LMI_VCPU_CACHE_VMIDS_MULTI   0x222u
#define UVD_GPCOM_SYS_CMD                0x23fu
#define UVD_GPCOM_SYS_DATA0              0x240u
#define UVD_GPCOM_SYS_DATA1              0x241u
#define UVD_VCPU_NONCACHE_OFFSET1        0x256u
#define UVD_VCPU_NONCACHE_SIZE1          0x257u
#define UVD_VCPU_CNTL                    0x258u
#define VCPU_CLK_EN                      BIT(9)
#define VCPU_SUVD_EN                     BIT(19)
#define VCPU_PRB_TIMEOUT_VAL(n)          ((n) << 20)
#define UVD_CXW_WR                       0x25fu
#define CXW_WR_STAT                      BIT(31)
#define UVD_LMI_RBC_RB_VMID              0x263u
#define UVD_RBC_RB_RPTR                  0x264u
#define UVD_RBC_RB_WPTR                  0x265u
#define UVD_RBC_RB_CNTL                  0x269u
#define UVD_JOB_DONE                     0x26eu
#define UVD_STATUS                       0x26fu
#define STATUS_READY                     2u
#define STATUS_DECODE                    0x24u        /* bit 2 tells the driver that we are busy */
#define STATUS_ENCODE                    0x44u
#define UVD_ENGINE_CNTL                  0x586u
#define UVD_LMI_VCPU_CACHE3_64BIT_BAR_LOW 0x5b2u    /* high is the next one; next window + 2 */
#define UVD_VERSION                      0x5c9u    /* major << 16, minor */
#define VERSION_2_2                      0x20002u
#define VERSION_PS5                      0x2001bu
#define UVD_RB_BASE_LO2                  0x5e1u
#define UVD_RB_BASE_HI2                  0x5e2u
#define UVD_RB_SIZE2                     0x5e3u
#define UVD_RB_RPTR2                     0x5e4u
#define UVD_RB_WPTR2                     0x5e5u
#define UVD_RB_BASE_LO                   0x5e6u
#define UVD_RB_BASE_HI                   0x5e7u
#define UVD_RB_SIZE                      0x5e8u
#define UVD_RB_RPTR                      0x5e9u
#define UVD_RB_WPTR                      0x5eau
#define UVD_LMI_VCPU_NC1_64BIT_BAR_HIGH  0x620u
#define UVD_LMI_VCPU_NC1_64BIT_BAR_LOW   0x621u
#define UVD_LMI_RBC_RB_64BIT_BAR_HIGH    0x628u
#define UVD_LMI_RBC_RB_64BIT_BAR_LOW     0x629u

/* Memory interface. */
#define UVD_LMI_CTRL                     0x226u
#define LMI_WRITE_CLEAN_TIMER(n)         (n)
#define LMI_WRITE_CLEAN_TIMER_EN         BIT(8)
#define LMI_REQ_MODE                     BIT(9)
#define LMI_MASK_MC_URGENT               BIT(12)
#define LMI_DATA_COHERENCY_EN            BIT(13)
#define LMI_CRC_RESET                    BIT(14)
#define LMI_VCPU_DATA_COHERENCY_EN       BIT(21)
#define UVD_LMI_STATUS                   0x227u
#define LMI_READ_CLEAN                   BIT(0)
#define LMI_UMC_WRITE_CLEAN              BIT(5)
#define UVD_LMI_PERFMON_CTRL             0x22au
#define UVD_MPC_PITCH                    0x238u
#define UVD_MPC_SET_MUXA0                0x239u
#define UVD_MPC_SET_ALU                  0x23eu
#define UVD_MIF_CURR_UV_ADDR_CONFIG      0x344u    /* these six are listed for VCN 2.5 */
#define UVD_MIF_REF_UV_ADDR_CONFIG       0x345u
#define UVD_MIF_RECON1_UV_ADDR_CONFIG    0x346u
#define UVD_MIF_CURR_ADDR_CONFIG         0x352u
#define UVD_MIF_REF_ADDR_CONFIG          0x353u
#define UVD_MIF_RECON1_ADDR_CONFIG       0x385u
#define VCN_MEM_BUSY                     0x38cu
#define VCN_SURFACE_INDEX                0x39du    /* see VCN_SURFACE_* */
#define VCN_SURFACE_DATA                 0x39eu
#define VCN_SAMPLE_FORMAT_3A7            0x3a7u    /* how the memory clients pack 8 or 10 bits */
#define VCN_SAMPLE_FORMAT_3A9            0x3a9u
#define VCN_SAMPLE_FORMAT_3AA            0x3aau
#define VCN_SAMPLE_FORMAT_3AB            0x3abu
#define VCN_SAMPLE_FORMAT_3AC            0x3acu
#define VCN_SAMPLE_FORMAT_39F            0x39fu

/* Copies between memory and the engine. */
#define VCN_TABLE_COPY_340               0x340u    /* VP9 probabilities */
#define VCN_TABLE_COPY_341               0x341u
#define VCN_TABLE_COPY_342               0x342u
#define VCN_CTX_READ_OFFSET0             0x3a0u
#define VCN_CTX_READ_OFFSET1             0x3a1u
#define VCN_CTX_READ_SIZE                0x3a2u
#define VCN_CTX_WRITE_OFFSET0            0x3a3u
#define VCN_CTX_WRITE_OFFSET1            0x3a4u
#define VCN_CTX_WRITE_SIZE               0x3a5u
#define VCN_DMA_SLOT                     0x5abu
#define MDM_DMA_CMD                      0x5c0u
#define MDM_DMA_STATUS                   0x5c1u
#define MDM_DMA_CTL                      0x5c2u
#define MDM_BYPASS                       BIT(0)
#define MDM_FOUR_CMD                     BIT(1)
#define MDM_ENCODE_MODE                  BIT(2)
#define MDM_VP9_DEC_MODE                 BIT(3)
#define MDM_ENC_PIPE_BUSY                0x5c3u
#define BUSY_IME                         BIT(0)
#define BUSY_SMP                         BIT(1)
#define BUSY_SIT                         BIT(2)
#define BUSY_SDB                         BIT(3)
#define BUSY_ENT                         BIT(4)
#define BUSY_ENT_HEADER                  BIT(5)
#define BUSY_RD_CUR                      BIT(7)
#define BUSY_RD_REF                      BIT(8)
#define BUSY_EFC                         BIT(12)
#define BUSY_MIF_RD_CUR                  BIT(16)

/* Surfaces. */
#define VCN_TARGET_PITCH                 0x292u    /* uv << 17, y */
#define VCN_TARGET_CHROMA_OFFSET         0x29bu
#define VCN_SOURCE_LAYOUT                0x351u
#define VCN_SOURCE_LUMA_OFFSET           0x358u
#define VCN_SOURCE_CHROMA_OFFSET         0x359u
#define VCN_REF_LUMA_OFFSET              0x35au
#define VCN_REF_CHROMA_OFFSET            0x35bu
#define VCN_DPB_LUMA_OFFSET              0x35eu
#define VCN_DPB_CHROMA_OFFSET            0x35fu
#define VCN_SOURCE_PITCH                 0x360u
#define VCN_REF_PITCH                    0x361u
#define VCN_DPB_PITCH                    0x362u
#define VCN_MOTION_READ_OFFSET           0x363u
#define VCN_MOTION_READ_ROW              0x364u
#define VCN_RECON_FIELD                  0x380u    /* 0 frame, 2 top, 0x102 bottom */
#define VCN_RECON_LAYOUT                 0x384u
#define VCN_RECON_LUMA_OFFSET            0x388u
#define VCN_RECON_CHROMA_OFFSET          0x389u
#define VCN_RECON_PITCH                  0x38au
#define VCN_MOTION_WRITE_OFFSET          0x38fu
#define VCN_MOTION_WRITE_ROW             0x390u
#define VCN_INPUT_FORMAT                 0x3a6u
#define VCN_SWIZZLE_975                  0x975u
#define VCN_SWIZZLE_976                  0x976u
#define VCN_ADDR_CONFIG_977              0x977u    /* takes the whole value */
#define VCN_SWIZZLE_978                  0x978u

/* Base addresses.  This is the low half, the high half is the register before. */
#define VCN_BASE_CTX_5EF                 0x5efu
#define VCN_BASE_CTX_5F1                 0x5f1u
#define VCN_BASE_CTX_5F3                 0x5f3u
#define VCN_BASE_CTX_5F5                 0x5f5u
#define VCN_BASE_STREAM                  0x607u
#define VCN_BASE_MOTION_609              0x609u
#define VCN_BASE_RECON_60B               0x60bu
#define VCN_BASE_REF_60D                 0x60du
#define VCN_BASE_SOURCE_CHROMA           0x60fu
#define VCN_BASE_TABLES                  0x611u    /* scaling lists, probabilities; luma of the encoder's source */
#define VCN_BASE_MOTION_613              0x613u
#define VCN_BASE_BITSTREAM               0x625u
#define VCN_BASE_REF_62B                 0x62bu
#define VCN_BASE_RECON_635               0x635u
#define VCN_BASE_REF_637                 0x637u
#define VCN_BASE_REF_639                 0x639u
#define VCN_BASE_REF_63B                 0x63bu
#define VCN_BASE_REF_63D                 0x63du

/* Events. */
#define VCN_EVENT_ENABLE                 0x5a1u
#define EVENT_SLICE_DONE                 BIT(24)
#define VCN_EVENT_STATUS                 0x5a2u
#define VCN_EVENT_ACK                    0x5a3u

/* Line buffers, more below. */
#define VCN_TILE_INDEX                   0x336u
#define VCN_TILE_DATA                    0x337u
#define VCN_BUFFER_INDEX                 0x33cu    /* see VCN_BUFFER_* */
#define VCN_BUFFER_DATA                  0x33du
#define VCN_BUFFER_CTRL                  0x33fu

/* Which buffer belongs to which unit (?). */
#define VCN_BUFFER_MAP_423               0x423u
#define VCN_BUFFER_MAP_443               0x443u
#define VCN_BUFFER_MAP_489               0x489u
#define VCN_BUFFER_MAP_48A               0x48au
#define VCN_BUFFER_MAP_48B               0x48bu
#define VCN_BUFFER_MAP_494               0x494u
#define VCN_BUFFER_MAP_495               0x495u
#define VCN_BUFFER_MAP_49B               0x49bu
#define VCN_BUFFER_MAP_4B1               0x4b1u
#define VCN_BUFFER_MAP_4C7               0x4c7u
#define VCN_BUFFER_MAP_4FA               0x4fau
#define VCN_BUFFER_MAP_50E               0x50eu
#define VCN_BUFFER_MAP_50F               0x50fu
#define VCN_BUFFER_MAP_52C               0x52cu
#define VCN_BUFFER_MAP_52D               0x52du
#define VCN_BUFFER_MAP_6CF               0x6cfu
#define VCN_BUFFER_MAP_6D0               0x6d0u
#define VCN_BUFFER_MAP_703               0x703u
#define VCN_BUFFER_MAP_704               0x704u
#define VCN_BUFFER_MAP_705               0x705u

/* Reader and parser. */
#define VCN_READER_POSITION              0x28au
#define VCN_READER_SIZE                  0x28cu
#define VCN_READER_START_CODE            0x28eu
#define VCN_PARSER_EVENT                 0x401u
#define VCN_PARSER_CTRL                  0x402u
#define VCN_PARSER_STATUS                0x403u
#define VCN_READER_CTRL                  0x405u
#define VCN_READER_STATUS                0x406u
#define READER_READY                     0x3fc00000u
#define VCN_PARSER_DONE                  0x407u
#define VCN_PARSER_PENDING               0x409u
#define VCN_H264_PICTURE                 0x40cu    /* width in blocks << 8, CABAC */
#define VCN_H264_SLICE                   0x40du
#define VCN_READER_RESET                 0x41au
#define VCN_PARSER_SIZE                  0x41du
#define VCN_HEVC_SPS                     0x41eu
#define VCN_HEVC_BLOCK_SIZES             0x41fu
#define VCN_HEVC_PPS                     0x420u
#define VCN_HEVC_SLICE                   0x421u
#define VCN_HEVC_SLICE_QP                0x422u
#define VCN_PARSER_RESET                 0x424u
#define VCN_H264_PPS                     0x429u
#define VCN_H264_SLICE_QP                0x42au
#define VCN_H264_DEBLOCK                 0x42bu
#define VCN_H264_HEIGHT                  0x42fu
#define VCN_PARSER_POSITION              0x430u
#define VCN_VP9_FRAME                    0x440u
#define VCN_VP9_QUANT                    0x441u

/* Residual data and intra prediction. */
#define VCN_RESIDUAL_EVENT               0x481u
#define VCN_RESIDUAL_CTRL                0x482u
#define VCN_RESIDUAL_STATUS              0x483u
#define VCN_RESIDUAL_PITCH               0x484u
#define VCN_RESIDUAL_FORMAT              0x485u
#define VCN_RESIDUAL_SIZE                0x486u
#define VCN_INTRA_MODE                   0x487u
#define VCN_RESIDUAL_SLICE               0x488u
#define VCN_SCALING_DC0                  0x48cu
#define VCN_SCALING_DC1                  0x48fu

/* Prediction from other pictures. */
#define VCN_INTER_EVENT                  0x4c1u
#define VCN_INTER_CTRL                   0x4c2u
#define VCN_INTER_STATUS                 0x4c3u
#define VCN_REF_SIZE_INDEX               0x4c4u
#define VCN_REF_SIZE_DATA                0x4c5u
#define VCN_INTER_PITCH                  0x4c6u
#define VCN_INTER_SIZE                   0x4c8u
#define VCN_INTER_LISTS                  0x4c9u
#define VCN_INTER_MODE                   0x4cau
#define VCN_INTER_BLOCKS                 0x4cbu
#define VCN_REF_TABLE                    0x4cdu
#define REF_TABLE_WEIGHTS                0x41u
#define REF_TABLE_POCS                   0x43u
#define REF_TABLE_OFFSETS                0x45u
#define VCN_REF_TABLE_INDEX              0x4ceu
#define VCN_REF_TABLE_DATA               0x4cfu
#define VCN_CUR_POC0                     0x4d0u    /* of the frame or the top field */
#define VCN_CUR_POC1                     0x4d1u    /* of the bottom field */
#define VCN_COL_POC0                     0x4d2u    /* of the picture that lends its motion */
#define VCN_COL_POC1                     0x4d3u
#define VCN_COL_KIND                     0x4d4u
#define VCN_REF_LIST0                    0x4d5u
#define VCN_REF_LIST1                    0x4e5u

/* Motion vectors. */
#define VCN_MV_EVENT                     0x501u
#define VCN_MV_CTRL                      0x502u
#define VCN_MV_STATUS                    0x503u
#define VCN_MV_COL_BLOCK                 0x507u
#define VCN_MV_POSITION                  0x508u
#define VCN_MV_SLICE_START               0x510u
#define VCN_MV_TILES                     0x511u
#define VCN_MV_SIZE                      0x513u
#define VCN_MV_COL_SOURCE                0x514u
#define VCN_MV_BLOCKS                    0x527u
#define VCN_MV_VP9_FRAME                 0x52eu

/* Deblocking and output. */
#define VCN_DEBLOCK_EVENT                0x541u
#define VCN_DEBLOCK_CTRL                 0x542u
#define VCN_DEBLOCK_STATUS               0x543u
#define VCN_DEBLOCK_SIZE                 0x545u
#define VCN_DEBLOCK_BLOCKS               0x549u
#define VCN_DEBLOCK_SLICE                0x54au
#define VCN_DEBLOCK_PUT                  0x54cu    /* an empty block */
#define VCN_HEVC_DEBLOCK                 0x550u
#define VCN_FILTER_START                 0x551u
#define VCN_DEBLOCK_MODE                 0x554u
#define VCN_DEBLOCK_RESTART              0x558u
#define VCN_H264_ENC_DEBLOCK             0x55au
#define VCN_VP9_FILTER_LEVELS            0x55cu    /* and the 11 after it */

/* H.264 encoder. */
#define VCN_H264_ENC_START               0x180u
#define VCN_H264_ENC_BLOCK_QP            0x181u
#define VCN_H264_ENC_SLICE_QP            0x183u
#define VCN_H264_ENC_WIDTH               0x185u
#define VCN_H264_ENC_REFRESH             0x186u
#define VCN_H264_ENC_STATUS              0x187u
#define VCN_H264_ENC_WAIT                0x188u    /* busy bits this block has to wait for */
#define VCN_H264_ENC_FETCH               0x189u
#define VCN_H264_ENC_BLOCKS              0x196u
#define VCN_FETCH                        0x3bbu
#define VCN_ENC_FLUSH                    0x4a7u

/* Encoder: rate and cost. */
#define VCN_ENC_SLICE_QP                 0x190u
#define VCN_ACTIVITY_QP                  0x198u    /* signed, from bit 22 */
#define VCN_ACTIVITY_CTRL                0x19du
#define VCN_ACTIVITY_RULE                0x19eu
#define VCN_ACTIVITY_SIZE                0x19fu
#define VCN_WEIGHT_INDEX                 0x1a4u
#define VCN_WEIGHT_DATA                  0x1a5u

/* Encoder: motion search. */
#define VCN_SEARCH_LIMIT_INDEX           0x4feu
#define VCN_SEARCH_LIMIT_DATA            0x4ffu
#define VCN_SEARCH_START                 0x680u
#define VCN_SEARCH_BLOCK                 0x681u
#define VCN_SEARCH_RANGE                 0x682u
#define VCN_SEARCH_SKIP                  0x683u
#define VCN_SEARCH_NEIGHBORS             0x685u
#define VCN_SEARCH_SIZE                  0x688u
#define VCN_SEARCH_DEPTH_689             0x689u
#define VCN_SEARCH_DEPTH_68A             0x68au
#define VCN_SEARCH_DEPTH_68B             0x68bu
#define VCN_SEARCH_MERGE                 0x692u
#define VCN_SEARCH_SHAPES                0x695u
#define VCN_SEARCH_CTRL                  0x696u
#define VCN_SEARCH_TABLE_INDEX           0x69du
#define VCN_SEARCH_TABLE_DATA            0x69eu

/* Encoder: prediction and choice of modes. */
#define VCN_MODES_START                  0x490u
#define VCN_MODES_BLOCK                  0x491u
#define VCN_MODES_WEIGHT_49D             0x49du
#define VCN_MODES_NEIGHBORS              0x49fu
#define VCN_MODES_WEIGHT_4B7             0x4b7u
#define VCN_MODES_WEIGHT_4B8             0x4b8u
#define VCN_PREDICTION_START             0x4fbu
#define VCN_PREDICTION_BLOCK             0x4fcu

/* Encoder: bits. */
#define VCN_STREAM_LIMIT                 0x2c0u
#define VCN_STREAM_POSITION              0x2d2u
#define VCN_WRITER_CMD                   0x6c0u
#define WRITER_PUSH                      1u
#define WRITER_CLOSE                     2u
#define WRITER_FILL                      5u
#define VCN_WRITER_MODE                  0x6c1u
#define VCN_WRITER_BITS                  0x6c2u
#define VCN_WRITER_DATA                  0x6c3u
#define VCN_WRITER_TOTAL                 0x6c5u    /* bits so far */
#define VCN_WRITER_SIZE                  0x6c7u
#define VCN_HEVC_ENC_SPS                 0x6c8u
#define VCN_HEVC_ENC_PPS                 0x6cau
#define VCN_ENC_SLICE_TYPE               0x6cbu
#define VCN_BITS_SLICE_QP                0x6ccu
#define VCN_BITS_START                   0x6cdu
#define VCN_BITS_BLOCK                   0x6ceu
#define VCN_ENTROPY_CTRL                 0x6d1u
#define VCN_SAO_STATE_OUT                0x6d3u
#define VCN_WRITER_STATUS                0x6d7u
#define VCN_OUTPUT_START                 0x700u
#define VCN_OUTPUT_BLOCK                 0x701u
#define VCN_OUTPUT_MODE                  0x706u
#define VCN_OUTPUT_SIZE                  0x707u
#define VCN_SAO_STATE_IN                 0x709u

/* Encoder: RGB input ("EFC" in the clock and busy bits). */
#define VCN_EFC_BLOCK_SIZE             0x399u
#define VCN_EFC_CTRL                   0x780u
#define VCN_EFC_BUSY                   0x781u
#define VCN_EFC_FILTER(n)              (0x78au + (n))
#define VCN_EFC_UNITS                  0x794u
#define VCN_EFC_ROUND_798              0x798u
#define VCN_EFC_INDEX                  0x79cu
#define VCN_EFC_DATA                   0x79du
#define VCN_EFC_ROUND_7A0              0x7a0u
#define VCN_EFC_POSITION(n)            (0x7a4u + (n))
#define VCN_EFC_MATRIX(n)              (0x7a9u + (n))
#define VCN_EFC_INPUT_MASK(n)          (0x7afu + (n))
#define VCN_EFC_RANGE(n)               (0x7b6u + (n))
#define VCN_EFC_CURVE(n)               (0x7bcu + (n))

/*
 * Line buffers.  The units share memory inside the engine, and each buffer has
 * a register for its start and one for its size.  Four groups have registers of
 * their own, the others are behind VCN_BUFFER_INDEX.
 */
#define VCN_LINE_A(n)                    (0x2e4u + (n))
#define VCN_LINE_A_SIZE(n)               (0x2f4u + (n))
#define VCN_LINE_B(n)                    (0x304u + (n))
#define VCN_LINE_B_SIZE(n)               (0x310u + (n))
#define VCN_LINE_C(n)                    (0x31cu + (n))
#define VCN_LINE_C_SIZE(n)               (0x324u + (n))
#define VCN_LINE_D(n)                    (0x32cu + (n))
#define VCN_LINE_D_SIZE(n)               (0x330u + (n))
/* Numbers for VCN_BUFFER_INDEX. */
#define VCN_BUFFER_CREDITS(n)            (n)     /* (?) */
#define VCN_LINE_E(n)                    (0x10u + (n))
#define VCN_LINE_E_SIZE(n)               (0x18u + (n))
#define VCN_LINE_F(n)                    (0x20u + (n))
#define VCN_LINE_F_SIZE(n)               (0x2cu + (n))
#define VCN_LINE_G(n)                    (0x38u + (n))
#define VCN_LINE_G_SIZE(n)               (0x40u + (n))
#define VCN_LINE_H(n)                    (0x48u + (n))
#define VCN_LINE_H_SIZE(n)               (0x4cu + (n))
#define VCN_LINE_I(n)                    (0x50u + (n))
#define VCN_LINE_I_SIZE(n)               (0x58u + (n))

/* Numbers for VCN_SURFACE_INDEX. */
#define VCN_SURFACE_ADDR_CONFIG4         4u
#define VCN_SURFACE_SAMPLE_FORMAT        7u
#define VCN_SURFACE_ADDR_CONFIG14        14u
#define VCN_SURFACE_ENC_PADDING          0x15u
#define VCN_SURFACE_ENC_SIZE             0x16u
#define VCN_SURFACE_INPUT_ORDER          0x18u
#define VCN_SURFACE_EFC_UNITS            0x22u
#define VCN_SURFACE_HEIGHT               0x2du
#define VCN_SURFACE_WIDTH                0x2eu
#define VCN_SURFACE_UNKNOWN(n)           (n)

/*
 * Numbers for UVD_CTX_INDEX, "ix" as in the kernel.  Each memory client can only
 * reach blocks of 256 bytes in a range of its own.
 */
#define ixUVD_LMI_VMID_INTERNAL          0x99u
#define ixUVD_LMI_VMID_INTERNAL2         0x9au
#define ixUVD_LMI_VMID_INTERNAL3         0x162u
#define ixVCN_ENC_VMID                   0x1b0u
#define ixVCN_LMI_IDLE                   0xa5u
#define LMI_ALL_IDLE                     0x4cf0000u
#define ixVCN_RANGE(n)                   (0x120u + 2u * (n))     /* first block, last block */
#define ixVCN_RANGE_HIGH(n)              (0x1eu + (n))           /* bits 40 to 55 of both, in another order */
#define ixVCN_RANGE_ENABLE               0x15cu
#define ixVCN_UNKNOWN(n)                 (n)

/* Written with the same values each time.  What they do is unknown. */
#define VCN_UNKNOWN_182                  0x182u
#define VCN_UNKNOWN_184                  0x184u
#define VCN_UNKNOWN_194                  0x194u
#define VCN_UNKNOWN_195                  0x195u
#define VCN_UNKNOWN_197                  0x197u
#define VCN_UNKNOWN_199                  0x199u
#define VCN_UNKNOWN_19B                  0x19bu
#define VCN_UNKNOWN_1A0                  0x1a0u
#define VCN_UNKNOWN_1A1                  0x1a1u
#define VCN_UNKNOWN_218                  0x218u
#define VCN_UNKNOWN_21A                  0x21au
#define VCN_UNKNOWN_21D                  0x21du
#define VCN_UNKNOWN_21E                  0x21eu
#define VCN_UNKNOWN_28F                  0x28fu
#define VCN_UNKNOWN_2B4                  0x2b4u
#define VCN_UNKNOWN_2C7                  0x2c7u
#define VCN_UNKNOWN_2CE                  0x2ceu
#define VCN_UNKNOWN_2CF                  0x2cfu
#define VCN_UNKNOWN_2D0                  0x2d0u
#define VCN_UNKNOWN_2D1                  0x2d1u
#define VCN_UNKNOWN_2DF                  0x2dfu
#define VCN_UNKNOWN_2E2                  0x2e2u
#define VCN_UNKNOWN_338                  0x338u
#define VCN_UNKNOWN_339                  0x339u
#define VCN_UNKNOWN_33A                  0x33au
#define VCN_UNKNOWN_343                  0x343u
#define VCN_UNKNOWN_350                  0x350u
#define VCN_UNKNOWN_356                  0x356u
#define VCN_UNKNOWN_357                  0x357u
#define VCN_UNKNOWN_35C                  0x35cu
#define VCN_UNKNOWN_35D                  0x35du
#define VCN_UNKNOWN_382                  0x382u
#define VCN_UNKNOWN_383                  0x383u
#define VCN_UNKNOWN_38B                  0x38bu
#define VCN_UNKNOWN_39A                  0x39au
#define VCN_UNKNOWN_3B0                  0x3b0u
#define VCN_UNKNOWN_3BA                  0x3bau
#define VCN_UNKNOWN_3BC                  0x3bcu
#define VCN_UNKNOWN_400                  0x400u
#define VCN_UNKNOWN_40B                  0x40bu
#define VCN_UNKNOWN_433                  0x433u
#define VCN_UNKNOWN_435                  0x435u
#define VCN_UNKNOWN_49C                  0x49cu
#define VCN_UNKNOWN_4A3                  0x4a3u
#define VCN_UNKNOWN_4A8                  0x4a8u
#define VCN_UNKNOWN_4AA                  0x4aau
#define VCN_UNKNOWN_4F6                  0x4f6u
#define VCN_UNKNOWN_4F8                  0x4f8u
#define VCN_UNKNOWN_4F9                  0x4f9u
#define VCN_UNKNOWN_506                  0x506u
#define VCN_UNKNOWN_512                  0x512u
#define VCN_UNKNOWN_51C                  0x51cu
#define VCN_UNKNOWN_531                  0x531u
#define VCN_UNKNOWN_54E                  0x54eu
#define VCN_UNKNOWN_54F                  0x54fu
#define VCN_UNKNOWN_552                  0x552u
#define VCN_UNKNOWN_569                  0x569u
#define VCN_UNKNOWN_587                  0x587u
#define VCN_UNKNOWN_589                  0x589u
#define VCN_UNKNOWN_5A8                  0x5a8u
#define VCN_UNKNOWN_5A9                  0x5a9u
#define VCN_UNKNOWN_5EC                  0x5ecu
#define VCN_UNKNOWN_5ED                  0x5edu
#define VCN_UNKNOWN_686                  0x686u
#define VCN_UNKNOWN_687                  0x687u
#define VCN_UNKNOWN_68C                  0x68cu
#define VCN_UNKNOWN_68D                  0x68du
#define VCN_UNKNOWN_68F                  0x68fu
#define VCN_UNKNOWN_691                  0x691u
#define VCN_UNKNOWN_693                  0x693u
#define VCN_UNKNOWN_694                  0x694u
#define VCN_UNKNOWN_697                  0x697u
#define VCN_UNKNOWN_6C6                  0x6c6u
#define VCN_UNKNOWN_6C9                  0x6c9u
#define VCN_UNKNOWN_6D2                  0x6d2u
#define VCN_UNKNOWN_6D8                  0x6d8u
#define VCN_UNKNOWN_708                  0x708u
#define VCN_UNKNOWN_70A                  0x70au
#define VCN_UNKNOWN_796                  0x796u
#define VCN_UNKNOWN_7A3                  0x7a3u
#define VCN_UNKNOWN_973                  0x973u
#define VCN_UNKNOWN_974                  0x974u
#define VCN_UNKNOWN_9E8                  0x9e8u
#define VCN_UNKNOWN_9E9                  0x9e9u
#define VCN_UNKNOWN_9EA                  0x9eau
#define VCN_UNKNOWN_9EB                  0x9ebu
#define VCN_UNKNOWN_9EC                  0x9ecu
#define VCN_UNKNOWN_9ED                  0x9edu
#define VCN_UNKNOWN_9EE                  0x9eeu

#endif
