/* Fast unrolled 32-bit Morton-to-linear present copy (parameterized for Gen1 Astra).
 * Adapted from chocotan/zve10-qemu (Copyright (c) 2026 chocotan, MIT License).
 */
#ifndef UI_PRESENT_H
#define UI_PRESENT_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define UI_PRESENT_BYTES (640u * 480u * 2u)

#ifndef SIM_GEN1_SURFACE_PHYS_START
#define SIM_GEN1_SURFACE_PHYS_START 0x20000000u
#endif

#ifndef SIM_GEN1_SURFACE_PHYS_END
#define SIM_GEN1_SURFACE_PHYS_END   0x28000000u
#endif

static inline size_t ui_present_span(const void *params)
{
    uint32_t p[14];
    if (!params) return 0;
    memcpy(p, params, sizeof p);
    if (p[0] < SIM_GEN1_SURFACE_PHYS_START || p[0] > SIM_GEN1_SURFACE_PHYS_END - UI_PRESENT_BYTES ||
        p[1] < SIM_GEN1_SURFACE_PHYS_START || p[1] > SIM_GEN1_SURFACE_PHYS_END - UI_PRESENT_BYTES ||
        ((uint64_t)p[0] + UI_PRESENT_BYTES > p[1] &&
         (uint64_t)p[1] + UI_PRESENT_BYTES > p[0])) return 0;
    const uint32_t expected[12] = {0,4,0,0x4401,640,480,640,480,0,0,640,480};
    return memcmp(p + 2, expected, sizeof expected) ? 0 : UI_PRESENT_BYTES;
}

static inline int ui_present_copy(unsigned char *dst, size_t ds,
                                  const unsigned char *src, size_t ss, const void *params)
{
    size_t span = ui_present_span(params);
    uintptr_t d = (uintptr_t)dst, s = (uintptr_t)src;
    if (!span || !dst || !src || ds < span || ss < span ||
        (d <= s ? s - d < span : d - s < span)) return -5;

    static const uint32_t y_z_u32[8] = {0u, 1u, 4u, 5u, 16u, 17u, 20u, 21u};

    if (((d | s) & 3u) == 0u) {
        const uint32_t *src32 = (const uint32_t *)src;
        uint32_t *dst32 = (uint32_t *)dst;
        for (unsigned y = 0; y < 480u; ++y) {
            unsigned sy = 479u - y;
            const uint32_t *tile_row = src32 + ((sy >> 3) * 80u * 32u) + y_z_u32[sy & 7u];
            for (unsigned tx = 0; tx < 80u; ++tx, tile_row += 32u, dst32 += 4u) {
                dst32[0] = tile_row[0];
                dst32[1] = tile_row[2];
                dst32[2] = tile_row[8];
                dst32[3] = tile_row[10];
            }
        }
        return 0;
    }

    for (unsigned y = 0; y < 480u; ++y) {
        unsigned sy = 479u - y;
        unsigned yz = ((sy & 1u) << 1) | ((sy & 2u) << 2) | ((sy & 4u) << 3);
        const unsigned char *tile_row = src + ((sy >> 3) * 80u * 128u) + yz * 2u;
        unsigned char *drow = dst + y * 1280u;
        for (unsigned tx = 0; tx < 80u; ++tx, tile_row += 128u, drow += 16u) {
            memcpy(drow + 0,  tile_row + 0,  4);
            memcpy(drow + 4,  tile_row + 8,  4);
            memcpy(drow + 8,  tile_row + 32, 4);
            memcpy(drow + 12, tile_row + 40, 4);
        }
    }
    return 0;
}

#define UI_RANGE_CLEAR_MAX_BYTES (16u * 1024u * 1024u)

static inline size_t ui_range_clear_span(const void *record)
{
    uint32_t p[19];
    if (!record) return 0;
    memcpy(p, record, sizeof p);
    if (p[1] != 3u || p[18] != 0x0f100001u || (p[15] & 7u) || (p[16] & 7u) ||
        p[15] < SIM_GEN1_SURFACE_PHYS_START || p[16] > SIM_GEN1_SURFACE_PHYS_END ||
        p[16] <= p[15]) return 0;
    size_t span = (size_t)(p[16] - p[15]);
    if (span > UI_RANGE_CLEAR_MAX_BYTES) return 0;
    return span;
}

static inline int ui_range_clear(unsigned char *dst, size_t ds, const void *record)
{
    size_t span = ui_range_clear_span(record);
    if (!span || !dst || ds < span) return -5;
    uint32_t pat = 0u;
    memcpy(&pat, (const unsigned char *)record + 17u * 4u, 4);
    if (pat == 0u) {
        memset(dst, 0, span);
    } else if (((uintptr_t)dst & 3u) == 0u) {
        uint32_t *d32 = (uint32_t *)dst;
        size_t words = span / 4u;
        for (size_t i = 0; i < words; ++i) d32[i] = pat;
    } else {
        for (size_t off = 0; off < span; off += 4u) memcpy(dst + off, &pat, 4);
    }
    return 0;
}

static inline uint32_t ui_present_take_completion(long *pending_tid, long tid, unsigned engine)
{
    if (engine != 2 || !*pending_tid || *pending_tid != tid) return 0;
    *pending_tid = 0;
    return 0x40000000u;
}
#endif
