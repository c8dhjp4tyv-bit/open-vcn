// SPDX-License-Identifier: GPL-2.0-only
/* Encode raw NV12 pictures on the console, through /dev/vcn_hil, with the
 * packets Mesa sends.  Modes are those of run_jobs; MOCK=1 needs no hardware
 * and only shows what the firmware does.
 * usage: run_enc <fw> <in.nv12> <trace|/dev/null> <out.h264|out.h265> w=640 h=480 n=8 [option=value...] */
#include "ports.h"
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include "../kmod/hil/vcn_hil.h"

static uint64_t base;
#define RING   (base)
#define FENCE  (base + 0x2000u)
#define IBVA   (base + 0x10000u)
#define SESVA  (base + 0x100000u)
#define FBVA   (base + 0x180000u)
#define ROIVA  (base + 0x140000u)
#define BSVA   (base + 0x200000u)
#define BSSIZE 0x600000u
#define INVA   (base + 0x800000u)
#define DPBVA  (base + 0x2000000u)

static struct vcn *c;
static int fd, native, mock;
static uint32_t rp, ib[4096], ibn, task, start, task_size;

static uint32_t opt_w = 640, opt_h = 480, opt_n = 8, opt_qp = 28, opt_hevc, opt_cabac = 1, opt_gop = 30, opt_slices = 1,
    opt_rc, opt_rate = 2000000, opt_deblock = 1, opt_preset, opt_vbaq, opt_pre, opt_sao, opt_ip, opt_ex = 1, opt_refs = 1,
    opt_skip, opt_cip, opt_initidc, opt_fps = 30, opt_hpel = 1, opt_qpel = 1, opt_cqpo, opt_amp, opt_sis, opt_swz, opt_minqp,
    opt_maxqp = 51, opt_ofs, opt_refresh, opt_rsize, opt_alpha, opt_beta, opt_tid, opt_rsw = 1, opt_qpd, opt_vmid, opt_bsofs, opt_bssize = BSSIZE,
    opt_fmt, opt_ten, opt_roi, opt_vol, opt_irange, opt_orange = 1, opt_loc;
static const struct { const char *name; uint32_t *v; } opts[] = {
    { "w", &opt_w }, { "h", &opt_h }, { "n", &opt_n }, { "qp", &opt_qp }, { "hevc", &opt_hevc }, { "cabac", &opt_cabac },
    { "gop", &opt_gop }, { "slices", &opt_slices }, { "rc", &opt_rc }, { "rate", &opt_rate }, { "deblock", &opt_deblock },
    { "preset", &opt_preset }, { "vbaq", &opt_vbaq }, { "pre", &opt_pre }, { "sao", &opt_sao }, { "ip", &opt_ip },
    { "ex", &opt_ex }, { "refs", &opt_refs }, { "skip", &opt_skip }, { "cip", &opt_cip }, { "initidc", &opt_initidc },
    { "fps", &opt_fps }, { "hpel", &opt_hpel }, { "qpel", &opt_qpel }, { "cqpo", &opt_cqpo }, { "amp", &opt_amp },
    { "sis", &opt_sis }, { "swz", &opt_swz }, { "minqp", &opt_minqp }, { "maxqp", &opt_maxqp }, { "ofs", &opt_ofs },
    { "refresh", &opt_refresh }, { "rsize", &opt_rsize }, { "alpha", &opt_alpha }, { "beta", &opt_beta }, { "tid", &opt_tid }, { "vmid", &opt_vmid }, { "rsw", &opt_rsw }, { "qpd", &opt_qpd },
    { "bsofs", &opt_bsofs }, { "bssize", &opt_bssize },
    { "fmt", &opt_fmt }, { "ten", &opt_ten }, { "roi", &opt_roi }, { "vol", &opt_vol }, { "irange", &opt_irange },
    { "orange", &opt_orange }, { "loc", &opt_loc },
};

