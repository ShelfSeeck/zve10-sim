/* Fast CPU subset of the ARM32 DMP ABI (local optimized copy for zve10-sim).
 * Adapted from chocotan/zve10-qemu (Copyright (c) 2026 chocotan, MIT License).
 */
#ifndef UI_RASTER_H
#define UI_RASTER_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static inline uint16_t ui_u16(const void *v) { uint16_t n; memcpy(&n, v, 2); return n; }
static inline uint32_t ui_u32(const void *v) { uint32_t n; memcpy(&n, v, 4); return n; }
static inline int ui_s16(const void *v) { return (int16_t)ui_u16(v); }
static inline unsigned ui_bpp(unsigned f) { return f == 0 ? 2 : (f == 3 ? 1 : (f == 1 || f == 7 ? 4 : 0)); }

/* Bit-exact to (n + 127) / 255 clamped to [0, 255] with zero integer division. */
static inline unsigned ui_div255(unsigned n)
{
    if (n >= 65025u) return 255u;
    unsigned t = n + 128u;
    return (t + (t >> 8)) >> 8;
}

static inline unsigned ui_scale(unsigned x, unsigned a)
{
    return ui_div255(x * a);
}

static inline int ui_surface(const unsigned char *p, size_t *span)
{
    unsigned w = ui_u16(p + 4), h = ui_u16(p + 6), bpp = ui_bpp(ui_u32(p + 16));
    if (!w || !h || w > 8192 || h > 8192 || !bpp || ui_u32(p + 20)) return -5;
    *span = (size_t)w * h * bpp;
    return *span <= 64 * 1024 * 1024 ? 0 : -5;
}

static inline void ui_pixel_get(const unsigned char *p, unsigned f, unsigned c[4])
{
    if (f == 0) {
        unsigned n = ui_u16(p);
        c[0] = ((n >> 12) & 15u) * 17u;
        c[1] = ((n >> 8)  & 15u) * 17u;
        c[2] = ((n >> 4)  & 15u) * 17u;
        c[3] = (n         & 15u) * 17u;
    } else if (f == 3) {
        c[0] = c[1] = c[2] = 255u; c[3] = p[0];
    } else if (f == 1) {
        c[0] = p[3]; c[1] = p[2]; c[2] = p[1]; c[3] = p[0];
    } else {
        c[0] = p[0]; c[1] = p[1]; c[2] = p[2]; c[3] = p[3];
    }
}

static inline void ui_pixel_put(unsigned char *p, unsigned f, const unsigned c[4])
{
    if (f == 0) {
        uint16_t n = (uint16_t)(((c[0] >> 4) << 12) | ((c[1] >> 4) << 8) |
                                ((c[2] >> 4) << 4)  |  (c[3] >> 4));
        memcpy(p, &n, 2);
    } else if (f == 1) {
        p[3] = (unsigned char)c[0]; p[2] = (unsigned char)c[1];
        p[1] = (unsigned char)c[2]; p[0] = (unsigned char)c[3];
    } else {
        p[0] = (unsigned char)c[0]; p[1] = (unsigned char)c[1];
        p[2] = (unsigned char)c[2]; p[3] = (unsigned char)c[3];
    }
}

static inline void ui_composite(unsigned char *dst, unsigned fmt, const unsigned c[4], unsigned opacity, unsigned mode)
{
    unsigned factor = mode ? ui_scale(c[3], opacity) : opacity;
    if (factor == 255u && opacity == 255u) {
        ui_pixel_put(dst, fmt, c);
        return;
    }
    if (factor == 0u && opacity == 0u) {
        return;
    }
    unsigned old[4], out[4];
    ui_pixel_get(dst, fmt, old);
    unsigned inv = 255u - factor;
    out[0] = ui_scale(c[0], factor) + ui_scale(old[0], inv);
    out[1] = ui_scale(c[1], factor) + ui_scale(old[1], inv);
    out[2] = ui_scale(c[2], factor) + ui_scale(old[2], inv);
    out[3] = ui_scale(c[3], opacity) + ui_scale(old[3], inv);
    if (out[0] > 255u) out[0] = 255u;
    if (out[1] > 255u) out[1] = 255u;
    if (out[2] > 255u) out[2] = 255u;
    if (out[3] > 255u) out[3] = 255u;
    ui_pixel_put(dst, fmt, out);
}

