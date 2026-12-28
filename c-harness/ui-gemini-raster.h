/* Fast ARMv7-TCG optimized Gemini software rasterizer (local copy for zve10-sim).
 * Adapted from chocotan/zve10-qemu (Copyright (c) 2026 chocotan, MIT License).
 * Preserves exact pixel math of zve10-qemu/source/ui/ui-gemini-raster.h while
 * eliminating per-pixel software double-precision FP, Morton bit-twiddling,
 * integer division, and redundant read-modify-writes on transparent/opaque pixels.
 */
#ifndef UI_GEMINI_RASTER_H
#define UI_GEMINI_RASTER_H
#include <math.h>

enum { UI_GEMINI_LINEAR, UI_GEMINI_MORTON_BOTTOM_UP, UI_GEMINI_MORTON_TOP_DOWN };
enum { UI_GEMINI_TEXTURE, UI_GEMINI_MULTIPLY, UI_GEMINI_ALPHA_MASK };
struct ui_gemini_rect { int16_t x, y, w, h; };
struct ui_gemini_surface {
    unsigned char *pixels;
    size_t capacity;
    unsigned width, height, stride, format, layout, filter; /* filter: 0 nearest, 1 linear */
};
struct ui_gemini_state {
    struct ui_gemini_rect viewport, scissor; /* scissor is native GL bottom-origin */
    uint32_t blend; /* native S+0x30: low RGB / high alpha */
    unsigned blend_enabled, scissor_enabled, rgb_write, alpha_write;
};

/* Precomputed Morton X offset LUT (in pixels within a tile-row) for x < 1024 */
static uint32_t ui_morton_x_lut[1024];
static const uint32_t ui_morton_y8_lut[8] = {0u, 2u, 8u, 10u, 32u, 34u, 40u, 42u};
static int ui_morton_lut_ready = 0;

static inline void ui_morton_ensure_lut(void)
{
    if (__builtin_expect(ui_morton_lut_ready, 1)) return;
    for (unsigned x = 0; x < 1024u; ++x) {
        unsigned zx = (x & 1u) | ((x & 2u) << 1) | ((x & 4u) << 2);
        ui_morton_x_lut[x] = ((x >> 3) << 6) + zx;
    }
    ui_morton_lut_ready = 1;
}

static inline uint32_t ui_morton_x_px(unsigned x)
{
    if (__builtin_expect(x < 1024u, 1)) return ui_morton_x_lut[x];
    return ((x >> 3) << 6) + ((x & 1u) | ((x & 2u) << 1) | ((x & 4u) << 2));
}

static inline size_t ui_gemini_row_base_px(const struct ui_gemini_surface *s, unsigned y)
{
    unsigned bpp = (s->format == 0) ? 2u : 1u;
    if (s->layout == UI_GEMINI_LINEAR)
        return (size_t)y * (s->stride / bpp);
    if (s->layout == UI_GEMINI_MORTON_BOTTOM_UP) y = s->height - 1u - y;
    unsigned tiles_per_row = s->stride / (8u * bpp);
    return ((size_t)(y >> 3) * tiles_per_row << 6) + ui_morton_y8_lut[y & 7u];
}

static inline int ui_gemini_span(const struct ui_gemini_surface *s, size_t *span)
{
    if (!s || !s->pixels || !s->width || !s->height || s->width > 8192 ||
        s->height > 8192 || (s->format != 0 && s->format != 3) ||
        s->layout > UI_GEMINI_MORTON_TOP_DOWN || s->filter > 1) return -5;
    unsigned bpp = s->format == 0 ? 2 : 1, rows = s->height;
    if (s->stride < s->width * bpp || s->stride > 8192 * bpp) return -5;
    if (s->layout != UI_GEMINI_LINEAR) {
        if (s->stride % (8*bpp) || (s->format==3 && s->layout!=UI_GEMINI_MORTON_TOP_DOWN)) return -5;
        rows = (rows + 7) & ~7u;
    }
    *span = (size_t)s->stride * rows;
    if (*span > 64u * 1024 * 1024 || s->capacity < *span ||
        (uintptr_t)s->pixels > UINTPTR_MAX - *span) return -5;
    return 0;
}

static inline size_t ui_gemini_offset(const struct ui_gemini_surface *s, unsigned x, unsigned y)
{
    unsigned bpp = (s->format == 0) ? 2u : 1u;
    if (s->layout == UI_GEMINI_LINEAR)
        return (size_t)y * s->stride + (size_t)x * bpp;
    if (s->layout == UI_GEMINI_MORTON_BOTTOM_UP) y = s->height - 1u - y;
    unsigned tiles_per_row = s->stride / (8u * bpp);
    size_t px_idx = ((size_t)(y >> 3) * tiles_per_row << 6) + ui_morton_y8_lut[y & 7u] + ui_morton_x_px(x);
    return px_idx * bpp;
}

