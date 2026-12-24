// SPDX-License-Identifier: GPL-2.0-only
/* Command line front end for the VCN container tool. */
#include "vcnfw.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    uint8_t *buf = NULL;
    long size;

    if (!f) {
        fprintf(stderr, "%s: %s\n", path, strerror(errno));
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET) != 0) {
        fprintf(stderr, "%s: cannot read size\n", path);
        fclose(f);
        return NULL;
    }
    buf = malloc(size > 0 ? (size_t)size : 1);
    if (!buf || fread(buf, 1, (size_t)size, f) != (size_t)size) {
        fprintf(stderr, "%s: read failed\n", path);
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *len = (size_t)size;
    return buf;
}

static int write_file(const char *path, const uint8_t *buf, size_t len)
{
    FILE *f = fopen(path, "wb");
    int ok;

    if (!f) {
        fprintf(stderr, "%s: %s\n", path, strerror(errno));
        return -1;
    }
    ok = fwrite(buf, 1, len, f) == len;
    ok = fclose(f) == 0 && ok;
    if (!ok)
        fprintf(stderr, "%s: write failed\n", path);
    return ok ? 0 : -1;
}

static int cmd_show(const char *path)
{
    size_t len;
    uint8_t *buf = read_file(path, &len);
    vcn_header h;
    char err[256];

    if (!buf)
        return 1;
    if (vcn_parse(buf, len, &h, err, sizeof(err)) != 0) {
        fprintf(stderr, "%s: %s\n", path, err);
        free(buf);
        return 1;
    }
    printf("file            %s\n", path);
    printf("size_bytes      0x%x (%u)\n", h.size_bytes, h.size_bytes);
    printf("header_size     0x%x\n", h.header_size);
    printf("version         %u\n", h.version);
    printf("variant         %u\n", h.variant);
    printf("ip_version      0x%08x\n", h.ip_version);
    printf("payload_size    0x%x (%u)\n", h.payload_size, h.payload_size);
    printf("payload_offset  0x%x\n", h.payload_offset);
    printf("payload_crc     0x%08x\n", h.payload_crc);
    printf("verify          %s\n",
           vcn_verify(buf, len, err, sizeof(err)) == 0 ? "ok" : "FAILED");
    free(buf);
    return 0;
}

static int cmd_verify(const char *path)
{
    size_t len;
    uint8_t *buf = read_file(path, &len);
    char err[256];

    if (!buf)
        return 1;
    if (vcn_verify(buf, len, err, sizeof(err)) != 0) {
        fprintf(stderr, "%s: %s\n", path, err);
        free(buf);
        return 1;
    }
    printf("%s: ok\n", path);
    free(buf);
    return 0;
}

static int cmd_pack(const char *payload_path, const char *out_path)
{
    size_t plen, total;
    uint8_t *payload = read_file(payload_path, &plen);
    uint8_t *file = NULL;
    vcn_header h;
    char err[256];

    if (!payload)
        return 1;
    memset(&h, 0, sizeof(h));
    h.version = VCN_DEFAULT_VERSION;
    h.variant = VCN_DEFAULT_VARIANT;
    h.ip_version = VCN_DEFAULT_IP_VERSION;
    h.payload_size = (uint32_t)plen;

    if (vcn_build(&h, payload, &file, &total, err, sizeof(err)) != 0) {
        fprintf(stderr, "pack: %s\n", err);
        free(payload);
        return 1;
    }
    free(payload);
    if (write_file(out_path, file, total) != 0) {
        free(file);
        return 1;
    }
    printf("wrote %s (%zu bytes, crc 0x%08x)\n", out_path, total, h.payload_crc);
    free(file);
    return 0;
}

static int cmd_patch_ps5(const char *in_path, const char *out_path)
{
    size_t len;
    uint8_t *buf = read_file(in_path, &len);
    char err[256];

    if (!buf)
        return 1;
    if (vcn_patch_ps5(buf, len, err, sizeof(err)) != 0) {
        fprintf(stderr, "%s: %s\n", in_path, err);
        free(buf);
        return 1;
    }
    if (vcn_verify(buf, len, err, sizeof(err)) != 0) {
        fprintf(stderr, "patched image failed verify: %s\n", err);
        free(buf);
        return 1;
    }
    if (write_file(out_path, buf, len) != 0) {
        free(buf);
        return 1;
    }
    printf("wrote %s (%zu bytes)\n", out_path, len);
    free(buf);
    return 0;
}

static void usage(void)
{
    fprintf(stderr,
            "usage:\n"
            "  vcntool show <file>\n"
            "  vcntool verify <file>\n"
            "  vcntool pack <payload.bin> <out.bin>\n"
            "  vcntool patch-ps5 <navi10_vcn.bin> <out.bin>\n");
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "show") == 0)
        return cmd_show(argv[2]);
    if (argc == 3 && strcmp(argv[1], "verify") == 0)
        return cmd_verify(argv[2]);
    if (argc == 4 && strcmp(argv[1], "pack") == 0)
        return cmd_pack(argv[2], argv[3]);
    if (argc == 4 && strcmp(argv[1], "patch-ps5") == 0)
        return cmd_patch_ps5(argv[2], argv[3]);
    usage();
    return 2;
}
