/* Standalone zero-dependency strict Base64 codec with 256-byte LUT. */
#ifndef SIM_B64_H
#define SIM_B64_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

/* 0..63 = valid symbol, -1 = invalid, -2 = '=', -3 = ASCII whitespace */
static const int8_t sim_b64_dec_lut[256] = {
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-3,-3,-1,-1,-3,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -3,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
    52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-2,-1,-1,
    -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
    15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
    -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
    41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
};

static inline size_t sim_b64_encode(const unsigned char *in, size_t in_len, char *out, size_t out_cap)
{
    static const char tbl[65] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (!out || out_cap == 0) return 0;
    if (!in && in_len > 0) {
        out[0] = '\0';
        return 0;
    }
    size_t o = 0;
    for (size_t i = 0; i < in_len && o + 4 < out_cap; i += 3) {
        uint32_t v = ((uint32_t)in[i]) << 16;
        if (i + 1 < in_len) v |= ((uint32_t)in[i + 1]) << 8;
        if (i + 2 < in_len) v |= (uint32_t)in[i + 2];
        out[o++] = tbl[(v >> 18) & 0x3Fu];
        out[o++] = tbl[(v >> 12) & 0x3Fu];
        out[o++] = (i + 1 < in_len) ? tbl[(v >> 6) & 0x3Fu] : '=';
        out[o++] = (i + 2 < in_len) ? tbl[v & 0x3Fu] : '=';
    }
    out[o] = '\0';
    return o;
}

/* Strict Base64 decoder:
 * - Rejects invalid characters, truncated quanta, illegal '=' positions ('====',
 *   '=AAA', 'A===', 'AA=A'), trailing non-whitespace after padding, and out_cap overflow.
 */
static inline ssize_t sim_b64_decode(const char *in, unsigned char *out, size_t out_cap)
{
    if (!in || (!out && out_cap > 0)) return -1;
    size_t o = 0;
    int seen_pad = 0;
    const unsigned char *p = (const unsigned char *)in;

    for (;;) {
        while (*p && sim_b64_dec_lut[*p] == -3) ++p;
        if (!*p) break;
        if (seen_pad) return -1;

        int8_t d[4];
        for (int k = 0; k < 4; ++k) {
            if (!*p) return -1;
            int8_t v = sim_b64_dec_lut[*p++];
            if (v == -1 || v == -3) return -1;
            d[k] = v;
        }

        if (d[0] < 0 || d[1] < 0) return -1; /* '=' forbidden in positions 0 or 1 */

        size_t need;
        uint32_t w;
        if (d[2] == -2) {
            if (d[3] != -2) return -1; /* 'AA=A' invalid */
            seen_pad = 1;
            need = 1;
            w = ((uint32_t)d[0] << 18) | ((uint32_t)d[1] << 12);
        } else if (d[3] == -2) {
            seen_pad = 1;
            need = 2;
            w = ((uint32_t)d[0] << 18) | ((uint32_t)d[1] << 12) | ((uint32_t)d[2] << 6);
        } else {
            need = 3;
            w = ((uint32_t)d[0] << 18) | ((uint32_t)d[1] << 12) | ((uint32_t)d[2] << 6) | (uint32_t)d[3];
        }

        if (o + need > out_cap || !out) return -1;
        out[o++] = (unsigned char)((w >> 16) & 0xFFu);
        if (need >= 2) out[o++] = (unsigned char)((w >> 8) & 0xFFu);
        if (need >= 3) out[o++] = (unsigned char)(w & 0xFFu);
    }
    return (ssize_t)o;
}

#endif
