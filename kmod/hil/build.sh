#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Build the idle firmware and vcn_hil.ko.
set -e
cd "$(dirname "$0")"
O=${KERNEL_OUT:?set KERNEL_OUT to the build directory of the running kernel}
K=$(readlink "$O/source")
mkdir -p ../../build/idle; FW_OUT="$PWD/idle_fw.bin" FW_SOURCES=idle.c python3 ../../scripts/build_fw.py >/dev/null 2>&1
python3 - <<'P'
d=open('idle_fw.bin','rb').read()
open('fw_blob.h','w').write('static const unsigned int vcn_test_fw_len = %d;\nstatic const unsigned char vcn_test_fw[] __aligned(8) = {\n%s\n};\n'%(len(d),','.join(map(str,d))))
P
PATH=${CLANG_BIN:+$CLANG_BIN:}$PATH make -s -C "$K" O="$O" M="$PWD" LLVM=1 ARCH=x86_64 modules
