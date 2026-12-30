/* Fast Gemini CPU backend for Gen1 Astra models (uses persistent /dev/mem cache).
 * Adapted from chocotan/zve10-qemu (Copyright (c) 2026 chocotan, MIT License).
 */
#ifndef UI_GEMINI_BACKEND_H
#define UI_GEMINI_BACKEND_H

#ifndef GEMINI_CPU_NATIVE
#define GEMINI_CPU_NATIVE(offset) (object_base + (offset))
#endif

#ifndef SIM_GEN1_SURFACE_PHYS_START
#define SIM_GEN1_SURFACE_PHYS_START 0x20000000u
#endif

#ifndef SIM_GEN1_SURFACE_PHYS_END
#define SIM_GEN1_SURFACE_PHYS_END   0x28000000u
#endif

#ifndef SIM_GEN1_GEMINI_THREAD_FN
#define SIM_GEN1_GEMINI_THREAD_FN   0x7bbb31u
#define SIM_GEN1_GEMINI_CTX_FN      0x7bbbe1u
#define SIM_GEN1_GEMINI_SURF_FN     0x7bbc21u
#define SIM_GEN1_GEMINI_TEX_VPTR    0x13bf150u
#define SIM_GEN1_GEMINI_BMP_VPTR    0x13ba5a0u
#define SIM_GEN1_GEMINI_STATE_VPTR  0x13bf2e0u
#define SIM_GEN1_GEMINI_FINISH_FN   0x7c0d31u
#define SIM_GEN1_GEMINI_LOCK_FN     0x69b901u
#define SIM_GEN1_GEMINI_UNLOCK_FN   0x69b29du
#endif

static inline uint32_t gemini_read32(uintptr_t p, unsigned offset)
{
    uint32_t value;
    memcpy(&value, (const void *)(p + offset), sizeof value);
    return value;
}

static void gemini_cpu_skip(const char *detail, uintptr_t value)
{
    static uint32_t skip_count = 0u;
    uint32_t n = __sync_add_and_fetch(&skip_count, 1u);
    if (n <= 16u || (n & (n - 1u)) == 0u) {
        record(detail, value);
    }
}

#if defined(SIM_GEN1_SLOW_CLEAR) && SIM_GEN1_SLOW_CLEAR != 0
static __attribute__((noreturn)) void gemini_cpu_unsupported(const char *detail, uintptr_t value)
{
    record_fatal(detail, value);
    record_fatal("GEMINI.cpu.UNSUPPORTED", value);
    _exit(71);
}
#endif

static inline int gemini_cpu_pointer(uintptr_t p, size_t span)
{
    return p >= 4096 && span <= UINT32_MAX && p <= UINT32_MAX - span;
}

static inline int gemini_cpu_empty(uintptr_t r)
{
    return gemini_cpu_pointer(r, 0x64) && !gemini_read32(r, 0x4c) &&
           !gemini_read32(r, 0x58) && !ui_u16((void *)(r + 0x62));
}

static inline int gemini_cpu_current(uintptr_t s)
{
#if SIM_GEN1_GEMINI_THREAD_FN != 0 && SIM_GEN1_GEMINI_CTX_FN != 0 && SIM_GEN1_GEMINI_SURF_FN != 0
    uintptr_t thread = ((uintptr_t (*)(void))GEMINI_CPU_NATIVE(SIM_GEN1_GEMINI_THREAD_FN))();
    if (!thread) return 0;
    uintptr_t context = ((uintptr_t (*)(uintptr_t))GEMINI_CPU_NATIVE(SIM_GEN1_GEMINI_CTX_FN))(thread);
    uintptr_t surface = ((uintptr_t (*)(uintptr_t))GEMINI_CPU_NATIVE(SIM_GEN1_GEMINI_SURF_FN))(thread);
    return context && surface && context == gemini_read32(s, 0x170) &&
           surface == gemini_read32(s, 0x16c);
#else
    return gemini_read32(s, 0x170) != 0 && gemini_read32(s, 0x16c) != 0;
#endif
}