static void stopped(int n) { (void)n; exit(5); }          /* keep the log */
static uint32_t hrd(uint32_t r)
{ struct vcn_hil_reg g = { r, 0 }; if (r == 0x5c9 && getenv("VER")) return (uint32_t)strtoul(getenv("VER"), NULL, 0); if (ioctl(fd, VCN_HIL_RD, &g)) { fprintf(stderr, "rd %x: ", r); perror("ioctl"); } return g.v; }
static void hwr(uint32_t r, uint32_t v)
{ struct vcn_hil_reg g = { r, v }; if (ioctl(fd, VCN_HIL_WR, &g)) { fprintf(stderr, "wr %x: ", r); perror("ioctl"); } }
static uint32_t hport(uint32_t p, uint32_t v)
{ struct vcn_hil_reg g = { p, v }; if (ioctl(fd, VCN_HIL_PORT, &g)) { fprintf(stderr, "port %x: ", p); perror("ioctl"); exit(4); } return g.v; }
static void hselect(uint32_t p)
{ struct vcn_hil_reg g = { p, 0 }; if (ioctl(fd, VCN_HIL_SELECT, &g)) perror("select"); }
static uint32_t henc(uint32_t kind, uint32_t v)
{ struct vcn_hil_reg g = { kind, v }; if (ioctl(fd, VCN_HIL_ENC, &g)) { fprintf(stderr, "enc port %u %x: ", kind, v); perror("ioctl"); exit(4); } return g.v; }
static int rd(struct vcn *v, uint32_t r, uint32_t *x)               /* VER: pretend another version of the engine */
{
    const char *ver = r == 0x5c9u ? getenv("VER") : NULL;

    if (ver) *x = (uint32_t)strtoul(ver, NULL, 0);
    return ver != NULL || (mock && ports_rd(v, r, x));
}

static uint32_t align(uint32_t v, uint32_t a) { return (v + a - 1) & ~(a - 1); }

/* packets */
static void cs(uint32_t v) { ib[ibn++] = v; }
static void begin(uint32_t id) { start = ibn++; cs(id); }
static void end(void) { ib[start] = (ibn - start) * 4; task_size += ib[start]; }
static void addr(uint64_t va) { cs((uint32_t)(va >> 32)); cs((uint32_t)va); }
static void packet(uint32_t id, const uint32_t *v, uint32_t n) { begin(id); while (n--) cs(*v++); end(); }
#define P(id, ...) do { const uint32_t p_[] = { __VA_ARGS__ }; packet(id, p_, sizeof(p_) / 4); } while (0)
static void op(uint32_t id) { begin(0x01000000u + id); end(); }

/* bit writer: to bytes (with start code escapes) or into the packet */
static struct { uint8_t *b; uint32_t bits, zeros; int esc; } w;
static uint8_t wb[4096];
static void bit(uint32_t v)
{
    if (!(w.bits & 7)) {
        if (w.esc && w.bits >= 48 && !w.b[w.bits / 8 - 1] && !w.b[w.bits / 8 - 2] ) w.zeros = 1;
        w.b[w.bits / 8] = 0;
    }
    w.b[w.bits / 8] |= (uint8_t)((v & 1) << (7 - (w.bits & 7)));
    w.bits++;
    if (!(w.bits & 7) && w.zeros) {
        uint8_t x = w.b[w.bits / 8 - 1];
        if (x <= 3) { w.b[w.bits / 8 - 1] = 3; w.b[w.bits / 8] = x; w.bits += 8; }
        w.zeros = 0;
    }
}
static void u(uint32_t v, int n) { while (n--) bit(v >> n); }
static void ue(uint32_t v) { int n = 0; v++; while (v >> n) n++; u(0, n - 1); u(v, n); }
static void se(int v) { ue(v > 0 ? 2 * v - 1 : -2 * v); }
static void nal_start(uint32_t head, int bits) { w.b = wb; w.bits = 0; w.zeros = 0; w.esc = 0; u(1, 32); u(head, bits); w.esc = 1; }
static void nal_end(FILE *o) { bit(1); while (w.bits & 7) bit(0); fwrite(wb, 1, w.bits / 8, o); }

