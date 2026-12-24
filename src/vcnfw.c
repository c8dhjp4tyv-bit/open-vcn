// SPDX-License-Identifier: GPL-2.0-only
/* VCN firmware container codec. */
#include "vcnfw.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

uint32_t vcn_crc32(const uint8_t *data, size_t len)
{
    uint32_t crc = 0xffffffffu;
    size_t i;
    int bit;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (bit = 0; bit < 8; bit++)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return crc ^ 0xffffffffu;
}

int vcn_parse(const uint8_t *file, size_t len, vcn_header *out,
              char *err, size_t errlen)
{
    vcn_header h;

    if (len < VCN_HEADER_BYTES) {
        snprintf(err, errlen, "file is too short for the %u byte header",
                 VCN_HEADER_BYTES);
        return -1;
    }

    h.size_bytes     = rd32(file + 0x00);
    h.header_size    = rd32(file + 0x04);
    h.version        = rd32(file + 0x08);
    h.variant        = rd32(file + 0x0c);
    h.ip_version     = rd32(file + 0x10);
    h.payload_size   = rd32(file + 0x14);
    h.payload_offset = rd32(file + 0x18);
    h.payload_crc    = rd32(file + 0x1c);

    if (h.size_bytes != len) {
        snprintf(err, errlen, "size field %u does not match file size %zu",
                 h.size_bytes, len);
        return -1;
    }
    if (h.header_size != VCN_HEADER_SIZE) {
        snprintf(err, errlen, "header size %u is not %u",
                 h.header_size, VCN_HEADER_SIZE);
        return -1;
    }
    if (h.payload_offset != VCN_PAYLOAD_OFFSET) {
        snprintf(err, errlen, "payload offset 0x%x is not 0x%x",
                 h.payload_offset, VCN_PAYLOAD_OFFSET);
        return -1;
    }
    if ((size_t)h.payload_offset + h.payload_size != len) {
        snprintf(err, errlen, "payload %u + offset %u does not match file size %zu",
                 h.payload_size, h.payload_offset, len);
        return -1;
    }

    if (out)
        *out = h;
    return 0;
}

int vcn_verify(const uint8_t *file, size_t len, char *err, size_t errlen)
{
    vcn_header h;
    uint32_t crc;

    if (vcn_parse(file, len, &h, err, errlen) != 0)
        return -1;

    crc = vcn_crc32(file + h.payload_offset, h.payload_size);
    if (crc != h.payload_crc) {
        snprintf(err, errlen, "payload CRC 0x%08x does not match header 0x%08x",
                 crc, h.payload_crc);
        return -1;
    }
    return 0;
}

int vcn_build(vcn_header *h, const uint8_t *payload, uint8_t **out,
              size_t *outlen, char *err, size_t errlen)
{
    uint8_t *file;
    size_t total;

    if (!h || !payload || !out || !outlen || h->payload_size == 0) {
        snprintf(err, errlen, "invalid build arguments");
        return -1;
    }

    total = VCN_HEADER_BYTES + (size_t)h->payload_size;
    if (total > 0xffffffffu) {
        snprintf(err, errlen, "payload is too large");
        return -1;
    }

    file = calloc(1, total);
    if (!file) {
        snprintf(err, errlen, "out of memory");
        return -1;
    }

    h->size_bytes     = (uint32_t)total;
    h->header_size    = VCN_HEADER_SIZE;
    h->payload_offset = VCN_PAYLOAD_OFFSET;
    h->payload_crc    = vcn_crc32(payload, h->payload_size);

    wr32(file + 0x00, h->size_bytes);
    wr32(file + 0x04, h->header_size);
    wr32(file + 0x08, h->version);
    wr32(file + 0x0c, h->variant);
    wr32(file + 0x10, h->ip_version);
    wr32(file + 0x14, h->payload_size);
    wr32(file + 0x18, h->payload_offset);
    wr32(file + 0x1c, h->payload_crc);
    memcpy(file + VCN_PAYLOAD_OFFSET, payload, h->payload_size);

    *out = file;
    *outlen = total;
    return 0;
}

/*
 * The PS5's SMU never answers the VCN firmware boot request and the runtime
 * SMU helper call. These two patches skip the wait and return from the
 * helper. The expected bytes are checked first so a different firmware
 * revision is never patched by mistake.
 */
static const struct {
    size_t offset;
    uint8_t before[3];
    size_t len;
    uint8_t after[3];
} ps5_patches[] = {
    { 0xfd2d,  { 0x16, 0xfe, 0x0e }, 3, { 0xf0, 0x20, 0x00 } },
    { 0x10977, { 0x8c, 0x28 },       2, { 0x3d, 0xf0 } },
};

int vcn_patch_ps5(uint8_t *file, size_t len, char *err, size_t errlen)
{
    vcn_header h;
    size_t i;

    if (vcn_parse(file, len, &h, err, errlen) != 0)
        return -1;

    for (i = 0; i < sizeof(ps5_patches) / sizeof(ps5_patches[0]); i++) {
        const size_t off = ps5_patches[i].offset;
        if (off + ps5_patches[i].len > len ||
            memcmp(file + off, ps5_patches[i].before, ps5_patches[i].len) != 0) {
            snprintf(err, errlen,
                     "unexpected instruction at 0x%zx; firmware revision differs",
                     off);
            return -1;
        }
    }

    for (i = 0; i < sizeof(ps5_patches) / sizeof(ps5_patches[0]); i++)
        memcpy(file + ps5_patches[i].offset, ps5_patches[i].after,
               ps5_patches[i].len);

    wr32(file + 0x1c, vcn_crc32(file + h.payload_offset, h.payload_size));
    return 0;
}