static int ui_fill(unsigned char *dst, size_t capacity, const unsigned char *p)
{
    size_t span;
    unsigned fmt = ui_u32(p + 16), bpp = ui_bpp(fmt), sw = ui_u16(p + 4), sh = ui_u16(p + 6);
    int x = ui_s16(p + 8), y = ui_s16(p + 10), w = ui_s16(p + 12), h = ui_s16(p + 14);
    unsigned mode = ui_u32(p + 36);
    if (ui_surface(p, &span) || capacity < span || fmt == 3 || w <= 0 || h <= 0 || mode > 1 || ui_u32(p + 24)) return -5;
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > (int)sw ? (int)sw : x + w, y1 = y + h > (int)sh ? (int)sh : y + h;
    if (x0 >= x1 || y0 >= y1) return 0;

    const unsigned c[4] = {p[28], p[29], p[30], p[31]};
    const unsigned opacity = p[32];
    const unsigned factor = mode ? ui_scale(c[3], opacity) : opacity;

    /* Fast path: opaque solid fill */
    if (factor == 255u && opacity == 255u) {
        if (fmt == 0) {
            uint16_t packed = (uint16_t)(((c[0] >> 4) << 12) | ((c[1] >> 4) << 8) |
                                         ((c[2] >> 4) << 4)  |  (c[3] >> 4));
            if (packed == 0u && x0 == 0 && x1 == (int)sw) {
                memset(dst + (size_t)y0 * sw * 2u, 0, (size_t)(y1 - y0) * sw * 2u);
                return 0;
            }
            for (int j = y0; j < y1; ++j) {
                uint16_t *row = (uint16_t *)(dst + ((size_t)j * sw + (size_t)x0) * 2u);
                int cnt = x1 - x0;
                for (int i = 0; i < cnt; ++i) row[i] = packed;
            }
            return 0;
        }
        unsigned char pix[4];
        ui_pixel_put(pix, fmt, c);
        uint32_t packed32;
        memcpy(&packed32, pix, 4);
        for (int j = y0; j < y1; ++j) {
            uint32_t *row = (uint32_t *)(dst + ((size_t)j * sw + (size_t)x0) * 4u);
            int cnt = x1 - x0;
            for (int i = 0; i < cnt; ++i) row[i] = packed32;
        }
        return 0;
    }

    for (int j = y0; j < y1; ++j) {
        unsigned char *row = dst + ((size_t)j * sw + (size_t)x0) * bpp;
        for (int i = x0; i < x1; ++i, row += bpp) {
            ui_composite(row, fmt, c, opacity, mode);
        }
    }
    return 0;
}