static inline int ui_gemini_blend_valid(unsigned b)
{
    return !(b & ~0x70ffu) && (b >> 12) <= 2 &&
           ((b >> 4) & 15) <= 9 && (b & 15) <= 9;
}

static inline unsigned ui_gemini_factor(unsigned f, unsigned channel,
                                       const unsigned s[4], const unsigned d[4])
{
    switch (f) {
    case 0: return 0;
    case 1: return 255;
    case 2: return s[channel];
    case 3: return 255 - s[channel];
    case 4: return d[channel];
    case 5: return 255 - d[channel];
    case 6: return s[3];
    case 7: return 255 - s[3];
    case 8: return d[3];
    default: return 255 - d[3]; /* validated factor 9 */
    }
}

/* First pixel whose center is at/after edge; clamp before converting to int. */
static inline int ui_gemini_edge(double edge, unsigned limit)
{
    if (edge <= 0) return 0;
    if (edge >= limit) return (int)limit;
    int n = (int)edge;
    return n + (n + 0.5 < edge);
}

static inline uint16_t ui_pack_4444(unsigned r, unsigned g, unsigned b, unsigned a)
{
    return (uint16_t)(((r >> 4) << 12) | ((g >> 4) << 8) | ((b >> 4) << 4) | (a >> 4));
}

/* Blend one pixel into dst16[di] using generic validated GL blend state */
static inline void ui_gemini_blend_generic(uint16_t *dst_ptr, const unsigned c[4],
                                           const struct ui_gemini_state *state,
                                           unsigned b_rgb, unsigned b_a)
{
    if (!state->blend_enabled && state->rgb_write && state->alpha_write) {
        *dst_ptr = ui_pack_4444(c[0], c[1], c[2], c[3]);
        return;
    }
    unsigned dv = *dst_ptr;
    unsigned old[4] = {
        ((dv >> 12) & 15u) * 17u,
        ((dv >> 8)  & 15u) * 17u,
        ((dv >> 4)  & 15u) * 17u,
        (dv         & 15u) * 17u,
    };
    unsigned out[4];
    if (!state->blend_enabled) {
        out[0] = state->rgb_write ? c[0] : old[0];
        out[1] = state->rgb_write ? c[1] : old[1];
        out[2] = state->rgb_write ? c[2] : old[2];
        out[3] = state->alpha_write ? c[3] : old[3];
    } else {
        unsigned sf_rgb = (b_rgb >> 4) & 15u, df_rgb = b_rgb & 15u, op_rgb = b_rgb >> 12;
        unsigned sf_a   = (b_a   >> 4) & 15u, df_a   = b_a   & 15u, op_a   = b_a   >> 12;
        if (state->rgb_write) {
            for (unsigned i = 0; i < 3; ++i) {
                int a = (int)c[i]   * (int)ui_gemini_factor(sf_rgb, i, c, old);
                int d = (int)old[i] * (int)ui_gemini_factor(df_rgb, i, c, old);
                int n = (op_rgb == 0u) ? (a + d) : ((op_rgb == 1u) ? (a - d) : (d - a));
                out[i] = (n <= 0) ? 0u : ui_div255((unsigned)n);
            }
        } else {
            out[0] = old[0]; out[1] = old[1]; out[2] = old[2];
        }
        if (state->alpha_write) {
            int a = (int)c[3]   * (int)ui_gemini_factor(sf_a, 3, c, old);
            int d = (int)old[3] * (int)ui_gemini_factor(df_a, 3, c, old);
            int n = (op_a == 0u) ? (a + d) : ((op_a == 1u) ? (a - d) : (d - a));
            out[3] = (n <= 0) ? 0u : ui_div255((unsigned)n);
        } else {
            out[3] = old[3];
        }
    }
    *dst_ptr = ui_pack_4444(out[0], out[1], out[2], out[3]);
}