/* slice header template */
static uint32_t ins[16], insbits[16], nins, tw;
static void piece_start(void) { w.b = wb; w.bits = 0; w.esc = 0; w.zeros = 0; memset(wb, 0, 64); }
static void piece_end(void)
{
    uint32_t i;
    if (!w.bits) return;
    for (i = 0; i < (w.bits + 31) / 32; i++, tw++)
        cs((uint32_t)wb[i * 4] << 24 | wb[i * 4 + 1] << 16 | wb[i * 4 + 2] << 8 | wb[i * 4 + 3]);
    ins[nins] = 1; insbits[nins++] = w.bits;
    piece_start();
}
static void instruction(uint32_t id) { piece_end(); ins[nins] = id; insbits[nins++] = 0; }
static void header_start(void) { begin(0xb); nins = tw = 0; memset(ins, 0, sizeof(ins)); memset(insbits, 0, sizeof(insbits)); piece_start(); }
static void header_end(void)
{
    uint32_t i;
    piece_end();
    for (; tw < 16; tw++) cs(0);
    for (i = 0; i < 16; i++) { cs(ins[i]); cs(insbits[i]); }
    end();
}

static void headers_h264(FILE *o)
{
    uint32_t mbw = align(opt_w, 16) / 16, mbh = align(opt_h, 16) / 16;
    uint32_t cr = mbw * 16 - opt_w, cb = mbh * 16 - opt_h;

    nal_start(0x67, 8); u(opt_cabac ? 77 : 66, 8); u(opt_cabac ? 0 : 0xc0, 8); u(51, 8); ue(0); ue(4); ue(2); ue(opt_refs); u(0, 1);
    ue(mbw - 1); ue(mbh - 1); u(1, 1); u(1, 1);
    u(cr || cb, 1); if (cr || cb) { ue(0); ue(cr / 2); ue(0); ue(cb / 2); }
    u(0, 1); nal_end(o);
    nal_start(0x68, 8); ue(0); ue(0); u(opt_cabac, 1); u(0, 1); ue(0); ue(0); ue(0); u(0, 1); u(0, 2); se(0); se(0); se((int)opt_cqpo);
    u(1, 1); u(opt_cip, 1); u(0, 1); nal_end(o);
}

static void slice_h264(uint32_t k)
{
    uint32_t idr = k % opt_gop == 0, intra = idr || opt_ip;

    header_start();
    u(idr ? 0x65 : 0x61, 8);
    instruction(0x20000);
    ue(intra ? 7 : 5); ue(0); u((k % opt_gop) & 255, 8);
    if (idr) ue((k / opt_gop) & 1);
    if (!intra) { u(1, 1); ue(0); u(0, 1); }
    if (idr) u(0, 2); else u(0, 1);
    if (opt_cabac && !intra) ue(opt_initidc);
    instruction(0x20001);
    ue(opt_deblock ? opt_deblock - 1u : 1u); if (opt_deblock) { se((int)opt_alpha); se((int)opt_beta); }
    header_end();
}

static void ptl(void) { u(0, 2); u(0, 1); u(opt_ten ? 2 : 1, 5); u(opt_ten ? 0x20000000 : 0x60000000, 32); u(0x9, 4); u(0, 32); u(0, 11); u(0, 1); u(153, 8); }