static int ui_blit(unsigned char *dst, size_t dc, const unsigned char *src, size_t sc, const unsigned char *p)
{
    size_t ss, ds;
    const unsigned char *d = p + 24;
    unsigned sf = ui_u32(p + 16), df = ui_u32(d + 24), sb = ui_bpp(sf), db = ui_bpp(df);
    /* Destination surface's format/layout are at +0x30/+0x34, unlike source +0x10/+0x14. */
    unsigned char descriptor[24];
    memcpy(descriptor, d, 8); memcpy(descriptor + 16, p + 48, 8);
    if (ui_surface(p, &ss) || ui_surface(descriptor, &ds) || dc < ds || sc < ss || df == 3) return -5;
    unsigned sw = ui_u16(p + 4), sh = ui_u16(p + 6), dw = ui_u16(d + 4), dh = ui_u16(d + 6);
    int sx = ui_s16(p + 8), sy = ui_s16(p + 10), rw = ui_s16(p + 12), rh = ui_s16(p + 14);
    int dx = ui_s16(p + 32), dy = ui_s16(p + 34), ow = ui_s16(p + 36), oh = ui_s16(p + 38);
    int cx = ui_s16(p + 40), cy = ui_s16(p + 42), cw = ui_s16(p + 44), ch = ui_s16(p + 46);
    unsigned flags = ui_u32(p + 144), mode = ui_u32(p + 68);
    /* shortcut: no tiled/linear-sampled, pivoted, rotated or inverted surfaces; add only from captured fixtures. */
    if (sx < 0 || sy < 0 || rw <= 0 || rh <= 0 || sx + rw > (int)sw || sy + rh > (int)sh ||
        ow <= 0 || oh <= 0 || cw <= 0 || ch <= 0 || mode > 1 || (flags & ~15u) || ui_u32(p + 56) ||
        ui_u32(p + 72) || ui_u32(p + 76) || ui_u16(p + 80) || (sf == 0 && df != 0 && ui_u32(p + 140) != 0x3f800000)) return -5;
    int x0 = dx > cx ? dx : cx, y0 = dy > cy ? dy : cy;
    int x1 = dx + ow < cx + cw ? dx + ow : cx + cw, y1 = dy + oh < cy + ch ? dy + oh : cy + ch;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)dw) x1 = dw;
    if (y1 > (int)dh) y1 = dh;
    if (x0 >= x1 || y0 >= y1) return 0;

    unsigned opacity = p[60];
    int unscaled = (rw == ow && rh == oh);

    /* Fast path: 1:1 same-format opaque copy without channel overrides */
    if (unscaled && sf == df && flags == 0u && opacity == 255u && mode == 0u) {
        size_t row_bytes = (size_t)(x1 - x0) * db;
        for (int y = y0; y < y1; ++y) {
            int iy = sy + (y - dy);
            int ix = sx + (x0 - dx);
            memcpy(dst + ((size_t)y * dw + (size_t)x0) * db,
                   src + ((size_t)iy * sw + (size_t)ix) * sb,
                   row_bytes);
        }
        return 0;
    }

    if (unscaled) {
        for (int y = y0; y < y1; ++y) {
            int iy = sy + (y - dy);
            const unsigned char *srow = src + ((size_t)iy * sw + (size_t)(sx + x0 - dx)) * sb;
            unsigned char *drow = dst + ((size_t)y * dw + (size_t)x0) * db;
            for (int x = x0; x < x1; ++x, srow += sb, drow += db) {
                unsigned c[4];
                ui_pixel_get(srow, sf, c);
                if (flags) {
                    if (flags & 8u) c[0] = p[61];
                    if (flags & 4u) c[1] = p[62];
                    if (flags & 2u) c[2] = p[63];
                    if (flags & 1u) c[3] = p[64];
                }
                ui_composite(drow, df, c, opacity, mode);
            }
        }
        return 0;
    }

    for (int y = y0; y < y1; ++y) {
        int iy = sy + (int)((int64_t)(y - dy) * rh / oh);
        const unsigned char *sbase = src + (size_t)iy * sw * sb;
        unsigned char *drow = dst + ((size_t)y * dw + (size_t)x0) * db;
        for (int x = x0; x < x1; ++x, drow += db) {
            int ix = sx + (int)((int64_t)(x - dx) * rw / ow);
            unsigned c[4];
            ui_pixel_get(sbase + (size_t)ix * sb, sf, c);
            if (flags) {
                if (flags & 8u) c[0] = p[61];
                if (flags & 4u) c[1] = p[62];
                if (flags & 2u) c[2] = p[63];
                if (flags & 1u) c[3] = p[64];
            }
            ui_composite(drow, df, c, opacity, mode);
        }
    }
    return 0;
}
#endif
