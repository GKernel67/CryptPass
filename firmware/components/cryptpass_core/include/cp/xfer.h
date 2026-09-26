/*
 * USB transfer protocol framing (ARCHITECTURE.md §9, SECURITY.md §7).
 *
 *   'C' 'P' | type u8 | seq u8 | len u16 LE | payload[len] | crc32 u32 LE
 *   crc32 covers type..payload. len <= CP_XFER_MAX_PAYLOAD.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/cp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CP_XFER_MAX_PAYLOAD 4096u
#define CP_XFER_OVERHEAD 10u

enum {
    /* host -> device */
    CP_X_HELLO = 0x01,
    CP_X_EXPORT_BEGIN = 0x10,
    CP_X_IMPORT_BEGIN = 0x20, /* u32 size, sha256[32] */
    CP_X_IMPORT_CHUNK = 0x21,
    CP_X_IMPORT_END = 0x22,
    CP_X_FW_BEGIN = 0x30,     /* u32 size, sha256[32], version string */
    CP_X_FW_CHUNK = 0x31,
    CP_X_FW_END = 0x32,
    CP_X_ABORT = 0x7F,
    /* device -> host */
    CP_X_HELLO_RSP = 0x81,
    CP_X_EXPORT_INFO = 0x90,
    CP_X_EXPORT_CHUNK = 0x91,
    CP_X_EXPORT_END = 0x92,   /* sha256[32] of exported bytes */
    CP_X_OK = 0xA0,
    CP_X_ERROR = 0xA1,        /* i32 code, message */
    CP_X_WAIT = 0xA2,         /* waiting for on-device confirmation */
    CP_X_DENIED = 0xA3,
};

typedef struct {
    uint8_t type;
    uint8_t seq;
    uint16_t len;
    uint8_t payload[CP_XFER_MAX_PAYLOAD];
} cp_xfer_frame_t;

typedef struct {
    int state;
    uint32_t have;
    uint8_t hdr[6];
    uint8_t crc_bytes[4];
    uint32_t bad_frames;
    cp_xfer_frame_t f;
} cp_xfer_parser_t;

void cp_xfer_parser_init(cp_xfer_parser_t *p);
/* Feed one byte. Returns 1 when a valid frame is complete in p->f, 0 otherwise.
 * Invalid frames are dropped (resynchronises on the next 'C','P'). */
int cp_xfer_parse_byte(cp_xfer_parser_t *p, uint8_t b);
/* Encode a frame into out (cap >= len + CP_XFER_OVERHEAD). Returns total length or error. */
int cp_xfer_encode(uint8_t type, uint8_t seq, const uint8_t *payload, uint16_t len, uint8_t *out, size_t cap);

#ifdef __cplusplus
}
#endif