static int gemini_cpu_target(uintptr_t s, uintptr_t out[6])
{
    if (gemini_read32(s, 0x148)) return -5;
    uintptr_t context = gemini_read32(s, 0x170), surface = gemini_read32(s, 0x16c);
    if (!gemini_cpu_pointer(context, 0x30) || !gemini_cpu_pointer(surface, 0x9c) ||
        gemini_read32(context, 0x10) != 2) return -5;
    uintptr_t holder = gemini_read32(context, 0x2c);
    if (!gemini_cpu_pointer(holder, 4)) return -5;
    uintptr_t gl = gemini_read32(holder, 0);
    if (!gemini_cpu_pointer(gl, 0x6d4) || gemini_read32(gl, 0x6d0) ||
        gemini_read32(surface, 8) != 1 || gemini_read32(surface, 0x1c) != 3 ||
        gemini_read32(surface, 0x14) != 480 || gemini_read32(surface, 0x18) != 640 ||
        gemini_read32(surface, 0x30) != 480 || gemini_read32(surface, 0x34) != 640 ||
        gemini_read32(surface, 0x8c) != 640 || gemini_read32(surface, 0x90) != 480) return -5;
    uintptr_t ma = gemini_read32(surface, 0x78);
    if (!gemini_cpu_pointer(ma, 0x1c)) return -5;
    uint32_t physical = gemini_read32(ma, 8);
    if (gemini_read32(ma, 0xc) != 640u * 480 * 2 || gemini_read32(ma, 0x10) != 1280 ||
        gemini_read32(ma, 0x14) != 0x8001 || gemini_read32(ma, 0x18) ||
        physical < SIM_GEN1_SURFACE_PHYS_START ||
        physical > SIM_GEN1_SURFACE_PHYS_END - 640u * 480 * 2 || (physical & 1)) return -5;
    out[0] = context; out[1] = surface; out[2] = holder; out[3] = gl; out[4] = ma; out[5] = physical;
    return 0;
}

struct gemini_cpu_source {
    uintptr_t texture, bitmap, meta;
    uint32_t texture_fields[7], bitmap_fields[3], metadata[13];
};

static int gemini_cpu_source_snapshot(uintptr_t texture, struct gemini_cpu_source *out)
{
    if (!gemini_cpu_pointer(texture, 0x4c)) return -5;
#if SIM_GEN1_GEMINI_TEX_VPTR != 0
    if (gemini_read32(texture, 0) != object_base + SIM_GEN1_GEMINI_TEX_VPTR) return -5;
#endif
    out->texture = texture;
    out->texture_fields[0] = gemini_read32(texture, 0x14);
    out->texture_fields[1] = gemini_read32(texture, 0x1c);
    out->texture_fields[2] = gemini_read32(texture, 0x40);
    out->texture_fields[3] = gemini_read32(texture, 0x34) & 0x00ff00ff;
    out->texture_fields[4] = gemini_read32(texture, 0x38) & 0x00ff00ff;
    out->texture_fields[5] = gemini_read32(texture, 0x3c) & 0xff;
    out->texture_fields[6] = gemini_read32(texture, 0x44) & 1;
    out->bitmap = gemini_read32(texture, 0x48);
    if (!gemini_cpu_pointer(out->bitmap, 12)) return -5;
#if SIM_GEN1_GEMINI_BMP_VPTR != 0
    if (gemini_read32(out->bitmap, 0) != object_base + SIM_GEN1_GEMINI_BMP_VPTR) return -5;
#endif
    memcpy(out->bitmap_fields, (void *)out->bitmap, sizeof out->bitmap_fields);
    out->meta = out->bitmap_fields[1];
    if (!gemini_cpu_pointer(out->meta, sizeof out->metadata)) return -5;
    memcpy(out->metadata, (void *)out->meta, sizeof out->metadata);
    return 0;
}

