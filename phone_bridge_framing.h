#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "phone_bridge_protocol.h"

/* Build a framed FPAI/1 request:
 *   "FPAI/1 REQ <id> <byte_count>\n<payload>"
 * Returns total bytes written, or 0 on invalid arguments / overflow.
 */
static inline size_t fpai_format_request(
    uint32_t req_id,
    const char* query,
    char* out_buf,
    size_t out_cap) {
    if(!query || !out_buf || out_cap == 0) return 0;
    size_t qlen = strlen(query);
    if(qlen > FLIPER_PHONE_MAX_QUERY) {
        return 0;
    }
    int hlen = snprintf(out_buf, out_cap, "FPAI/1 REQ %lu %lu\n", (unsigned long)req_id, (unsigned long)qlen);
    if(hlen <= 0 || (size_t)hlen + qlen >= out_cap) {
        out_buf[0] = '\0';
        return 0;
    }
    memcpy(out_buf + hlen, query, qlen);
    out_buf[hlen + qlen] = '\0';
    return (size_t)hlen + qlen;
}

/* Parse a strictly validated FPAI/1 response:
 *   "FPAI/1 RES <id> OK <byte_count>\n<payload>"
 *   "FPAI/1 RES <id> ERR <error_code>\n"
 * Returns true if the frame header matches expected_id and payload is valid.
 */
static inline bool fpai_parse_response(
    const char* raw,
    size_t raw_len,
    uint32_t expected_id,
    bool* out_is_ok,
    FliperPhoneError* out_err,
    char* out_payload,
    size_t out_cap) {
    if(!raw || !out_is_ok || !out_err || !out_payload || out_cap == 0) return false;
    *out_is_ok = false;
    *out_err = FliperPhoneErrorBadRequest;
    out_payload[0] = '\0';

    const char* nl = memchr(raw, '\n', raw_len);
    if(!nl) return false;

    size_t hlen = (size_t)(nl - raw);
    if(hlen == 0 || hlen >= 96) return false;

    char header[96];
    memcpy(header, raw, hlen);
    header[hlen] = '\0';

    const char* prefix = "FPAI/1 RES ";
    size_t plen = strlen(prefix);
    if(strncmp(header, prefix, plen) != 0) return false;

    char* p = header + plen;
    char* end = NULL;
    unsigned long rid = strtoul(p, &end, 10);
    if(end == p || *end != ' ') return false;
    if((uint32_t)rid != expected_id) return false;

    p = end + 1;
    if(strncmp(p, "OK ", 3) == 0) {
        p += 3;
        unsigned long byte_count = strtoul(p, &end, 10);
        if(end == p || *end != '\0') return false;
        if(byte_count > FLIPER_PHONE_MAX_RESPONSE || byte_count >= out_cap) return false;

        size_t body_avail = raw_len - (hlen + 1);
        if(body_avail != byte_count) return false;

        memcpy(out_payload, nl + 1, byte_count);
        out_payload[byte_count] = '\0';
        *out_is_ok = true;
        *out_err = FliperPhoneErrorNone;
        return true;
    }

    if(strncmp(p, "ERR ", 4) == 0) {
        p += 4;
        unsigned long code = strtoul(p, &end, 10);
        if(end == p || *end != '\0') return false;
        *out_is_ok = false;
        if(code <= (unsigned long)FliperPhoneErrorBusy) {
            *out_err = (FliperPhoneError)code;
        } else {
            *out_err = FliperPhoneErrorProvider;
        }
        return true;
    }

    return false;
}
