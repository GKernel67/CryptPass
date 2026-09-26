/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/xfer.h"

#include <string.h>

#include "cp/crypto.h"

enum { XS_C = 0, XS_P, XS_HDR, XS_PAYLOAD, XS_CRC };

void cp_xfer_parser_init(cp_xfer_parser_t *p)
{
    memset(p, 0, sizeof(*p));
}

int cp_xfer_parse_byte(cp_xfer_parser_t *p, uint8_t b)
{
    switch (p->state) {
    case XS_C:
        if (b == 'C') p->state = XS_P;
        return 0;
    case XS_P:
        p->state = (b == 'P') ? XS_HDR : (b == 'C' ? XS_P : XS_C);
        p->have = 0;
        return 0;
    case XS_HDR:
        p->hdr[p->have++] = b;
        if (p->have == 4) {
            p->f.type = p->hdr[0];
            p->f.seq = p->hdr[1];
            p->f.len = cp_rd16(p->hdr + 2);
            p->have = 0;
            if (p->f.len > CP_XFER_MAX_PAYLOAD) {
                p->bad_frames++;
                p->state = XS_C;
                return 0;
            }
            p->state = p->f.len ? XS_PAYLOAD : XS_CRC;
        }
        return 0;
    case XS_PAYLOAD:
        p->f.payload[p->have++] = b;
        if (p->have == p->f.len) {
            p->have = 0;
            p->state = XS_CRC;
        }
        return 0;
    case XS_CRC:
        p->crc_bytes[p->have++] = b;
        if (p->have < 4) return 0;
        p->state = XS_C;
        p->have = 0;
        {
            uint32_t crc = cp_crc32(0, p->hdr, 4);
            crc = cp_crc32(crc, p->f.payload, p->f.len);
            if (crc != cp_rd32(p->crc_bytes)) {
                p->bad_frames++;
                return 0;
            }
        }
        return 1;
    default:
        p->state = XS_C;
        return 0;
    }
}

int cp_xfer_encode(uint8_t type, uint8_t seq, const uint8_t *payload, uint16_t len, uint8_t *out, size_t cap)
{
    if (len > CP_XFER_MAX_PAYLOAD || cap < (size_t)len + CP_XFER_OVERHEAD) return CP_ERR_ARG;
    out[0] = 'C';
    out[1] = 'P';
    out[2] = type;
    out[3] = seq;
    cp_wr16(out + 4, len);
    if (len) memcpy(out + 6, payload, len);
    uint32_t crc = cp_crc32(0, out + 2, 4u + len);
    cp_wr32(out + 6 + len, crc);
    return (int)(len + CP_XFER_OVERHEAD);
}