static uintptr_t gemini_cpu_draw(unsigned kind, uintptr_t r, uintptr_t s, uintptr_t m,
                                 uintptr_t rgba, uintptr_t first, uintptr_t second)
{
    if (!object_base || !gemini_cpu_pointer(s, 0x174) || !gemini_cpu_empty(r)) {
        gemini_cpu_skip("GEMINI.cpu.context_or_batch", s);
        return 1;
    }
#if SIM_GEN1_GEMINI_STATE_VPTR != 0
    if (gemini_read32(s, 0) != object_base + SIM_GEN1_GEMINI_STATE_VPTR) {
        gemini_cpu_skip("GEMINI.cpu.context_or_batch", s);
        return 1;
    }
#endif
    if (!gemini_cpu_pointer(m, 0x38) || !gemini_cpu_pointer(rgba, 4) ||
        !gemini_cpu_pointer(first, 8) || (kind && !gemini_cpu_pointer(second, kind == 2 ? 32 : 8))) {
        gemini_cpu_skip("GEMINI.cpu.arguments", first);
        return 1;
    }

    float matrix[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    static const unsigned fields[] = {0, 1, 4, 5, 12, 13};
    for (unsigned i = 0; i < 6; ++i) memcpy(matrix + fields[i], (void *)(m + fields[i] * 4), 4);
    unsigned char color[4];
    memcpy(color, (void *)rgba, 4);

    struct ui_gemini_rect sr = {0}, dr = {0};
    float points[8] = {0};
    if (!kind) memcpy(&dr, (void *)first, 8);
    else {
        memcpy(&sr, (void *)first, 8);
        if (kind == 2) memcpy(points, (void *)second, sizeof points);
        else memcpy(&dr, (void *)second, 8);
    }

    struct ui_gemini_state state = {0};
    memcpy(&state.viewport, (void *)(s + 0xa8), 8);
    memcpy(&state.scissor, (void *)(s + 0x60), 8);
    state.blend = gemini_read32(s, 0x30);
    state.blend_enabled = gemini_read32(s, 0x2c);
    state.scissor_enabled = gemini_read32(s, 0x34);
    state.rgb_write = gemini_read32(s, 0x58);
    state.alpha_write = gemini_read32(s, 0x5c);

    uintptr_t target[6];
    if (!gemini_cpu_current(s) || gemini_cpu_target(s, target)) {
        gemini_cpu_skip("GEMINI.cpu.current_or_default_target", s);
        return 1;
    }

    struct gemini_cpu_source source = {0};
    struct ui_gemini_surface src = {0};
    unsigned mode = UI_GEMINI_TEXTURE;
    if (kind) {
        if (gemini_cpu_source_snapshot(gemini_read32(s, 0xb8), &source)) {
            gemini_cpu_skip("GEMINI.cpu.source_identity", gemini_read32(s, 0xb8));
            return 1;
        }
        const unsigned char *meta = (void *)source.metadata;
        unsigned format = ui_u32(meta + 0x1c), sorting = ui_u32(meta + 0x2c);
        if (sorting > 1) {
            gemini_cpu_skip("GEMINI.cpu.source_sorting", sorting);
            return 1;
        }
        if (ui_u32(meta + 0x30)) {
            gemini_cpu_skip("GEMINI.cpu.source_start", ui_u32(meta + 0x30));
            return 1;
        }
        if (ui_u32(meta + 4) || ui_u32(meta + 0x14)) {
            gemini_cpu_skip("GEMINI.cpu.source_origin", source.meta);
            return 1;
        }
        unsigned aw = ui_u16(meta + 0x18), ah = ui_u16(meta + 0x1a);
        src.width = ui_u16(meta + 8); src.height = ui_u16(meta + 10);
        if (format == 1 && source.texture_fields[2] == 7 &&
            (source.texture_fields[1] == 0x302 || source.texture_fields[1] == 7)) {
            if (sorting && (source.texture_fields[1] != 0x302 || !source.texture_fields[6])) {
                gemini_cpu_skip("GEMINI.cpu.source_sorting", sorting);
                return 1;
            }
            src.format = 0; src.stride = aw * 2; mode = UI_GEMINI_MULTIPLY;
            src.layout = sorting ? UI_GEMINI_MORTON_TOP_DOWN : UI_GEMINI_LINEAR;
        } else if (format == 4 && (source.texture_fields[1] == 8 || source.texture_fields[1] == 0x304) && source.texture_fields[2] == 8) {
            if (sorting && (source.texture_fields[1] != 0x304 || !source.texture_fields[6])) {
                gemini_cpu_skip("GEMINI.cpu.source_sorting", sorting);
                return 1;
            }
            src.format = 3; src.stride = aw; mode = UI_GEMINI_ALPHA_MASK;
            src.layout = sorting ? UI_GEMINI_MORTON_TOP_DOWN : UI_GEMINI_LINEAR;
        } else {
            gemini_cpu_skip("GEMINI.cpu.source_format", format);
            return 1;
        }
        src.capacity = (size_t)src.stride * ah;
        src.pixels = (void *)(uintptr_t)source.bitmap_fields[2];
        uint32_t physical = ui_u32(meta + 0x24);
        if (!aw || !ah || aw > 8192 || ah > 8192 || src.width > aw || src.height > ah ||
            source.texture_fields[0] != (aw | ah << 16) || src.capacity > 64u * 1024 * 1024 ||
            !gemini_cpu_pointer((uintptr_t)src.pixels, src.capacity) ||
            physical < SIM_GEN1_SURFACE_PHYS_START ||
            physical > SIM_GEN1_SURFACE_PHYS_END - src.capacity ||
            ((uint64_t)physical + src.capacity > target[5] && target[5] + 640u * 480 * 2 > physical)) {
            gemini_cpu_skip("GEMINI.cpu.source_span_or_alias", physical);
            return 1;
        }
        unsigned min_filter = source.texture_fields[3] & 255, mag_filter = source.texture_fields[3] >> 16;
        if (min_filter > 1 || mag_filter > 1 || min_filter != mag_filter) {
            gemini_cpu_skip("GEMINI.cpu.source_filter", source.texture_fields[3]);
            return 1;
        }
        src.filter = min_filter;
        if (src.filter && source.texture_fields[4] != 0x00030003) {
            gemini_cpu_skip("GEMINI.cpu.source_wrap", source.texture_fields[4]);
            return 1;
        }
        if (src.filter) { src.width = aw; src.height = ah; }
        if (!isfinite(matrix[0]) || !isfinite(matrix[5]) || !isfinite(matrix[1]) ||
            !isfinite(matrix[4]) || !isfinite(matrix[12]) || !isfinite(matrix[13]) ||
            matrix[0] <= 0 || matrix[5] <= 0 || matrix[1] != 0 || matrix[4] != 0) {
            gemini_cpu_skip("GEMINI.cpu.source_filter_transform", m);
            return 1;
        }
        if (kind == 2) {
            for (unsigned i = 0; i < 8; ++i) {
                if (!isfinite(points[i])) {
                    gemini_cpu_skip("GEMINI.cpu.source_filter_quad", second);
                    return 1;
                }
            }
        }
    }

#if SIM_GEN1_GEMINI_FINISH_FN != 0
    ((void (*)(void))GEMINI_CPU_NATIVE(SIM_GEN1_GEMINI_FINISH_FN))();
#endif

    int leased = 0, mapped = 0, result = -5;
    const char *error = "GEMINI.cpu.raster";
    struct surface_mapping mapping;
#if SIM_GEN1_GEMINI_LOCK_FN != 0
    if (kind) {
        uint32_t bits = 0;
        if (((int (*)(uintptr_t, uint32_t, uint32_t *))GEMINI_CPU_NATIVE(SIM_GEN1_GEMINI_LOCK_FN))(source.bitmap, 0, &bits)) {
            error = "GEMINI.cpu.read_lock"; goto done;
        }
        leased = 1;
        src.pixels = (void *)(uintptr_t)bits;
    }
#endif
    if (map_surface((uint32_t)target[5], 640u * 480 * 2, &mapping)) {
        error = "GEMINI.cpu.map_target"; goto done;
    }
    mapped = 1;

    struct ui_gemini_surface dst = {mapping.pixels, 640u * 480 * 2, 640, 480, 1280, 0, UI_GEMINI_MORTON_BOTTOM_UP, 0};
    result = kind == 2 ? ui_gemini_quad(&dst, &src, &state, matrix, color, &sr, points, mode) :
                         ui_gemini_rect(&dst, kind ? &src : NULL, &state, matrix, color,
                                        kind ? &sr : NULL, &dr, mode);
done:
#if SIM_GEN1_GEMINI_UNLOCK_FN != 0
    if (leased) {
        ((void (*)(uintptr_t))GEMINI_CPU_NATIVE(SIM_GEN1_GEMINI_UNLOCK_FN))(source.bitmap);
    }
#else
    (void)leased;
#endif
    if (mapped) {
        unmap_surface(&mapping);
    }
    if (result) gemini_cpu_skip(error, (uintptr_t)result);
    return 1;
}

static uintptr_t software_gemini_solid(uintptr_t r, uintptr_t s, uintptr_t m, uintptr_t c, uintptr_t dst)
{
    return gemini_cpu_draw(0, r, s, m, c, dst, 0);
}
static uintptr_t software_gemini_rect(uintptr_t r, uintptr_t s, uintptr_t m, uintptr_t c, uintptr_t src, uintptr_t dst)
{
    return gemini_cpu_draw(1, r, s, m, c, src, dst);
}
static uintptr_t software_gemini_quad(uintptr_t r, uintptr_t s, uintptr_t m, uintptr_t c, uintptr_t src, uintptr_t points)
{
    return gemini_cpu_draw(2, r, s, m, c, src, points);
}
static uintptr_t software_gemini_line(uintptr_t r, uintptr_t s, uintptr_t m, uintptr_t c, uintptr_t first, uintptr_t second)
{
    (void)r; (void)m; (void)c; (void)first; (void)second;
    gemini_cpu_skip("GEMINI.cpu.line.skipped", s);
    return 1;
}
#endif
