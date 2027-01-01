/* SPDX-License-Identifier: GPL-2.0-only */
/* What run_jobs and run_enc share: where the firmware runs and which engine it drives. */
#ifndef DEVICE_H
#define DEVICE_H

#include "xtemu.h"

enum mode {
    MODE_HIL,    /* firmware in the emulator, the engine of the console */
    MODE_NATIVE, /* firmware on the console's own VCPU */
    MODE_MOCK,   /* no hardware, see ports.c */
};

/* NATIVE=1 or MOCK=1 in the environment. */
enum mode device_mode(void);

/* Get the GPU buffer.  MODE_MOCK makes one of `size` bytes.  In MODE_NATIVE, OWN=1 in the
 * environment loads `firmware`, else the driver's own keeps running.  VER=<number> lets the
 * engine pretend to be another version.  Returns 0 when it worked. */
int device_open(struct vcn *c, enum mode mode, const char *firmware, uint32_t size);

uint32_t device_read(uint32_t r);
void device_write(uint32_t r, uint32_t v);

/* Run the emulated firmware until it waits for work, then start the trace. */
void device_boot(struct vcn *c, const char *trace);

#endif