static void headers_hevc(FILE *o)
{
    uint32_t aw = align(opt_w, 64), ah = align(opt_h, 16);

    nal_start(0x4001, 16); u(0, 4); u(3, 2); u(0, 6); u(0, 3); u(1, 1); u(0xffff, 16); ptl(); u(1, 1); ue(opt_refs); ue(0); ue(0);
    u(0, 6); ue(0); u(0, 1); u(0, 1); nal_end(o);
    nal_start(0x4201, 16); u(0, 4); u(0, 3); u(1, 1); ptl(); ue(0); ue(1); ue(aw); ue(ah);
    u(aw != opt_w || ah != opt_h, 1); if (aw != opt_w || ah != opt_h) { ue(0); ue((aw - opt_w) / 2); ue(0); ue((ah - opt_h) / 2); }
    ue(opt_ten * 2); ue(opt_ten * 2); ue(4); u(1, 1); ue(opt_refs); ue(0); ue(0);
    ue(0); ue(3); ue(0); ue(3); ue(4); ue(4);
    u(0, 1); u(!!opt_amp, 1); u(!!opt_sao, 1); u(0, 1);
    ue(1); ue(1); ue(0); ue(0); u(1, 1);                      /* one set: the previous picture */
    u(0, 1); u(0, 1); u(!!opt_sis, 1); u(0, 1); u(0, 1); nal_end(o);
    nal_start(0x4401, 16); ue(0); ue(0); u(1, 1); u(0, 1); u(0, 3); u(0, 1); u(1, 1); ue(0); ue(0); se(0); u(opt_cip, 1); u(0, 1);
    u(opt_rc || opt_qpd || opt_roi, 1); if (opt_rc || opt_qpd || opt_roi) ue(0);
    se((int)opt_cqpo); se((int)opt_cqpo); u(0, 1); u(0, 2); u(0, 1); u(0, 2); u(1, 1);
    u(1, 1); u(0, 1); u(!opt_deblock, 1); if (opt_deblock) { se((int)opt_beta); se((int)opt_alpha); }
    u(0, 1); u(0, 1); ue(0); u(0, 1); u(0, 1); nal_end(o);
}

static void slice_hevc(uint32_t k)
{
    uint32_t idr = k % opt_gop == 0, intra = idr || opt_ip;

    header_start();
    u((idr ? 19 : 1) << 9 | 1, 16);
    instruction(0x10001);
    if (idr) u(0, 1);
    ue(0);
    instruction(0x10002);
    instruction(0x10000);
    ue(intra ? 2 : 1);
    if (!idr) { u((k % opt_gop) & 255, 8); u(1, 1); }
    if (opt_sao) instruction(0x10004);
    if (!intra) { u(0, 1); u(0, 1); ue(0); }                /* cabac_init_flag, 5 merge candidates */
    instruction(0x10003);
    if (opt_deblock || opt_sao) { if (opt_sao) instruction(0x10005); else u(1, 1); }
    header_end();
}

static void session_info(uint32_t feedback)
{
    ibn = 0;
    begin(1); cs(0x10014); addr(SESVA); cs(1); end();
    task_size = 0;
    begin(2); cs(0); cs(++task); cs(feedback); end();
}

static void rate_layer(void)
{
    uint32_t per = opt_rate / opt_fps;
    P(5, 0);
    P(7, opt_rate, opt_rate * (opt_rc == 2 ? 3 : 2) / 2, opt_fps, 1, opt_rate, per, per * (opt_rc == 2 ? 3 : 2) / 2, 0);
}

static void rate_picture(void)
{
    P(5, 0);
    if (opt_ex) P(0x1d, opt_qp, opt_qp, opt_qp, opt_minqp, opt_maxqp, opt_minqp, opt_maxqp, opt_minqp, opt_maxqp, 0, 0, 0, 0, opt_skip, opt_rc == 3);
    else P(8, opt_qp, opt_minqp, opt_maxqp, 0, 0, opt_skip, opt_rc == 3);
}

