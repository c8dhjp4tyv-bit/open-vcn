#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compile src/xtensa and pack it as a firmware file.

The processor is little-endian.  A toolchain that was built for it needs nothing
special.  The one of a Linux distribution is big-endian: its compiler gets a
configuration plugin (xtensa_config.c), and the words that the assembler writes
are swapped here.  The instructions are the same.  Both give the same file.

Other build systems set these in the environment:
  XTENSA_BIN  directory of the compiler
  FW_SRC      directory of the sources
  FW_BUILD    directory for temporary files
  FW_OUT      firmware file to write
  VCNTOOL     vcntool that is already built
"""
import os
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# Directory of the xtensa-linux-gnu tools; empty means PATH.
TOOLCHAIN = os.environ.get("XTENSA_BIN", "")
CC = os.path.join(TOOLCHAIN, "xtensa-linux-gnu-gcc")
LD = os.path.join(TOOLCHAIN, "xtensa-linux-gnu-ld")

BASE = 0x60000000
# Jump tables are words in the middle of the code, which read_image() could not find.
CFLAGS = ["-Os", "-Wall", "-ffreestanding", "-fno-builtin", "-fno-stack-protector", "-nostdlib", "-mabi=call0",
          "-fno-jump-tables"]
SMALL_DATA = (".byte", ".short", ".2byte", ".half", ".hword", ".ascii", ".string")


def run(cmd, **env):
    print("+", " ".join(cmd))
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, env={**os.environ, **env})


def is_little_endian():
    macros = subprocess.check_output([CC, "-dM", "-E", "-x", "c", os.devnull], text=True)
    return "#define __XTENSA_EL__" in macros


def build_plugin(build):
    """Tell a big-endian compiler about the processor."""
    plugin = os.path.join(os.path.abspath(build), "xtensa_config.so")
    source = os.path.join(os.path.dirname(os.path.abspath(__file__)), "xtensa_config.c")
    run([os.environ.get("HOSTCC", "gcc"), "-shared", "-fPIC", "-o", plugin, source])
    return plugin


def compile_file(source, obj, plugin):
    if not plugin:
        run([CC, *CFLAGS, "-c", source, "-o", obj])
        return
    asm = obj[:-2] + ".s"
    run([CC, *CFLAGS, "-S", source, "-o", asm], XTENSA_GNU_CONFIG=plugin)
    with open(asm) as f:
        for line in f:
            if line.split()[:1] and line.split()[0] in SMALL_DATA:
                sys.exit("error: data smaller than a word: " + line.strip())
    run([CC, "-mabi=call0", "-c", asm, "-o", obj])


def read_image(path):
    """Memory from BASE on, from the sections of the ELF file."""
    with open(path, "rb") as f:
        elf = f.read()
    order = "<" if elf[5] == 1 else ">"
    shoff, = struct.unpack_from(order + "I", elf, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from(order + "3H", elf, 0x2e)
    headers = [struct.unpack_from(order + "6I", elf, shoff + i * shentsize) for i in range(shnum)]
    names = headers[shstrndx][4]
    image = bytearray()
    for name, kind, _, addr, off, size in headers:
        name = elf[names + name:elf.index(b"\0", names + name)].decode()
        if kind != 1 or addr < BASE:            # SHT_PROGBITS
            continue
        data = elf[off:off + size]
        if order == ">" and name.startswith((".literal", ".rodata", ".data")):
            if size % 4:
                sys.exit("error: " + name + " is not made of words")
            data = struct.pack(f"<{size // 4}I", *struct.unpack(f">{size // 4}I", data))
        start = addr - BASE
        image.extend(bytes(max(0, start + size - len(image))))
        image[start:start + size] = data
    return image


def main():
    build = os.path.join(ROOT, "build", "idle") if os.environ.get("FW_SOURCES") else os.path.join(ROOT, "build")
    build = os.environ.get("FW_BUILD", build)
    os.makedirs(build, exist_ok=True)
    elf = os.path.join(build, "fw.elf")
    code = os.path.join(build, "fw_code.bin")
    payload = os.path.join(build, "payload.bin")
    out = os.environ.get("FW_OUT", os.path.join(ROOT, "out", "open_vcn.bin"))
    src = os.environ.get("FW_SRC", os.path.join(ROOT, "src", "xtensa"))

    plugin = None if is_little_endian() else build_plugin(build)
    objs = [os.path.join(build, "start.o")]
    run([CC, "-mabi=call0", "-c", os.path.join(src, "start.S"), "-o", objs[0]])
    for name in os.environ.get("FW_SOURCES", "main.c engine.c h264.c hevc.c vp9.c encode.c enc_engine.c enc_color.c h264_enc.c hevc_enc.c").split():
        objs.append(os.path.join(build, name[:-2] + ".o"))
        compile_file(os.path.join(src, name), objs[-1], plugin)
    run([LD, "--no-warn-execstack", "--no-warn-rwx-segments", "-T", os.path.join(src, "link.ld"), "-o", elf, *objs])

    image = read_image(elf)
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
