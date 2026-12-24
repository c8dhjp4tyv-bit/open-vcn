/* SPDX-License-Identifier: GPL-2.0-only */
/* VCN firmware container codec. */
#ifndef VCNFW_H
#define VCNFW_H

#include <stddef.h>
#include <stdint.h>

#define VCN_HEADER_BYTES   0x100u
#define VCN_HEADER_SIZE    0x20u
#define VCN_PAYLOAD_OFFSET 0x100u

/* Observed defaults for the navi10 VCN container. */
#define VCN_DEFAULT_VERSION    1u
#define VCN_DEFAULT_VARIANT    2u
#define VCN_DEFAULT_IP_VERSION 0x08118009u

typedef struct {
    uint32_t size_bytes;     /* offset 0x00: total file size */
    uint32_t header_size;    /* offset 0x04: header bytes (0x20) */
    uint32_t version;        /* offset 0x08: 1 */
    uint32_t variant;        /* offset 0x0c: 2 */
    uint32_t ip_version;     /* offset 0x10: 0x08118009 */
    uint32_t payload_size;   /* offset 0x14: bytes after the header */
    uint32_t payload_offset; /* offset 0x18: 0x100 */
    uint32_t payload_crc;    /* offset 0x1c: CRC-32 of the payload */
} vcn_header;

uint32_t vcn_crc32(const uint8_t *data, size_t len);

/* Parse and check the container geometry. Returns 0 on success. */
int vcn_parse(const uint8_t *file, size_t len, vcn_header *out,
              char *err, size_t errlen);

/* Parse and check the CRC too. Returns 0 on success. */
int vcn_verify(const uint8_t *file, size_t len, char *err, size_t errlen);

/* Build a complete container from a payload. Caller frees *out. */
int vcn_build(vcn_header *h, const uint8_t *payload, uint8_t **out,
              size_t *outlen, char *err, size_t errlen);

/* Apply the PS5 SMU-answer bypass to a container in place. */
int vcn_patch_ps5(uint8_t *file, size_t len, char *err, size_t errlen);

#endif