static int submit(uint32_t seq)
{
    uint32_t t, i, vals[12] = { 2, opt_vmid, (uint32_t)IBVA, (uint32_t)(IBVA >> 32), ibn, 3, (uint32_t)FENCE, (uint32_t)(FENCE >> 32), seq, 4, 1, 0 };
    uint64_t stop;

    ib[8] = task_size;
    for (i = 0; i < ibn; i++) gpu_w32(c, 0, IBVA + i * 4, ib[i]);
    if (c->trace) fprintf(c->trace, "=== job %u\n", seq);
    for (i = 0; i < 10; i++) gpu_w32(c, 0, RING + (rp++ & 1023) * 4, vals[i]);
    while (rp & 15) gpu_w32(c, 0, RING + (rp++ & 1023) * 4, 0);
    if (native) {
        __sync_synchronize();
        hwr(0x5ea, rp & 1023);
        for (t = 0; t < 5000 && gpu_r32(c, 0, FENCE) != seq; t++) usleep(100);
        printf("task %u: %s %u us\n", seq, t < 5000 ? "fence" : "NO FENCE", t * 100);
        return t < 5000;
    }
    c->mmio[0x5ea] = rp & 1023;
    stop = c->icount + 60000000u;
    while (!c->stop && c->icount < stop && gpu_r32(c, 0, FENCE) != seq) xt_run(c, 50);
    printf("task %u: %s stop=%s pc=%08x insns=%llu\n", seq, gpu_r32(c, 0, FENCE) == seq ? "fence" : "NO FENCE", xt_stop_name(c->stop),
           c->fault_pc, (unsigned long long)(c->icount + 60000000u - stop));
    xt_run(c, 60000);
    return !c->stop && gpu_r32(c, 0, FENCE) == seq;
}