/* Blend one RGBA8888 source pixel onto RGBA4444 dst with SRC_OVER (non-premul: b_rgb==0x0067) */
static inline void ui_gemini_blend_srcover_np(uint16_t *dst_ptr, unsigned sr, unsigned sg, unsigned sb, unsigned sa,
                                              unsigned b_a)
{
    if (sa == 0u) return;
    if (sa == 255u) {
        *dst_ptr = ui_pack_4444(sr, sg, sb, 255u);
        return;
    }
    unsigned dv = *dst_ptr;
    unsigned inv = 255u - sa;
    unsigned dr = ((dv >> 12) & 15u) * 17u;
    unsigned dg = ((dv >> 8)  & 15u) * 17u;
    unsigned db = ((dv >> 4)  & 15u) * 17u;
    unsigned da = (dv         & 15u) * 17u;
    unsigned or_ = ui_div255(sr * sa + dr * inv);
    unsigned og  = ui_div255(sg * sa + dg * inv);
    unsigned ob  = ui_div255(sb * sa + db * inv);
    unsigned oa;
    if (b_a == 0x0017u) {
        oa = ui_div255(sa * 255u + da * inv);
    } else { /* 0x0067u */
        oa = ui_div255(sa * sa + da * inv);
    }
    *dst_ptr = ui_pack_4444(or_, og, ob, oa);
}

/* Blend one RGBA8888 source pixel onto RGBA4444 dst with premultiplied SRC_OVER (b_rgb==0x0017, b_a==0x0017) */
static inline void ui_gemini_blend_srcover_pm(uint16_t *dst_ptr, unsigned sr, unsigned sg, unsigned sb, unsigned sa)
{
    if (sa == 0u && (sr | sg | sb) == 0u) return;
    if (sa == 255u) {
        *dst_ptr = ui_pack_4444(sr, sg, sb, 255u);
        return;
    }
    unsigned dv = *dst_ptr;
    unsigned inv = 255u - sa;
    unsigned dr = ((dv >> 12) & 15u) * 17u;
    unsigned dg = ((dv >> 8)  & 15u) * 17u;
    unsigned db = ((dv >> 4)  & 15u) * 17u;
    unsigned da = (dv         & 15u) * 17u;
    unsigned or_ = ui_div255(sr * 255u + dr * inv);
    unsigned og  = ui_div255(sg * 255u + dg * inv);
    unsigned ob  = ui_div255(sb * 255u + db * inv);
    unsigned oa  = ui_div255(sa * 255u + da * inv);
    *dst_ptr = ui_pack_4444(or_, og, ob, oa);
}

