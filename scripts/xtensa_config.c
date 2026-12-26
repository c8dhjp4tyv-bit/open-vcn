// SPDX-License-Identifier: GPL-2.0-only
/*
 * Configuration plugin for the Xtensa compiler, assembler and linker (see
 * xtensa-dynconfig.h in GCC): the processor of the VCN.  It is the default
 * configuration, but little-endian.  The tools load it when XTENSA_GNU_CONFIG
 * has its name.  A compiler that was built for this processor does not need it.
 */
int plugin_is_GPL_compatible;

#define NAME(entry, value)  "__" #entry "=" #value,
#define VALUE(entry, value) value,

#define CONFIG_V1(X) \
    X(XCHAL_HAVE_BE, 0) \
    X(XCHAL_HAVE_DENSITY, 1) \
    X(XCHAL_HAVE_CONST16, 0) \
    X(XCHAL_HAVE_ABS, 1) \
    X(XCHAL_HAVE_ADDX, 1) \
    X(XCHAL_HAVE_L32R, 1) \
    X(XSHAL_USE_ABSOLUTE_LITERALS, 0) \
    X(XSHAL_HAVE_TEXT_SECTION_LITERALS, 1) \
    X(XCHAL_HAVE_MAC16, 0) \
    X(XCHAL_HAVE_MUL16, 1) \
    X(XCHAL_HAVE_MUL32, 1) \
    X(XCHAL_HAVE_MUL32_HIGH, 0) \
    X(XCHAL_HAVE_DIV32, 1) \
    X(XCHAL_HAVE_NSA, 1) \
    X(XCHAL_HAVE_MINMAX, 1) \
    X(XCHAL_HAVE_SEXT, 1) \
    X(XCHAL_HAVE_LOOPS, 1) \
    X(XCHAL_HAVE_THREADPTR, 1) \
    X(XCHAL_HAVE_RELEASE_SYNC, 1) \
    X(XCHAL_HAVE_S32C1I, 1) \
    X(XCHAL_HAVE_BOOLEANS, 0) \
    X(XCHAL_HAVE_FP, 0) \
    X(XCHAL_HAVE_FP_DIV, 0) \
    X(XCHAL_HAVE_FP_RECIP, 0) \
    X(XCHAL_HAVE_FP_SQRT, 0) \
    X(XCHAL_HAVE_FP_RSQRT, 0) \
    X(XCHAL_HAVE_FP_POSTINC, 0) \
    X(XCHAL_HAVE_DFP, 0) \
    X(XCHAL_HAVE_DFP_DIV, 0) \
    X(XCHAL_HAVE_DFP_RECIP, 0) \
    X(XCHAL_HAVE_DFP_SQRT, 0) \
    X(XCHAL_HAVE_DFP_RSQRT, 0) \
    X(XCHAL_HAVE_WINDOWED, 1) \
    X(XCHAL_NUM_AREGS, 32) \
    X(XCHAL_HAVE_WIDE_BRANCHES, 0) \
    X(XCHAL_HAVE_PREDICTED_BRANCHES, 0) \
    X(XCHAL_ICACHE_SIZE, 16384) \
    X(XCHAL_DCACHE_SIZE, 16384) \
    X(XCHAL_ICACHE_LINESIZE, 32) \
    X(XCHAL_DCACHE_LINESIZE, 32) \
    X(XCHAL_ICACHE_LINEWIDTH, 5) \
    X(XCHAL_DCACHE_LINEWIDTH, 5) \
    X(XCHAL_DCACHE_IS_WRITEBACK, 1) \
    X(XCHAL_HAVE_MMU, 1) \
    X(XCHAL_MMU_MIN_PTE_PAGE_SIZE, 12) \
    X(XCHAL_HAVE_DEBUG, 1) \
    X(XCHAL_NUM_IBREAK, 2) \
    X(XCHAL_NUM_DBREAK, 2) \
    X(XCHAL_DEBUGLEVEL, 6) \
    X(XCHAL_MAX_INSTRUCTION_SIZE, 3) \
    X(XCHAL_INST_FETCH_WIDTH, 4) \
    X(XSHAL_ABI, 0) \
    X(XTHAL_ABI_WINDOWED, 0) \
    X(XTHAL_ABI_CALL0, 1)

#define CONFIG_V2(X) \
    X(XCHAL_M_STAGE, 0) \
    X(XTENSA_MARCH_LATEST, 0) \
    X(XTENSA_MARCH_EARLIEST, 0)

#define CONFIG_V3(X) \
    X(XCHAL_HAVE_CLAMPS, 0) \
    X(XCHAL_HAVE_DEPBITS, 0) \
    X(XCHAL_HAVE_EXCLUSIVE, 0) \
    X(XCHAL_HAVE_XEA3, 0)

#define CONFIG_V4(X) \
    X(XCHAL_DATA_WIDTH, 16) \
    X(XCHAL_UNALIGNED_LOAD_EXCEPTION, 1) \
    X(XCHAL_UNALIGNED_STORE_EXCEPTION, 1) \
    X(XCHAL_UNALIGNED_LOAD_HW, 0) \
    X(XCHAL_UNALIGNED_STORE_HW, 0)

const int xtensa_config_v1[] = { CONFIG_V1(VALUE) };
const int xtensa_config_v2[] = { CONFIG_V2(VALUE) };
const int xtensa_config_v3[] = { CONFIG_V3(VALUE) };
const int xtensa_config_v4[] = { CONFIG_V4(VALUE) };
const char *const xtensa_config_strings[] = {
    CONFIG_V1(NAME) CONFIG_V2(NAME) CONFIG_V3(NAME) CONFIG_V4(NAME) 0
};
