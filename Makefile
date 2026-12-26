# SPDX-License-Identifier: GPL-2.0-only
CC      ?= gcc
CFLAGS  ?= -O2 -Wall -Wextra -std=c11
# Original firmware from linux-firmware; only needed for the comparison tests.
FW      ?= navi10_vcn.bin

all: build/vcntool build/selftest

fw: build/vcntool
	python3 scripts/build_fw.py

build:
	mkdir -p build

build/vcntool: src/vcntool.c src/vcnfw.c src/vcnfw.h | build
	$(CC) $(CFLAGS) -o $@ src/vcntool.c src/vcnfw.c

build/selftest: tests/selftest.c src/vcnfw.c src/vcnfw.h | build
	$(CC) $(CFLAGS) -static -o $@ tests/selftest.c src/vcnfw.c

out/navi10_vcn_ps5.bin: build/vcntool $(FW) | build
	mkdir -p out
	./build/vcntool patch-ps5 $(FW) out/navi10_vcn_ps5.bin

host-test: build/vcntool build/selftest
	./build/selftest $(FW)

build/emu_run: emu/run.c emu/xtemu.c emu/xtemu.h | build
	$(CC) $(CFLAGS) -o $@ emu/run.c emu/xtemu.c

build/run_jobs: emu/run_jobs.c emu/ports.c emu/ports.h emu/xtemu.c emu/xtemu.h kmod/hil/vcn_hil.h | build
	$(CC) $(CFLAGS) -D_GNU_SOURCE -static -o $@ emu/run_jobs.c emu/ports.c emu/xtemu.c

build/run_enc: emu/run_enc.c emu/ports.c emu/ports.h emu/xtemu.c emu/xtemu.h kmod/hil/vcn_hil.h | build
	$(CC) $(CFLAGS) -D_GNU_SOURCE -static -o $@ emu/run_enc.c emu/ports.c emu/xtemu.c

# Run the built firmware image in the Xtensa/VCN emulator.
emu-test: build/emu_run
	./build/emu_run out/open_vcn.bin

# Same checks on the original file, to validate the emulator itself.
emu-ref-test: build/emu_run
	POLL=1 ./build/emu_run $(FW)

clean:
	rm -rf build out

.PHONY: all fw emu-test emu-ref-test host-test clean