static inline int ui_gemini_draw(struct ui_gemini_surface *dst,
                                 const struct ui_gemini_surface *src,
                                 const struct ui_gemini_state *state,
                                 const float matrix[16], const unsigned char color[4],
                                 const struct ui_gemini_rect *sr, unsigned mode,
                                 double x, double y, double w, double h)
{
    ui_morton_ensure_lut();
    size_t ds, ss = 0;
    if (ui_gemini_span(dst, &ds) || dst->format != 0 || !state || !matrix || !color ||
        !isfinite(x) || !isfinite(y) || !isfinite(w) || !isfinite(h) || w <= 0 || h <= 0 ||
        state->viewport.w <= 0 || state->viewport.h <= 0 ||
        state->blend_enabled > 1 || state->scissor_enabled > 1 ||
        state->rgb_write > 1 || state->alpha_write > 1 ||
        !ui_gemini_blend_valid(state->blend & 65535) ||
        !ui_gemini_blend_valid(state->blend >> 16) ||
        (state->scissor_enabled && (state->scissor.w < 0 || state->scissor.h < 0))) return -5;
    for (unsigned i = 0; i < 16; ++i) if (!isfinite(matrix[i])) return -5;
    if (matrix[0] <= 0 || matrix[5] <= 0 || matrix[1] != 0 || matrix[4] != 0) return -5;
    if (src) {
        if (ui_gemini_span(src, &ss) || !sr || sr->x < 0 || sr->y < 0 || sr->w <= 0 || sr->h <= 0 ||
            (unsigned)(sr->x + sr->w) > src->width || (unsigned)(sr->y + sr->h) > src->height ||
            mode > UI_GEMINI_ALPHA_MASK ||
            (src->format == 3 ? mode != UI_GEMINI_ALPHA_MASK : mode == UI_GEMINI_ALPHA_MASK)) return -5;
        uintptr_t d = (uintptr_t)dst->pixels, s = (uintptr_t)src->pixels;
        if (d <= s ? s - d < ds : d - s < ss) return -5;
    } else if (sr) return -5;

    double left = x * matrix[0] + matrix[12] + state->viewport.x;
    double top = y * matrix[5] + matrix[13] + state->viewport.y;
    double right = (x + w) * matrix[0] + matrix[12] + state->viewport.x;
    double bottom = (y + h) * matrix[5] + matrix[13] + state->viewport.y;
    if (!isfinite(left) || !isfinite(top) || !isfinite(right) || !isfinite(bottom) ||
        right <= left || bottom <= top) return -5;
    int x0 = ui_gemini_edge(left, dst->width), x1 = ui_gemini_edge(right, dst->width);
    int y0 = ui_gemini_edge(top, dst->height), y1 = ui_gemini_edge(bottom, dst->height);
    int cx = state->viewport.x, cy = state->viewport.y;
    int cr = cx + state->viewport.w, cb = cy + state->viewport.h;
    if (state->scissor_enabled) {
        int sx = state->scissor.x, sy = (int)dst->height - state->scissor.y - state->scissor.h;
        int srgt = sx + state->scissor.w, sbot = sy + state->scissor.h;
        if (cx < sx) cx = sx;
        if (cy < sy) cy = sy;
        if (cr > srgt) cr = srgt;
        if (cb > sbot) cb = sbot;
    }
    if (x0 < cx) x0 = cx;
    if (y0 < cy) y0 = cy;
    if (x1 > cr) x1 = cr;
    if (y1 > cb) y1 = cb;
    if (x0 >= x1 || y0 >= y1) return 0;

    uint16_t *dst16 = (uint16_t *)dst->pixels;
    const unsigned b_rgb = state->blend & 0xFFFFu;
    const unsigned b_a   = state->blend >> 16;
    const int dst_linear = (dst->layout == UI_GEMINI_LINEAR);

    /* ==================== FAST PATH 1: SOLID RECTANGLE (src == NULL) ==================== */
    if (!src) {
        const unsigned sc[4] = {color[0], color[1], color[2], color[3]};
        const uint16_t packed = ui_pack_4444(sc[0], sc[1], sc[2], sc[3]);
        if (!state->blend_enabled && state->rgb_write && state->alpha_write) {
            if (x0 == 0 && y0 == 0 && x1 == (int)dst->width && y1 == (int)dst->height &&
                dst->stride == dst->width * 2u && ((dst->height & 7u) == 0u || dst_linear)) {
                if (packed == 0u) {
                    memset(dst->pixels, 0, (size_t)dst->width * dst->height * 2u);
                } else {
                    uint32_t pair = (uint32_t)packed | ((uint32_t)packed << 16);
                    uint32_t *d32 = (uint32_t *)dst->pixels;
                    size_t n32 = ((size_t)dst->width * dst->height) >> 1;
                    for (size_t i = 0; i < n32; ++i) d32[i] = pair;
                }
                return 0;
            }
            for (int py = y0; py < y1; ++py) {
                uint16_t *drow = dst16 + ui_gemini_row_base_px(dst, (unsigned)py);
                if (dst_linear) {
                    for (int px = x0; px < x1; ++px) drow[px] = packed;
                } else {
                    for (int px = x0; px < x1; ++px) drow[ui_morton_x_px((unsigned)px)] = packed;
                }
            }
            return 0;
        }
        if (state->blend_enabled && state->rgb_write && state->alpha_write &&
            b_rgb == 0x0067u && (b_a == 0x0017u || b_a == 0x0067u)) {
            if (sc[3] == 0u) return 0;
            for (int py = y0; py < y1; ++py) {
                uint16_t *drow = dst16 + ui_gemini_row_base_px(dst, (unsigned)py);
                if (dst_linear) {
                    for (int px = x0; px < x1; ++px)
                        ui_gemini_blend_srcover_np(drow + px, sc[0], sc[1], sc[2], sc[3], b_a);
                } else {
                    for (int px = x0; px < x1; ++px)
                        ui_gemini_blend_srcover_np(drow + ui_morton_x_px((unsigned)px), sc[0], sc[1], sc[2], sc[3], b_a);
                }
            }
            return 0;
        }
        for (int py = y0; py < y1; ++py) {
            uint16_t *drow = dst16 + ui_gemini_row_base_px(dst, (unsigned)py);
            for (int px = x0; px < x1; ++px) {
                uint16_t *dp = dst_linear ? (drow + px) : (drow + ui_morton_x_px((unsigned)px));
                ui_gemini_blend_generic(dp, sc, state, b_rgb, b_a);
            }
        }
        return 0;
    }

    /* ==================== FAST PATH 2: 1:1 INTEGER-ALIGNED TEXTURED DRAW ====================
     * When left/top are integral and (right-left == sr->w) && (bottom-top == sr->h),
     * even bilinear filter (src->filter == 1) evaluates exact integer texel centers (fx=0, fy=0),
     * which is mathematically bit-identical to nearest-neighbor lookup at (sr->x + px - left, sr->y + py - top)!
     */
    const int i_left = (int)left, i_top = (int)top;
    const int is_1to1 = (left == (double)i_left) && (top == (double)i_top) &&
                        ((right - left) == (double)sr->w) && ((bottom - top) == (double)sr->h);
    const int src_linear = (src->layout == UI_GEMINI_LINEAR);
    const int color_white = (color[0] == 255u && color[1] == 255u && color[2] == 255u && color[3] == 255u);
    const int is_srcover_np = (state->blend_enabled && state->rgb_write && state->alpha_write &&
                               b_rgb == 0x0067u && (b_a == 0x0017u || b_a == 0x0067u));
    const int is_srcover_pm = (state->blend_enabled && state->rgb_write && state->alpha_write &&
                               b_rgb == 0x0017u && b_a == 0x0017u);
    const int is_opaque_write = (!state->blend_enabled && state->rgb_write && state->alpha_write);

    if (is_1to1) {
        const int off_x = sr->x - i_left;
        const int off_y = sr->y - i_top;

        /* 2A: RGBA4444 texture, untinted (color = white) -> LVGL canvas & UI sprites! */
        if (src->format == 0 && (mode == UI_GEMINI_TEXTURE || (mode == UI_GEMINI_MULTIPLY && color_white))) {
            const uint16_t *src16 = (const uint16_t *)src->pixels;
            if (is_opaque_write) {
                for (int py = y0; py < y1; ++py) {
                    const uint16_t *srow = src16 + ui_gemini_row_base_px(src, (unsigned)(py + off_y));
                    uint16_t *drow = dst16 + ui_gemini_row_base_px(dst, (unsigned)py);
                    if (src_linear && !dst_linear) {
                        for (int px = x0; px < x1; ++px)
                            drow[ui_morton_x_px((unsigned)px)] = srow[px + off_x];
                    } else if (!src_linear && !dst_linear) {
                        for (int px = x0; px < x1; ++px)
                            drow[ui_morton_x_px((unsigned)px)] = srow[ui_morton_x_px((unsigned)(px + off_x))];
                    } else {
                        for (int px = x0; px < x1; ++px) {
                            size_t si = src_linear ? (size_t)(px + off_x) : ui_morton_x_px((unsigned)(px + off_x));
                            size_t di = dst_linear ? (size_t)px : ui_morton_x_px((unsigned)px);
                            drow[di] = srow[si];
                        }
                    }
                }
                return 0;
            }
            if (is_srcover_np) {
                for (int py = y0; py < y1; ++py) {
                    const uint16_t *srow = src16 + ui_gemini_row_base_px(src, (unsigned)(py + off_y));
                    uint16_t *drow = dst16 + ui_gemini_row_base_px(dst, (unsigned)py);
                    for (int px = x0; px < x1; ++px) {
                        uint16_t sv = src_linear ? srow[px + off_x] : srow[ui_morton_x_px((unsigned)(px + off_x))];
                        unsigned a4 = sv & 15u;
                        if (a4 == 0u) continue;
                        uint16_t *dp = dst_linear ? (drow + px) : (drow + ui_morton_x_px((unsigned)px));
                        if (a4 == 15u) { *dp = sv; continue; }
                        ui_gemini_blend_srcover_np(dp, ((sv >> 12) & 15u) * 17u,
                                                   ((sv >> 8) & 15u) * 17u,
                                                   ((sv >> 4) & 15u) * 17u, a4 * 17u, b_a);
                    }
                }
                return 0;
            }
            if (is_srcover_pm) {
                for (int py = y0; py < y1; ++py) {
                    const uint16_t *srow = src16 + ui_gemini_row_base_px(src, (unsigned)(py + off_y));
                    uint16_t *drow = dst16 + ui_gemini_row_base_px(dst, (unsigned)py);
                    for (int px = x0; px < x1; ++px) {
                        uint16_t sv = src_linear ? srow[px + off_x] : srow[ui_morton_x_px((unsigned)(px + off_x))];
                        if (sv == 0u) continue;
                        uint16_t *dp = dst_linear ? (drow + px) : (drow + ui_morton_x_px((unsigned)px));
                        unsigned a4 = sv & 15u;
                        if (a4 == 15u) { *dp = sv; continue; }
                        ui_gemini_blend_srcover_pm(dp, ((sv >> 12) & 15u) * 17u,
                                                   ((sv >> 8) & 15u) * 17u,
                                                   ((sv >> 4) & 15u) * 17u, a4 * 17u);
                    }
                }
                return 0;
            }
        }

        /* 2B: A8 font glyph mask (src->format == 3, mode == UI_GEMINI_ALPHA_MASK) */
        if (src->format == 3 && is_srcover_np) {
            const unsigned cr_ = color[0], cg_ = color[1], cb_ = color[2], ca_ = color[3];
            if (ca_ == 0u) return 0;
            for (int py = y0; py < y1; ++py) {
                const unsigned char *srow = src->pixels + ui_gemini_row_base_px(src, (unsigned)(py + off_y));
                uint16_t *drow = dst16 + ui_gemini_row_base_px(dst, (unsigned)py);
                for (int px = x0; px < x1; ++px) {
                    unsigned ma = src_linear ? srow[px + off_x] : srow[ui_morton_x_px((unsigned)(px + off_x))];
                    if (ma == 0u) continue;
                    unsigned sa = (ca_ == 255u) ? ma : ui_div255(ma * ca_);
                    if (sa == 0u) continue;
                    uint16_t *dp = dst_linear ? (drow + px) : (drow + ui_morton_x_px((unsigned)px));
                    ui_gemini_blend_srcover_np(dp, cr_, cg_, cb_, sa, b_a);
                }
            }
            return 0;
        }

        /* 2C: General 1:1 fallback (tinted or uncommon GL blend) — still zero FP & LUT-indexed! */
        for (int py = y0; py < y1; ++py) {
            size_t sy_base = ui_gemini_row_base_px(src, (unsigned)(py + off_y));
            uint16_t *drow = dst16 + ui_gemini_row_base_px(dst, (unsigned)py);
            for (int px = x0; px < x1; ++px) {
                size_t sx_idx = sy_base + (src_linear ? (size_t)(px + off_x) : ui_morton_x_px((unsigned)(px + off_x)));
                unsigned c[4];
                if (src->format == 0) {
                    unsigned sv = ((const uint16_t *)src->pixels)[sx_idx];
                    c[0] = ((sv >> 12) & 15u) * 17u;
                    c[1] = ((sv >> 8)  & 15u) * 17u;
                    c[2] = ((sv >> 4)  & 15u) * 17u;
                    c[3] = (sv         & 15u) * 17u;
                } else {
                    c[0] = c[1] = c[2] = 255u;
                    c[3] = src->pixels[sx_idx];
                }
                if (mode == UI_GEMINI_ALPHA_MASK) {
                    c[0] = color[0]; c[1] = color[1]; c[2] = color[2];
                    c[3] = ui_div255(c[3] * color[3]);
                } else if (mode == UI_GEMINI_MULTIPLY && !color_white) {
                    c[0] = ui_div255(c[0] * color[0]);
                    c[1] = ui_div255(c[1] * color[1]);
                    c[2] = ui_div255(c[2] * color[2]);
                    c[3] = ui_div255(c[3] * color[3]);
                }
                uint16_t *dp = dst_linear ? (drow + px) : (drow + ui_morton_x_px((unsigned)px));
                ui_gemini_blend_generic(dp, c, state, b_rgb, b_a);
            }
        }
        return 0;
    }

    /* ==================== FAST PATH 3: SCALED TEXTURED DRAW (16.16 FIXED-POINT) ==================== */
    const double rw = right - left, rh = bottom - top;
    const int64_t du = (int64_t)(((double)sr->w / rw) * 65536.0);
    const int64_t dv = (int64_t)(((double)sr->h / rh) * 65536.0);
    const int64_t u_start = (int64_t)((((double)x0 + 0.5 - left) / rw) * (double)sr->w * 65536.0);
    const int64_t v_start = (int64_t)((((double)y0 + 0.5 - top)  / rh) * (double)sr->h * 65536.0);
    const int max_sx = (int)src->width - 1;
    const int max_sy = (int)src->height - 1;

    for (int py = y0; py < y1; ++py) {
        uint16_t *drow = dst16 + ui_gemini_row_base_px(dst, (unsigned)py);
        int64_t v_fp = v_start + (int64_t)(py - y0) * dv;
        if (!src->filter) {
            int iy = (int)(v_fp >> 16);
            if (iy < 0) iy = 0;
            if (iy >= sr->h) iy = sr->h - 1;
            size_t sy_base = ui_gemini_row_base_px(src, (unsigned)(sr->y + iy));
            int64_t u_fp = u_start;
            for (int px = x0; px < x1; ++px, u_fp += du) {
                int ix = (int)(u_fp >> 16);
                if (ix < 0) ix = 0;
                if (ix >= sr->w) ix = sr->w - 1;
                unsigned sx_u = (unsigned)(sr->x + ix);
                size_t si = sy_base + (src_linear ? (size_t)sx_u : ui_morton_x_px(sx_u));
                unsigned c[4];
                if (src->format == 0) {
                    unsigned sv = ((const uint16_t *)src->pixels)[si];
                    c[0] = ((sv >> 12) & 15u) * 17u;
                    c[1] = ((sv >> 8)  & 15u) * 17u;
                    c[2] = ((sv >> 4)  & 15u) * 17u;
                    c[3] = (sv         & 15u) * 17u;
                } else {
                    c[0] = c[1] = c[2] = 255u;
                    c[3] = src->pixels[si];
                }
                if (mode == UI_GEMINI_ALPHA_MASK) {
                    c[0] = color[0]; c[1] = color[1]; c[2] = color[2];
                    c[3] = ui_div255(c[3] * color[3]);
                } else if (mode == UI_GEMINI_MULTIPLY && !color_white) {
                    c[0] = ui_div255(c[0] * color[0]);
                    c[1] = ui_div255(c[1] * color[1]);
                    c[2] = ui_div255(c[2] * color[2]);
                    c[3] = ui_div255(c[3] * color[3]);
                }
                uint16_t *dp = dst_linear ? (drow + px) : (drow + ui_morton_x_px((unsigned)px));
                ui_gemini_blend_generic(dp, c, state, b_rgb, b_a);
            }
        } else {
            /* Integer 8-bit bilinear interpolation (zero per-pixel FP!) */
            int64_t ty_fp = ((int64_t)sr->y << 16) + v_fp - 32768;
            int ly = (int)(ty_fp >> 16);
            unsigned fy = (unsigned)((ty_fp >> 8) & 255u);
            unsigned ify = 256u - fy;
            int sy0 = ly < 0 ? 0 : (ly > max_sy ? max_sy : ly);
            int sy1 = (ly + 1) < 0 ? 0 : ((ly + 1) > max_sy ? max_sy : (ly + 1));
            size_t row0 = ui_gemini_row_base_px(src, (unsigned)sy0);
            size_t row1 = ui_gemini_row_base_px(src, (unsigned)sy1);
            int64_t tx_fp = ((int64_t)sr->x << 16) + u_start - 32768;
            for (int px = x0; px < x1; ++px, tx_fp += du) {
                int lx = (int)(tx_fp >> 16);
                unsigned fx = (unsigned)((tx_fp >> 8) & 255u);
                unsigned ifx = 256u - fx;
                int sx0 = lx < 0 ? 0 : (lx > max_sx ? max_sx : lx);
                int sx1 = (lx + 1) < 0 ? 0 : ((lx + 1) > max_sx ? max_sx : (lx + 1));
                size_t ox0 = src_linear ? (size_t)sx0 : ui_morton_x_px((unsigned)sx0);
                size_t ox1 = src_linear ? (size_t)sx1 : ui_morton_x_px((unsigned)sx1);
                unsigned c[4];
                if (src->format == 0) {
                    const uint16_t *s16 = (const uint16_t *)src->pixels;
                    unsigned v00 = s16[row0 + ox0], v10 = s16[row0 + ox1];
                    unsigned v01 = s16[row1 + ox0], v11 = s16[row1 + ox1];
                    if ((v00 | v10 | v01 | v11) == 0u && (is_srcover_np || is_srcover_pm)) continue;
                    unsigned w00 = ifx * ify, w10 = fx * ify, w01 = ifx * fy, w11 = fx * fy;
                    c[0] = ((((v00 >> 12) & 15u) * w00 + ((v10 >> 12) & 15u) * w10 +
                             ((v01 >> 12) & 15u) * w01 + ((v11 >> 12) & 15u) * w11) * 17u + 32768u) >> 16;
                    c[1] = ((((v00 >> 8)  & 15u) * w00 + ((v10 >> 8)  & 15u) * w10 +
                             ((v01 >> 8)  & 15u) * w01 + ((v11 >> 8)  & 15u) * w11) * 17u + 32768u) >> 16;
                    c[2] = ((((v00 >> 4)  & 15u) * w00 + ((v10 >> 4)  & 15u) * w10 +
                             ((v01 >> 4)  & 15u) * w01 + ((v11 >> 4)  & 15u) * w11) * 17u + 32768u) >> 16;
                    c[3] = (((v00         & 15u) * w00 + (v10         & 15u) * w10 +
                             (v01         & 15u) * w01 + (v11         & 15u) * w11) * 17u + 32768u) >> 16;
                } else {
                    unsigned a00 = src->pixels[row0 + ox0], a10 = src->pixels[row0 + ox1];
                    unsigned a01 = src->pixels[row1 + ox0], a11 = src->pixels[row1 + ox1];
                    if ((a00 | a10 | a01 | a11) == 0u && is_srcover_np) continue;
                    unsigned w00 = ifx * ify, w10 = fx * ify, w01 = ifx * fy, w11 = fx * fy;
                    c[0] = c[1] = c[2] = 255u;
                    c[3] = (a00 * w00 + a10 * w10 + a01 * w01 + a11 * w11 + 32768u) >> 16;
                }
                if (mode == UI_GEMINI_ALPHA_MASK) {
                    c[0] = color[0]; c[1] = color[1]; c[2] = color[2];
                    c[3] = ui_div255(c[3] * color[3]);
                } else if (mode == UI_GEMINI_MULTIPLY && !color_white) {
                    c[0] = ui_div255(c[0] * color[0]);
                    c[1] = ui_div255(c[1] * color[1]);
                    c[2] = ui_div255(c[2] * color[2]);
                    c[3] = ui_div255(c[3] * color[3]);
                }
                uint16_t *dp = dst_linear ? (drow + px) : (drow + ui_morton_x_px((unsigned)px));
                ui_gemini_blend_generic(dp, c, state, b_rgb, b_a);
            }
        }
    }
    return 0;
}

