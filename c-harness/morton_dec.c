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
    const uint64_t *p64 = (const uint64_t *)src;
    size_t n64 = len >> 3;
    for (size_t i = 0; i < n64; ++i) {
        uint64_t v;
        memcpy(&v, p64 + i, 8);
        h ^= v;
        h *= UINT64_C(0x100000001b3);
    }
    return h;
}

void decode_morton_rgba4444(const uint8_t * restrict src, uint8_t * restrict dst_rgba)
{
    const int npixels = 640 * 480;
    const uint16_t * restrict s16 = (const uint16_t *)src;
    for (int i = 0; i < npixels; ++i) {
        uint32_t v = s16[i];
        uint32_t idx = (uint32_t)i * 4u;
        dst_rgba[idx + 0] = (uint8_t)(((v >> 12) & 0xFu) * 17u);
        dst_rgba[idx + 1] = (uint8_t)(((v >> 8)  & 0xFu) * 17u);
        dst_rgba[idx + 2] = (uint8_t)(((v >> 4)  & 0xFu) * 17u);
        dst_rgba[idx + 3] = (uint8_t)((v         & 0xFu) * 17u);
    }
}

void decode_and_compose_rgb24(const uint8_t * restrict src_4444,
                              const uint8_t * restrict bg_rgb24,
                              uint8_t * restrict out_rgb24)
{
    const int npixels = 640 * 480;
    const uint16_t * restrict s16 = (const uint16_t *)src_4444;
    for (int i = 0; i < npixels; ++i) {
        uint32_t v = s16[i];
        uint32_t a4 = v & 0xFu;
        uint32_t idx = (uint32_t)i * 3u;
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
