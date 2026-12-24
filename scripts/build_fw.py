#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compile src/xtensa and pack it as a firmware file.

The free Xtensa compiler is big-endian and the VCPU is little-endian.  The
instructions are encoded the same, so only data and a few operands change.

Other build systems set these in the environment:
  XTENSA_BIN  directory of the compiler
  FW_SRC      directory of the sources
  FW_BUILD    directory for temporary files
  FW_OUT      firmware file to write
  VCNTOOL     vcntool that is already built
"""
import os
import re
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# Directory of the xtensa-linux-gnu tools; empty means PATH.
TOOLCHAIN = os.environ.get("XTENSA_BIN", "")
AS = os.path.join(TOOLCHAIN, "xtensa-linux-gnu-as")
CC = os.path.join(TOOLCHAIN, "xtensa-linux-gnu-gcc")
LD = os.path.join(TOOLCHAIN, "xtensa-linux-gnu-ld")
OBJCOPY = os.path.join(TOOLCHAIN, "xtensa-linux-gnu-objcopy")
READELF = os.path.join(TOOLCHAIN, "xtensa-linux-gnu-readelf")

BASE = 0x60000000
SWAP_SECTIONS = (".literal", ".rodata", ".data", ".sdata")


def run(cmd):
    print("+", " ".join(cmd))
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)


def fix_byte_order(path):
    """Adapt compiler output to the little-endian VCPU.

    A big-endian Xtensa counts bbci/bbsi bits from the top, so the
    compiler emits 31 - n.  The VCPU counts from the bottom.

    The compiler may load only the low half or byte of a word it saved on the
    stack.  That part is at the other end of the word on the VCPU.  All local
    variables are words, so every such load can be corrected.

    Forms that cannot be fixed here stop the build.
    """
    out = []
    with open(path) as f:
        for line in f:
            if re.match(r"\s*(bbc|bbs|bbci\.l|bbsi\.l|bf|bt)\s", line):
                sys.exit("error: byte-order dependent instruction: " + line.strip())
            m = re.match(r"(\s*bb[cs]i\s+a\d+,\s*)(\d+)(,.*)$", line, re.S)
            if m:
                line = f"{m[1]}{31 - int(m[2])}{m[3]}"
            elif re.match(r"\s*bb[cs]", line):
                sys.exit("error: unknown bit branch: " + line.strip())
            m = re.match(r"(\s*(l8ui|l16ui|l16si)\s+a\d+,\s*sp,\s*)(\d+)(.*)$", line, re.S)
            if m:
                line = f"{m[1]}{int(m[3]) ^ (3 if m[2] == 'l8ui' else 2)}{m[4]}"
            elif re.match(r"\s*(l16ui|l16si|s16i)\s", line) or re.match(r"\s*s8i\s+a\d+,\s*sp,", line):
                sys.exit("error: sub-word access of unknown order: " + line.strip())
            m = re.match(r"\s*(l8ui|s8i)\s+a\d+,\s*(\w+),\s*(\d+)", line)
            if m and m[2] not in ("sp", "a1") and int(m[3]):
                sys.exit("error: byte inside a word: " + line.strip())
            if re.match(r"\s*\.(byte|short|2byte|half|hword|ascii|asciz|string)\b", line):
                sys.exit("error: data smaller than a word: " + line.strip())
            out.append(line)
    with open(path, "w") as f:
        f.writelines(out)


def sections(elf):
    """-> [(name, type, address, file offset, size)]"""
    out = subprocess.check_output([READELF, "-S", "-W", elf], text=True)
    found = re.findall(r"\]\s+(\.\S+)\s+(\S+)\s+([0-9a-f]+)\s+([0-9a-f]+)\s+([0-9a-f]+)", out)
    return [(n, t, int(a, 16), int(o, 16), int(s, 16)) for n, t, a, o, s in found]


def main():
    build = os.path.join(ROOT, "build", "idle") if os.environ.get("FW_SOURCES") else os.path.join(ROOT, "build")
    build = os.environ.get("FW_BUILD", build)
    os.makedirs(build, exist_ok=True)
    elf = os.path.join(build, "fw.elf")
    code = os.path.join(build, "fw_code.bin")
    payload = os.path.join(build, "payload.bin")
    out = os.environ.get("FW_OUT", os.path.join(ROOT, "out", "open_vcn.bin"))
    src = os.environ.get("FW_SRC", os.path.join(ROOT, "src", "xtensa"))

    objs = [os.path.join(build, "start.o")]
    run([CC, "-mabi=call0", "-c", os.path.join(src, "start.S"), "-o", objs[0]])
    for name in os.environ.get("FW_SOURCES", "main.c engine.c h264.c hevc.c vp9.c encode.c enc_engine.c enc_color.c h264_enc.c hevc_enc.c").split():
        base = os.path.join(build, name[:-2])
        # No jump tables, merged stores or sub-word tables: wrong byte order.
        run([CC, "-Os", "-Wall", "-ffreestanding", "-fno-builtin", "-fno-stack-protector", "-nostdlib",
             "-mabi=call0", "-fno-jump-tables", "-fno-tree-switch-conversion", "-fno-store-merging",
             "-S", os.path.join(src, name), "-o", base + ".s"])
        fix_byte_order(base + ".s")
        run([CC, "-mabi=call0", "-c", base + ".s", "-o", base + ".o"])
        objs.append(base + ".o")
    run([LD, "--no-warn-execstack", "--no-warn-rwx-segments", "-T", os.path.join(src, "link.ld"), "-o", elf, *objs])

    secs = sections(elf)
    end = max(addr + size for _, _, addr, _, size in secs if addr >= BASE)
    image = bytearray(end - BASE)
    with open(elf, "rb") as f:
        elf_data = f.read()
    ro = [s for s in secs if s[0] == ".rodata"]
    if ro and (ro[0][4] % 4 or ro[0][2] % 4):
        sys.exit("error: .rodata holds sub-word data; byte order would be wrong")
    for name, stype, addr, off, size in secs:
        if stype == "NOBITS" or size == 0 or addr < BASE:
            continue
        data = bytearray(elf_data[off:off + size])
        if name in SWAP_SECTIONS or name.startswith(".literal"):
            for i in range(0, len(data) - 3, 4):
                data[i:i + 4] = data[i:i + 4][::-1]
        start = addr - BASE
        image[start:start + len(data)] = data

    with open(code, "wb") as f:
        f.write(image)

    header = bytearray(0x100)
    ident = b"OPEN VCN FW\r\n"
    header[:len(ident)] = ident
    struct.pack_into("<I", header, 0x10, 2)
    struct.pack_into("<I", header, 0x14, 0)
    struct.pack_into("<I", header, 0x30, 1)

    with open(payload, "wb") as f:
        f.write(header)
        f.write(image)

    vcntool = os.environ.get("VCNTOOL")
    if not vcntool:
        vcntool = os.path.join(ROOT, "build", "vcntool")
        if not os.path.exists(vcntool):
            run(["make", "-C", ROOT, "build/vcntool"])
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    run([vcntool, "pack", payload, out])
    print(f"payload: {len(header) + len(image)} bytes, code: {len(image)} bytes")


if __name__ == "__main__":
    sys.exit(main())