static inline int ui_gemini_rect(struct ui_gemini_surface *dst,
                                 const struct ui_gemini_surface *src,
                                 const struct ui_gemini_state *state,
                                 const float matrix[16], const unsigned char color[4],
                                 const struct ui_gemini_rect *sr,
                                 const struct ui_gemini_rect *dr, unsigned mode)
{
    if (!dr) return -5;
    return ui_gemini_draw(dst, src, state, matrix, color, sr, mode, dr->x, dr->y, dr->w, dr->h);
}

static inline int ui_gemini_quad(struct ui_gemini_surface *dst,
                                 const struct ui_gemini_surface *src,
                                 const struct ui_gemini_state *state,
                                 const float matrix[16], const unsigned char color[4],
                                 const struct ui_gemini_rect *sr, const float points[8], unsigned mode)
{
    if (!src || !points) return -5;
    for (unsigned i = 0; i < 8; ++i) if (!isfinite(points[i])) return -5;
    /* Native input order TL, BL, BR, TR, emitted as 0,1,3,2. */
    if (points[0] != points[2] || points[4] != points[6] ||
        points[1] != points[7] || points[3] != points[5]) return -5;
    return ui_gemini_draw(dst, src, state, matrix, color, sr, mode,
                          points[0], points[1], (double)points[6] - points[0],
                          (double)points[3] - points[1]);
}

