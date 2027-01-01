#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Build a test module for the kernel that runs on the console.
#   hil    hil/vcn_hil.ko, for run_jobs and run_enc.  It carries a firmware that only waits.
#   swap   vcn_swap.ko, which carries out/open_vcn.bin
# usage: KERNEL_OUT=<kernel build directory> [CLANG_BIN=<directory>] build.sh [hil|swap]
set -e
cd "$(dirname "$0")/.."
: "${KERNEL_OUT:?set KERNEL_OUT to the build directory of the running kernel}"

case ${1:-hil} in
hil)
    dir=kmod/hil fw=build/idle.bin
    FW_OUT=$fw FW_BUILD=build/idle FW_SOURCES=idle.c python3 scripts/build_fw.py
    ;;
swap)
    dir=kmod fw=out/open_vcn.bin
    ;;
*)
    echo "usage: $0 [hil|swap]" >&2
    exit 2
    ;;
esac

{
    echo "static const unsigned int vcn_test_fw_len = $(wc -c < $fw);"
    echo "static const unsigned char vcn_test_fw[] __aligned(8) = {"
    od -An -v -tu1 $fw | sed 's/\([0-9]\+\)/\1,/g'
    echo "};"
} > $dir/fw_blob.h

PATH=${CLANG_BIN:+$CLANG_BIN:}$PATH
make -s -C "$(readlink "$KERNEL_OUT/source")" O="$KERNEL_OUT" M="$PWD/$dir" \
    LLVM=1 ARCH=x86_64 modules
