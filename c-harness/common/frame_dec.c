/* Multi-format frame decoder, FNV-1a64 frame hash, and RGB24 compositor.
 * Preserves legacy libmorton_dec.so exports (hash_frame64, decode_morton_rgba4444,
 * decode_and_compose_rgb24) and adds variable-size XRGB8888 & RGBA4444 helpers
 * for Gen2 (BIONZ XR) and Gen3 (BIONZ XR2) cameras.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static inline uint8_t div255_u8(uint32_t n)
{
    uint32_t t = n + 128u;
    return (uint8_t)((t + (t >> 8)) >> 8);
}

uint64_t hash_frame64(const uint8_t *src, size_t len)
{
    uint64_t h = UINT64_C(0xcbf29ce484222325);
    if (!src || len == 0u) return h;
    size_t n64 = len >> 3;
    for (size_t i = 0; i < n64; ++i) {
        uint64_t v;
        memcpy(&v, src + (i << 3), 8);
        h ^= v;
        h *= UINT64_C(0x100000001b3);
    }
    for (size_t i = n64 << 3; i < len; ++i) {
        h ^= (uint64_t)src[i];
        h *= UINT64_C(0x100000001b3);
    }
    return h;
}

void decode_morton_rgba4444(const uint8_t * restrict src, uint8_t * restrict dst_rgba)
{
    const size_t npixels = 640u * 480u;
    for (size_t i = 0; i < npixels; ++i) {
        uint16_t v16;
        memcpy(&v16, src + i * 2u, 2);
        uint32_t v = v16;
        size_t idx = i * 4u;
        dst_rgba[idx + 0] = (uint8_t)(((v >> 12) & 0xFu) * 17u);
        dst_rgba[idx + 1] = (uint8_t)(((v >> 8)  & 0xFu) * 17u);
        dst_rgba[idx + 2] = (uint8_t)(((v >> 4)  & 0xFu) * 17u);
        dst_rgba[idx + 3] = (uint8_t)((v         & 0xFu) * 17u);
    }
}

void compose_rgba4444_over_rgb24(const uint8_t * restrict src_4444,
                                 const uint8_t * restrict bg_rgb24,
                                 uint8_t * restrict out_rgb24,
                                 size_t npixels)
{
    for (size_t i = 0; i < npixels; ++i) {
        uint16_t v16;
        memcpy(&v16, src_4444 + i * 2u, 2);
        uint32_t v = v16;
        uint32_t a4 = v & 0xFu;
        size_t idx = i * 3u;
        if (a4 == 0u) {
            out_rgb24[idx + 0] = bg_rgb24[idx + 0];
            out_rgb24[idx + 1] = bg_rgb24[idx + 1];
            out_rgb24[idx + 2] = bg_rgb24[idx + 2];
        } else if (a4 == 15u) {
            out_rgb24[idx + 0] = (uint8_t)(((v >> 12) & 0xFu) * 17u);
            out_rgb24[idx + 1] = (uint8_t)(((v >> 8)  & 0xFu) * 17u);
            out_rgb24[idx + 2] = (uint8_t)(((v >> 4)  & 0xFu) * 17u);
        } else {
            uint32_t a = a4 * 17u;
            uint32_t inv = 255u - a;
            uint32_t fr = ((v >> 12) & 0xFu) * 17u;
            uint32_t fg = ((v >> 8)  & 0xFu) * 17u;
            uint32_t fb = ((v >> 4)  & 0xFu) * 17u;
            out_rgb24[idx + 0] = div255_u8(fr * a + (uint32_t)bg_rgb24[idx + 0] * inv);
            out_rgb24[idx + 1] = div255_u8(fg * a + (uint32_t)bg_rgb24[idx + 1] * inv);
            out_rgb24[idx + 2] = div255_u8(fb * a + (uint32_t)bg_rgb24[idx + 2] * inv);
        }
    }
}

void decode_and_compose_rgb24(const uint8_t * restrict src_4444,
                              const uint8_t * restrict bg_rgb24,
                              uint8_t * restrict out_rgb24)
{
    compose_rgba4444_over_rgb24(src_4444, bg_rgb24, out_rgb24, 640u * 480u);
}

/* Little-endian XRGB8888/ARGB8888: src[0]=B, src[1]=G, src[2]=R, src[3]=A.
 * Effective alpha: a = A ? A : ((R | G | B) ? 255 : 0). */
void decode_xrgb8888_to_rgba(const uint8_t * restrict src_xrgb,
                             uint8_t * restrict dst_rgba,
                             size_t npixels)
{
    for (size_t i = 0; i < npixels; ++i) {
        size_t idx = i * 4u;
        uint8_t b = src_xrgb[idx + 0];
        uint8_t g = src_xrgb[idx + 1];
        uint8_t r = src_xrgb[idx + 2];
        uint8_t a = src_xrgb[idx + 3];
        if (a == 0u && ((r | g | b) != 0u)) {
            a = 255u;
        }
        dst_rgba[idx + 0] = r;
        dst_rgba[idx + 1] = g;
        dst_rgba[idx + 2] = b;
        dst_rgba[idx + 3] = a;
    }
}

void compose_xrgb8888_to_rgb24(const uint8_t * restrict src_xrgb,
                               const uint8_t * restrict bg_rgb24,
                               uint8_t * restrict out_rgb24,
                               size_t npixels)
{
    for (size_t i = 0; i < npixels; ++i) {
        size_t sidx = i * 4u;
        size_t didx = i * 3u;
        uint32_t b = src_xrgb[sidx + 0];
        uint32_t g = src_xrgb[sidx + 1];
        uint32_t r = src_xrgb[sidx + 2];
        uint32_t a = src_xrgb[sidx + 3];
        if (a == 0u && ((r | g | b) != 0u)) {
            a = 255u;
        }
        if (a == 0u) {
            out_rgb24[didx + 0] = bg_rgb24[didx + 0];
            out_rgb24[didx + 1] = bg_rgb24[didx + 1];
            out_rgb24[didx + 2] = bg_rgb24[didx + 2];
        } else if (a == 255u) {
            out_rgb24[didx + 0] = (uint8_t)r;
            out_rgb24[didx + 1] = (uint8_t)g;
            out_rgb24[didx + 2] = (uint8_t)b;
        } else {
            uint32_t inv = 255u - a;
            out_rgb24[didx + 0] = div255_u8(r * a + (uint32_t)bg_rgb24[didx + 0] * inv);
            out_rgb24[didx + 1] = div255_u8(g * a + (uint32_t)bg_rgb24[didx + 1] * inv);
            out_rgb24[didx + 2] = div255_u8(b * a + (uint32_t)bg_rgb24[didx + 2] * inv);
        }
    }
}