static inline int ui_slow_clear_pixels(unsigned char *pixels, size_t span, const uint32_t scissor[4])
{
    if (!pixels || span < 640u * 480u * 2u || !scissor ||
        scissor[0] > 640u || scissor[1] > 480u ||
        scissor[2] > 640u - scissor[0] || scissor[3] > 480u - scissor[1]) return -5;
    if (!scissor[2] || !scissor[3]) return 0;

    /* Fast path: full-screen clear is just one memset! */
    if (scissor[0] == 0u && scissor[1] == 0u && scissor[2] == 640u && scissor[3] == 480u) {
        memset(pixels, 0, 640u * 480u * 2u);
        return 0;
    }

    ui_morton_ensure_lut();
    uint16_t *dst16 = (uint16_t *)pixels;
    const unsigned x0 = scissor[0], x1 = scissor[0] + scissor[2];
    const unsigned y0 = 480u - scissor[1] - scissor[3], y1 = 480u - scissor[1];
    for (unsigned py = y0; py < y1; ++py) {
        unsigned sy = 479u - py;
        uint16_t *drow = dst16 + (((size_t)(sy >> 3) * 80u) << 6) + ui_morton_y8_lut[sy & 7u];
        unsigned px = x0;
        /* Fast 8-pixel tile-aligned zeroing */
        while (px < x1 && (px & 7u)) {
            drow[ui_morton_x_lut[px]] = 0u;
            ++px;
        }
        while (px + 8u <= x1) {
            uint32_t *t = (uint32_t *)(drow + ((px >> 3) << 6));
            t[0] = 0u;
            t[2] = 0u;
            t[8] = 0u;
            t[10] = 0u;
            px += 8u;
        }
        while (px < x1) {
            drow[ui_morton_x_lut[px]] = 0u;
            ++px;
        }
    }
    return 0;
}
#endif
