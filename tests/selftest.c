// SPDX-License-Identifier: GPL-2.0-only
/* Tests of the firmware file format, against AMD's navi10_vcn.bin. */
#define _DEFAULT_SOURCE
#include "../src/vcnfw.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(cond, ...)                                   \
    do {                                                   \
        if (cond) {                                        \
            printf("PASS: ");                              \
            printf(__VA_ARGS__);                           \
            printf("\n");                                  \
        } else {                                           \
            printf("FAIL: %s:%d: ", __FILE__, __LINE__);   \
            printf(__VA_ARGS__);                           \
            printf("\n");                                  \
            failures++;                                    \
        }                                                  \
    } while (0)

static uint8_t *read_all(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    long size;
    uint8_t *buf;

    if (!f)
        return NULL;
    if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    buf = malloc((size_t)size);
    if (!buf || fread(buf, 1, (size_t)size, f) != (size_t)size) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *len = (size_t)size;
    return buf;
}

static void run_tests(const char *fw_path)
{
    size_t len = 0;
    uint8_t *fw = read_all(fw_path, &len);
    vcn_header h;
    char err[256] = "";
    uint8_t *payload = NULL, *built = NULL, *patched = NULL;
    size_t built_len = 0;
    int diff = 0;

    CHECK(fw != NULL, "read %s", fw_path);
    if (!fw)
        return;

    CHECK(vcn_verify(fw, len, err, sizeof(err)) == 0,
          "input container verifies (%s)", err);
    CHECK(vcn_parse(fw, len, &h, err, sizeof(err)) == 0, "input parses");
    CHECK(h.size_bytes == 404544, "size_bytes is 404544 (got %u)", h.size_bytes);
    CHECK(h.header_size == 0x20, "header_size is 0x20");
    CHECK(h.version == 1, "version is 1");
    CHECK(h.variant == 2, "variant is 2");
    CHECK(h.ip_version == 0x08118009, "ip_version is 0x08118009");
    CHECK(h.payload_size == 0x62b40, "payload_size is 0x62b40");
    CHECK(h.payload_offset == 0x100, "payload_offset is 0x100");

    /* Rebuild from the payload: must reproduce the file byte for byte. */
    payload = malloc(h.payload_size);
    memcpy(payload, fw + h.payload_offset, h.payload_size);
    CHECK(vcn_build(&h, payload, &built, &built_len, err, sizeof(err)) == 0,
          "rebuild from payload (%s)", err);
    CHECK(built && built_len == len && memcmp(built, fw, len) == 0,
          "rebuild is byte-identical to the input");

    /* Patch for the PS5. */
    patched = malloc(len);
    memcpy(patched, fw, len);
    CHECK(vcn_patch_ps5(patched, len, err, sizeof(err)) == 0,
          "PS5 patch applies (%s)", err);
    CHECK(vcn_verify(patched, len, err, sizeof(err)) == 0,
          "patched container verifies");
    CHECK(patched[0xfd2d] == 0xf0 && patched[0xfd2e] == 0x20 &&
          patched[0xfd2f] == 0x00, "patch 1 bytes at 0xfd2d");
    CHECK(patched[0x10977] == 0x3d && patched[0x10978] == 0xf0,
          "patch 2 bytes at 0x10977");
    for (size_t off = 0; off < len; off++)
        if (patched[off] != fw[off])
            diff++;
    CHECK(diff == 9, "patch changes 5 code bytes and the 4 CRC bytes (got %d)", diff);
    CHECK(memcmp(patched, fw, 0x1c) == 0 && memcmp(patched + 0x20, fw + 0x20, 0xe0) == 0,
          "header fields except CRC are unchanged");
    CHECK(vcn_patch_ps5(patched, len, err, sizeof(err)) != 0,
          "patch refuses an already patched image");

    /* Negative cases. */
    memcpy(patched, fw, len);
    patched[0x200] ^= 0xff;
    CHECK(vcn_verify(patched, len, err, sizeof(err)) != 0,
          "corrupted payload fails verify");
    CHECK(vcn_parse(patched, 100, &h, err, sizeof(err)) != 0,
          "truncated file fails parse");
    memcpy(patched, fw, len);
    patched[0] ^= 1;
    CHECK(vcn_parse(patched, len, &h, err, sizeof(err)) != 0,
          "wrong size field fails parse");

    free(payload);
    free(built);
    free(patched);
    free(fw);
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: selftest <navi10_vcn.bin>\n");
        return 2;
    }
    run_tests(argv[1]);
    if (failures == 0)
        printf("RESULT: ALL TESTS PASSED\n");
    else
        printf("RESULT: %d TEST(S) FAILED\n", failures);
    return failures ? 1 : 0;
}
