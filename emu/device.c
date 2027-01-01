// SPDX-License-Identifier: GPL-2.0-only
/* Access to the console through /dev/vcn_hil, or to the stand-in of ports.c. */
#include "device.h"
#include "ports.h"
#include "regs.h"
#include "../kmod/hil/vcn_hil.h"
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

static int fd = -1;
static const char *version;
static struct vcn *mocked;

static uint32_t call(unsigned long request, const char *what, uint32_t r, uint32_t v)
{
    struct vcn_hil_reg reg = { r, v };

    if (ioctl(fd, request, &reg)) {
        fprintf(stderr, "%s %x %x: ", what, r, v);
        perror("ioctl");
        if (request == VCN_HIL_PORT || request == VCN_HIL_ENC) /* the engine hangs */
            exit(4);
    }
    return reg.v;
}

uint32_t device_read(uint32_t r)
{
    if (r == UVD_VERSION && version)
        return (uint32_t)strtoul(version, NULL, 0);
    return call(VCN_HIL_RD, "read", r, 0);
}

void device_write(uint32_t r, uint32_t v) { call(VCN_HIL_WR, "write", r, v); }
static uint32_t port(uint32_t p, uint32_t v) { return call(VCN_HIL_PORT, "port", p, v); }
static void select_port(uint32_t p) { call(VCN_HIL_SELECT, "select", p, 0); }
static uint32_t enc_port(uint32_t kind, uint32_t v)
{
    return call(VCN_HIL_ENC, "encoder port", kind, v);
}

static int mock_version(struct vcn *c, uint32_t r, uint32_t *v)
{
    (void)c;
    if (r != UVD_VERSION || !version)
        return 0;
    *v = (uint32_t)strtoul(version, NULL, 0);
    return 1;
}

static int mock_read(struct vcn *c, uint32_t r, uint32_t *v)
{
    return mock_version(c, r, v) || ports_rd(c, r, v);
}

static uint32_t mock_port(uint32_t p, uint32_t v) { return ports_move(mocked, p, v); }

static void stop(int signal)
{
    (void)signal;
    exit(5); /* keep the log */
}

enum mode device_mode(void)
{
    if (getenv("MOCK"))
        return MODE_MOCK;
    return getenv("NATIVE") ? MODE_NATIVE : MODE_HIL;
}

static int load_firmware(const char *path)
{
    static uint8_t data[512 << 10];
    struct vcn_hil_fw fw = { (uintptr_t)data, 0, 0 };
    FILE *f = fopen(path, "rb");

    if (!f)
        return -1;
    fw.len = (uint32_t)fread(data, 1, sizeof(data), f);
    fclose(f);
    return ioctl(fd, VCN_HIL_LOAD, &fw);
}

static int open_mock(struct vcn *c, uint32_t size)
{
    c->bo = calloc(1, size);
    c->bo_va = 0xf416f00000ull;
    c->bo_size = size;
    c->rd = mock_read;
    c->port = mock_port;
    mocked = c;
    return c->bo ? 0 : -1;
}

int device_open(struct vcn *c, enum mode mode, const char *firmware, uint32_t size)
{
    struct vcn_hil_info info;

    version = getenv("VER");
    c->poll_limit = 1000;
    if (mode == MODE_MOCK)
        return open_mock(c, size);

    fd = open("/dev/vcn_hil", O_RDWR);
    if (fd < 0) {
        perror("/dev/vcn_hil");
        return -1;
    }
    if (mode == MODE_NATIVE && getenv("OWN") && load_firmware(firmware)) {
        perror(firmware);
        return -1;
    }
    signal(SIGTERM, stop);
    signal(SIGALRM, stop);
    alarm(50);
    if (ioctl(fd, mode == MODE_NATIVE ? VCN_HIL_BEGIN_NATIVE : VCN_HIL_BEGIN, &info)) {
        perror("vcn_hil");
        return -1;
    }
    c->bo = mmap(NULL, info.bo_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, VCN_HIL_MMAP_BO);
    if (c->bo == MAP_FAILED) {
        perror("mmap");
        return -1;
    }
    c->bo_va = info.gpu_addr;
    c->bo_size = info.bo_size;
    if (mode == MODE_HIL) {
        c->hw = 1;
        c->hw_rd = device_read;
        c->hw_wr = device_write;
        c->port = port;
        c->select = select_port;
        c->enc_port = enc_port;
    }
    return 0;
}

void device_boot(struct vcn *c, const char *trace)
{
    int i;

    for (i = 0; i < 300 && !(c->mmio[UVD_STATUS] & 2); i++)
        xt_run(c, 200000);
    xt_run(c, 200000);
    c->trace = fopen(trace, "w");
}
