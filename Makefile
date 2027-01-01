# SPDX-License-Identifier: GPL-2.0-only
CC      ?= gcc
CFLAGS  ?= -O2 -Wall -Wextra -std=c11

EMU     := emu/xtemu.c emu/xtemu.h

all: build/emu_run build/run_jobs build/run_enc

fw:
	python3 scripts/build_fw.py

build:
	mkdir -p build

build/emu_run: emu/run.c $(EMU) | build
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

build/run_jobs: emu/run_jobs.c emu/ports.c emu/ports.h kmod/hil/vcn_hil.h $(EMU) | build
	$(CC) $(CFLAGS) -D_GNU_SOURCE -static -o $@ $(filter %.c,$^)

build/run_enc: emu/run_enc.c emu/ports.c emu/ports.h kmod/hil/vcn_hil.h $(EMU) | build
	$(CC) $(CFLAGS) -D_GNU_SOURCE -static -o $@ $(filter %.c,$^)

# Run the built firmware in the emulator.
emu-test: build/emu_run
	./build/emu_run out/open_vcn.bin

clean:
	rm -rf build out

.PHONY: all fw emu-test clean