int main(int argc, char **argv)
{
    struct vcn_hil_info info;
    uint32_t i, k, j, aw, ah, cw, pitch, dpitch, lsize, csize, blocks, per, ok = 0, total = 0, psize, rows;
    FILE *in, *o;
    uint8_t *line;

    c = vcn_new();
    if (argc < 5 || vcn_load(c, argv[1]) || !(in = fopen(argv[2], "rb")) || !(o = fopen(argv[4], "wb"))) {
        fprintf(stderr, "usage: run_enc <fw> <in.nv12> <trace> <out> [option=value...]\n");
        return 2;
    }
    for (i = 5; i < (uint32_t)argc; i++) {
        char *eq = strchr(argv[i], '=');
        for (j = 0; eq && j < sizeof(opts) / sizeof(*opts); j++)
            if (strlen(opts[j].name) == (size_t)(eq - argv[i]) && !strncmp(opts[j].name, argv[i], (size_t)(eq - argv[i]))) break;
        if (!eq || j == sizeof(opts) / sizeof(*opts)) { fprintf(stderr, "unknown option %s\n", argv[i]); return 2; }
        *opts[j].v = (uint32_t)strtol(eq + 1, NULL, 0);
    }
    native = getenv("NATIVE") != NULL;
    mock = getenv("MOCK") != NULL;
    if (mock) { info.gpu_addr = 0xf416f00000ull; info.bo_size = 96u << 20; goto begin; }
    fd = open("/dev/vcn_hil", O_RDWR);
    if (getenv("OWN")) {
        static uint8_t fw[512 << 10];
        FILE *ff = fopen(argv[1], "rb");
        struct vcn_hil_fw up = { (uintptr_t)fw, 0, 0 };
        up.len = (uint32_t)fread(fw, 1, sizeof(fw), ff);
        fclose(ff);
        if (ioctl(fd, VCN_HIL_LOAD, &up)) { perror("load"); return 3; }
    }
    signal(SIGTERM, stopped); signal(SIGALRM, stopped);
    alarm(50);
    if (fd < 0 || ioctl(fd, native ? VCN_HIL_BEGIN_NATIVE : VCN_HIL_BEGIN, &info)) { perror("vcn_hil"); return 3; }
begin:
    c->bo = mock ? calloc(1, info.bo_size) : mmap(NULL, info.bo_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, VCN_HIL_MMAP_BO);
    if (c->bo == MAP_FAILED) { perror("mmap"); return 3; }
    c->bo_va = base = info.gpu_addr;
    c->bo_size = info.bo_size;
    c->hw = !native && !mock; c->hw_rd = hrd; c->hw_wr = hwr; c->rd = rd; c->poll_limit = 1000;
    if (!native) {
        if (!mock) { c->port = hport; c->select = hselect; c->enc_port = henc; }
        for (i = 0; i < 300 && !(c->mmio[0x26f] & 2); i++) xt_run(c, 200000);
        xt_run(c, 200000);
        c->trace = fopen(argv[3], "w");
        c->mmio[0x5e6] = (uint32_t)RING; c->mmio[0x5e7] = (uint32_t)(RING >> 32); c->mmio[0x5e8] = 1024;
    } else {
        hwr(0x5e9, 0); hwr(0x5ea, 0); hwr(0x5e6, (uint32_t)RING); hwr(0x5e7, (uint32_t)(RING >> 32)); hwr(0x5e8, 1024);
    }

    cw = opt_hevc ? 64 : 16;
    aw = align(opt_w, cw); ah = align(opt_h, 16);
    pitch = align(opt_w, 256);
    dpitch = align(aw, 256);
    j = align(opt_h, cw); lsize = dpitch * (j < 256 ? 256 : j); csize = align(lsize / 2, 256);
    if (opt_ten) { lsize *= 2; csize *= 2; opt_rsw = 0x10000001; }
    blocks = (aw / cw) * (align(opt_h, cw) / cw);
    per = (blocks + opt_slices - 1) / opt_slices;
    psize = opt_fmt == 0 ? 1 : opt_fmt == 1 ? 2 : 4;         /* NV12, P010, RGB */
    rows = psize == 4 ? opt_h : opt_h * 3 / 2;
    line = malloc(opt_w * psize);
    if ((uint64_t)pitch * psize * rows > DPBVA - INVA || (uint64_t)(opt_refs + 1u + !!opt_pre * (opt_refs + 4u)) * (lsize + csize) > info.bo_size - (DPBVA - base)) {
        fprintf(stderr, "pictures too large\n");
        return 2;
    }

    session_info(0);
    op(1);
    P(3, !opt_hevc, aw, ah, aw - opt_w, ah - opt_h, opt_pre, !!opt_pre, 0);
    P(4, 1, 1);
    P(6, opt_rc, 64);
    P(0x18, 1000);
    rate_layer(); rate_picture();
    op(4); op(5);
    if (!submit(1)) return 1;

    for (k = 0; k < opt_n; k++) {
        uint32_t idr = k % opt_gop == 0, intra = idr || opt_ip, slots = opt_refs + 1, off = 0, size, *fb;

        for (i = 0; i < rows; i++) {
            if (fread(line, 1, opt_w * psize, in) != opt_w * psize) goto done;
            memcpy(gpu_ptr(c, 0, INVA + (uint64_t)i * pitch * psize), line, opt_w * psize);
        }
        for (i = 0; i < 64; i++) gpu_w32(c, 0, FBVA + i * 4, 0);
        session_info(1);
        if (opt_hevc) P(0x100001, 0, per, per); else P(0x200001, 0, per);
        P(5, opt_tid);
        P(9, opt_vbaq, 0, 0, !!opt_pre, 0);
        if (opt_hevc) {
            P(0x100001, 0, per, per);
            P(0x100002, 0, !opt_amp, opt_sis, opt_cip, 0, opt_hpel, opt_qpel, opt_rc || opt_qpd || opt_roi);
            P(0x100003, 1, !opt_deblock, opt_beta, opt_alpha, opt_cqpo, opt_cqpo, !opt_sao);
            if (idr) headers_hevc(o);
            slice_hevc(k);
        } else {
            P(0x200001, 0, per);
            P(0x200002, opt_cip, opt_cabac, opt_initidc, opt_hpel, opt_qpel, opt_cabac ? 77 : 66, 51);
            P(0x200004, opt_deblock ? (opt_deblock - 1u) : 1u, opt_alpha, opt_beta, opt_cqpo, opt_cqpo);
            if (idr) headers_h264(o);
            slice_h264(k);
        }
        begin(0xf); cs(intra ? 2 : 1); cs(opt_bssize - opt_bsofs); addr(INVA); addr(INVA + (psize == 4 ? 0 : (uint64_t)pitch * psize * opt_h)); cs(pitch); cs(pitch / 2); cs(opt_swz);
        cs(intra ? 0xffffffff : (k - 1) % slots); cs(k % slots); end();
        if (!opt_hevc) P(0x200003, 0, 0, 0, 0xffffffff);
        begin(0x11); addr(DPBVA); cs(opt_rsw); cs(dpitch); cs(dpitch); cs(slots);
        if (opt_pre) off = align(((align(align(opt_w, cw) / 4, 256) * align(opt_h, cw) / 4)), 256) * 4;
        for (i = 0; i < 34; i++) { cs(i < slots ? off + i * (lsize + csize) : 0); cs(i < slots ? off + i * (lsize + csize) + lsize : 0); }
        cs(dpitch); cs(dpitch);
        for (i = 0; i < 34; i++) { cs(opt_pre && i < slots ? off + (slots + i) * (lsize + csize) : 0); cs(opt_pre && i < slots ? off + (slots + i) * (lsize + csize) + lsize : 0); }
        j = off + 2 * slots * (lsize + csize);
        cs(opt_pre ? j : 0); cs(opt_pre ? j + lsize : 0); cs(0);
        cs(opt_pre ? j : 0); cs(opt_pre ? j + lsize : 0); cs(opt_pre ? j + 2 * lsize : 0); end();
        begin(0x12); cs(0); addr(BSVA); cs(opt_bssize); cs(opt_bsofs); end();
        begin(0x15); cs(0); addr(FBVA); cs(16); cs(40); end();
        P(0x10, opt_refresh, opt_ofs, opt_rsize);
        if (opt_roi) {                                       /* a better box in the middle, a worse one at the left */
            uint32_t bw = aw / cw, bh = align(opt_h, cw) / cw, x, y;
            for (y = 0; y < bh; y++) for (x = 0; x < bw; x++)
                gpu_w32(c, 0, ROIVA + (y * bw + x) * 4, x * 4 >= bw && x * 4 < bw * 3 && y * 4 >= bh && y * 4 < bh * 3 ? -opt_roi : x ? 0 : opt_roi);
        }
        begin(0x14); cs(!opt_roi ? 0 : opt_rc ? 4 : 1); addr(opt_roi ? ROIVA : 0); cs(0); end();
        P(0xc, opt_vol, psize == 4, psize == 4 ? opt_irange : 1, psize == 4, 0, opt_fmt == 1 || opt_fmt == 5 || opt_fmt == 8, opt_fmt);
        P(0xd, opt_vol, opt_orange, opt_loc, opt_ten);
        op(opt_preset == 2 ? 8 : opt_preset == 1 || (opt_hevc && opt_sao) ? 7 : 6);
        op(3);
        i = (uint32_t)submit(k + 2);
        ok += i;
        fb = (uint32_t *)gpu_ptr(c, 0, FBVA);
        if (getenv("FB")) { for (j = 0; j < 16; j++) printf(" %x", fb[j]); puts(""); }
        if (!i) break;
        size = fb[1] ? fb[6] - fb[8] : 0;
        if (size > BSSIZE) size = 0;
        total += size;
        fwrite(gpu_ptr(c, 0, BSVA + opt_bsofs), 1, size, o);
        if (getenv("REC")) {
            char nm[64]; FILE *r;
            snprintf(nm, sizeof(nm), "rec%u.bin", k); r = fopen(nm, "wb");
            fwrite(gpu_ptr(c, 0, DPBVA + off + (k % slots) * (lsize + csize)), 1, lsize + csize, r); fclose(r);
        }
    }
done:
    session_info(0); op(2); submit(opt_n + 2);
    printf("%u of %u pictures, %u bytes\n", ok, opt_n, total);
    fclose(o);
    if (c->trace) fclose(c->trace);
    return ok != opt_n;
}
