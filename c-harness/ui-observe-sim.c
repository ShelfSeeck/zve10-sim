/* Adapted from chocotan/zve10-qemu (source/ui/ui-observe.c).
 * Upstream Copyright (c) 2026 chocotan (MIT License; see THIRD-PARTY.md).
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <unistd.h>
#include "ui-raster.h"
#include "shoot_fill.h"
#include "ui-gemini-raster.h"
#include "ui-present.h"
#include "ui-lz77.h"

/* Cold-start hooks only: install before IMDB invokes the UI lifecycle entries. */
typedef uintptr_t (*entry_fn)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);
static entry_fn original_draw, original_ui_loop_tick;
static volatile int sim_ui_wake_pending = 0;
static entry_fn original_rm_execute, original_engine_wait;
static long present_completed_tid;
static unsigned draw_count;
static int installed;
static unsigned raster_failed;
static int memory_fd = -1;
static uintptr_t object_base, views_base;
static int menu_attempted;
static long ui_tid;
static void try_original_menu(void);
static void software_range_clear(uint32_t *record);
static void sim_maybe_open_shoot_view(uintptr_t obj_b, uintptr_t vw_b, long cur_ui_tid);
static void sim_on_present_pixels(const unsigned char *pixels, uint32_t phys, uint64_t frame_num);
static uint64_t sim_present_seq;
static uint64_t sim_draw_t0_us;
static uint32_t sim_last_draw_us;
static void sim_run_pending_ui_cmds(void);
static void thumb_jump(unsigned char *where, uintptr_t to);

static pthread_mutex_t sim_env_mtx = PTHREAD_MUTEX_INITIALIZER;
static int sim_transport_fd;
static int sim_tline(const char *fmt, ...);

static inline uint64_t sim_now_us(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000000ull + (uint64_t)tv.tv_usec;
}

static inline uint32_t sim_draw_elapsed_us(void)
{
    if (sim_draw_t0_us) {
        uint64_t now = sim_now_us();
        if (now >= sim_draw_t0_us) return (uint32_t)(now - sim_draw_t0_us);
    }
    return sim_last_draw_us;
}

static void record(const char *name, uintptr_t value)
{
    if (__sync_fetch_and_add(&sim_transport_fd, 0) >= 0) return;
    char line[160];
    int length = snprintf(line, sizeof line, "UI_OBSERVE pid=%d tid=%ld %s=%#lx\n",
                          getpid(), syscall(224), name, (unsigned long)value);
    if (length > 0 && length < (int)sizeof line)
        write(2, line, length);
}

static uintptr_t observe_ui_loop_tick(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d)
{
    __sync_lock_test_and_set(&sim_ui_wake_pending, 0);
    if (draw_count > 0) {
        ui_tid = syscall(224);
        sim_run_pending_ui_cmds();
        if (!(getenv("SIM_AUTO_MENU") || access("/tmp/sim_auto_menu", F_OK) == 0)) {
            sim_maybe_open_shoot_view(object_base, views_base, ui_tid);
        }
    }
    return original_ui_loop_tick(a, b, c, d);
}

static uintptr_t observe_draw(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d)
{
    ui_tid = syscall(224);
    sim_run_pending_ui_cmds();
    ++draw_count;
    sim_draw_t0_us = sim_now_us();
    uintptr_t result = original_draw(a, b, c, d);
    uint64_t t1 = sim_now_us();
    sim_last_draw_us = (t1 >= sim_draw_t0_us) ? (uint32_t)(t1 - sim_draw_t0_us) : 0u;
    sim_draw_t0_us = 0;
    if (getenv("SIM_AUTO_MENU") || access("/tmp/sim_auto_menu", F_OK) == 0) try_original_menu();
    else sim_maybe_open_shoot_view(object_base, views_base, ui_tid);
    return result;
}

#include "ui-image-decode.h"

static uintptr_t observe_rm_execute(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d)
{
    uint32_t *request = (void *)a;
    uint32_t saved_flags = request[0];
    int cpu_clear = request[1] == 3 && !(saved_flags & 2);
    if (cpu_clear) {
        software_range_clear(request);
        request[0] = saved_flags | 2;
    }
    uintptr_t result = original_rm_execute(a, b, c, d);
    if (cpu_clear) request[0] = saved_flags;
    return result;
}

/* Persistent /dev/mem cache (no O_SYNC) to eliminate per-draw mmap/munmap + TLB flushes */
struct surface_mapping {
    void *base;
    unsigned char *pixels;
    size_t length;
    int cached;
};

#define SURF_CACHE_SLOTS 32
struct surf_cache_entry {
    uint32_t aligned_phys;
    size_t length;
    void *base;
};
static pthread_mutex_t surf_cache_mtx = PTHREAD_MUTEX_INITIALIZER;
static struct surf_cache_entry surf_cache[SURF_CACHE_SLOTS];
static unsigned surf_cache_used = 0;

static int map_surface(uint32_t physical, size_t span, struct surface_mapping *m)
{
    if (physical < 0x20000000u || physical >= 0x28000000u || span > 0x28000000u - physical)
        return -5;
    unsigned delta = physical & 4095u;
    uint32_t aligned_phys = physical & ~4095u;
    size_t need_len = (span + delta + 4095u) & ~(size_t)4095u;

    pthread_mutex_lock(&surf_cache_mtx);
    for (unsigned i = 0; i < surf_cache_used; ++i) {
        if (surf_cache[i].aligned_phys == aligned_phys && surf_cache[i].length >= need_len) {
            m->base = surf_cache[i].base;
            m->pixels = (unsigned char *)m->base + delta;
            m->length = surf_cache[i].length;
            m->cached = 1;
            pthread_mutex_unlock(&surf_cache_mtx);
            return 0;
        }
    }
    if (memory_fd < 0) {
        memory_fd = open("/dev/mem", O_RDWR | O_CLOEXEC);
    }
    if (memory_fd < 0) {
        pthread_mutex_unlock(&surf_cache_mtx);
        return -5;
    }
    void *base = mmap(NULL, need_len, PROT_READ | PROT_WRITE, MAP_SHARED, memory_fd, aligned_phys);
    if (base == MAP_FAILED) {
        pthread_mutex_unlock(&surf_cache_mtx);
        return -5;
    }
    m->base = base;
    m->pixels = (unsigned char *)base + delta;
    m->length = need_len;
    if (surf_cache_used < SURF_CACHE_SLOTS) {
        surf_cache[surf_cache_used].aligned_phys = aligned_phys;
        surf_cache[surf_cache_used].length = need_len;
        surf_cache[surf_cache_used].base = base;
        surf_cache_used++;
        m->cached = 1;
    } else {
        m->cached = 0;
    }
    pthread_mutex_unlock(&surf_cache_mtx);
    return 0;
}

static inline int unmap_surface(const struct surface_mapping *m)
{
    if (m->cached) return 0;
    return munmap(m->base, m->length);
}

static void software_range_clear(uint32_t *request)
{
    size_t span = ui_range_clear_span(request);
    struct surface_mapping dst;
    if (!span || map_surface(request[15], span, &dst)) {
        record("GPE.clear.UNSUPPORTED", request[15]);
        _exit(71);
    }
    int result = ui_range_clear(dst.pixels, span, request);
    int uerr = unmap_surface(&dst);
    if (uerr || result) {
        record("GPE.clear.error", result ? (uintptr_t)result : (uintptr_t)errno);
        _exit(71);
    }
}

static uintptr_t software_present(uintptr_t params, uintptr_t b, uintptr_t c, uintptr_t d)
{
    (void)b; (void)c; (void)d;
    const unsigned char *p = (void *)params;
    size_t span = ui_present_span(p);
    if (present_completed_tid || !span) {
        if (!present_completed_tid) present_completed_tid = syscall(224);
        return 0;
    }
    struct surface_mapping src, dst;
    if (map_surface(ui_u32(p), span, &src)) {
        record("GPE.present.source.error", errno);
        _exit(71);
    }
    if (map_surface(ui_u32(p + 4), span, &dst)) {
        record("GPE.present.destination.error", errno);
        unmap_surface(&src);
        _exit(71);
    }
    int result = ui_present_copy(dst.pixels, span, src.pixels, span, p);
    __sync_synchronize();
    if (!result) sim_on_present_pixels(dst.pixels, ui_u32(p + 4), ++sim_present_seq);
    int unmap_error = unmap_surface(&dst);
    unmap_error |= unmap_surface(&src);
    if (result || unmap_error) {
        record("GPE.present.copy.error", result ? (uintptr_t)result : (uintptr_t)errno);
        _exit(71);
    }
    present_completed_tid = syscall(224);
    return 0;
}

static uintptr_t software_engine_wait(uintptr_t engine, uintptr_t b, uintptr_t c, uintptr_t d)
{
    uint32_t status = ui_present_take_completion(&present_completed_tid, syscall(224), (unsigned)engine);
    if (status) return status;
    return original_engine_wait(engine, b, c, d);
}

static uintptr_t software_init(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d)
{
    (void)a; (void)b; (void)c; (void)d;
    return 0;
}
static uintptr_t software_exit(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d)
{
    (void)a; (void)b; (void)c; (void)d;
    return 0;
}

static uintptr_t software_fill(uintptr_t request, uintptr_t mode, uintptr_t params, uintptr_t unused)
{
    (void)unused;
    const unsigned char *p = (void *)params;
    size_t span;
    struct surface_mapping m;
    int status = -5;
    if (!p || mode > 2) return (uintptr_t)-5;
    if (!ui_surface(p, &span) && !map_surface(ui_u32(p), span, &m)) {
        status = ui_fill(m.pixels, span, p);
        unmap_surface(&m);
    } else if (ui_u32(p + 20) == 1 && ui_u16(p + 4) == 640 && ui_u16(p + 6) == 480 &&
               !map_surface(ui_u32(p), 640u * 480u * 2u, &m)) {
        status = ne_full_tiled_fill(m.pixels, 640u * 480u * 2u, p);
        unmap_surface(&m);
    }
    if (status) { ++raster_failed; record("DMP.fill.UNSUPPORTED", raster_failed); return (uintptr_t)status; }
    if (ui_u32(p + 40)) ((void (*)(uint32_t, uint32_t))(uintptr_t)ui_u32(p + 40))(request, ui_u32(p + 44));
    return 0;
}

static uintptr_t software_blit(uintptr_t request, uintptr_t mode, uintptr_t params, uintptr_t unused)
{
    (void)unused;
    const unsigned char *p = (void *)params;
    size_t ss, ds;
    struct surface_mapping src, dst;
    int status = -5;
    if (!p || mode > 2) return (uintptr_t)-5;
    unsigned char desc[24] = {0};
    memcpy(desc, p + 24, 8); memcpy(desc + 16, p + 48, 8);
    if (!ui_surface(p, &ss) && !ui_surface(desc, &ds)) {
        uint32_t s = ui_u32(p), d = ui_u32(p + 24);
        if ((uint64_t)s + ss <= d || (uint64_t)d + ds <= s) {
            if (!map_surface(s, ss, &src)) {
                if (!map_surface(d, ds, &dst)) {
                    status = ui_blit(dst.pixels, ds, src.pixels, ss, p);
                    unmap_surface(&dst);
                }
                unmap_surface(&src);
            }
        }
    }
    if (status) { ++raster_failed; record("DMP.blit.UNSUPPORTED", raster_failed); return (uintptr_t)status; }
    if (ui_u32(p + 148)) ((void (*)(uint32_t, uint32_t))(uintptr_t)ui_u32(p + 148))(request, ui_u32(p + 152));
    return 0;
}

#include "ui-headless.h"
#include "capture_table_model.h"
#include "sim_transport.h"

static void try_original_menu(void)
{
    if (menu_attempted || !object_base || !views_base) return;
    uintptr_t manager = 0;
    int has_menu = 0;
    uintptr_t root = sim_find_view_root(object_base, &manager, SIM_VIEW_CHECK_ANY_MENU, &has_menu);
    if (!manager) return;
    if (!*(uint32_t *)(manager + 8) || !*(uint32_t *)(manager + 12) ||
        !*(uint32_t *)(manager + 16) || !*(uint32_t *)(manager + 28)) return;
    if (has_menu) { menu_attempted = 1; return; }
    if (!root || *(uint32_t *)root != views_base + 0xbacc50 ||
        *(uint32_t *)(root + 0x154) != views_base + 0xbace80 ||
        *(uint32_t *)(root + 0x24) != manager) return;
    menu_attempted = 1;
    ((void (*)(int))(views_base + 0x590f35))(1);
    if (((unsigned (*)(void))(views_base + 0x5910b5))()) return;
    ((void (*)(void *, int))(views_base + 0x47de27))((void *)(root + 0x154), 0);
}

struct hook {
    uint32_t offset;
    unsigned char prologue[8];
    void *replacement;
    void *original;
};
#include "ui-gemini-backend.h"
#include "ui-slow-clear.h"

static struct hook hooks[] = {
    {0x6196b8, {0xb0,0xb5,0x04,0x46,0x82,0xb0,0x00,0xaf}, observe_draw, &original_draw},
    {0x8a6dbc, {0x98,0xb5,0x04,0x46,0x00,0xaf,0x80,0x68}, observe_ui_loop_tick, &original_ui_loop_tick},
    {0x7d5bb0, {0x03,0x48,0x80,0xb4,0x78,0x44,0x00,0xaf}, software_init, NULL},
    {0x7d5bd0, {0x03,0x48,0x80,0xb4,0x78,0x44,0x00,0xaf}, software_exit, NULL},
    {0x7d5bf0, {0x02,0x29,0x0b,0x46,0xf0,0xb5,0x85,0xb0}, software_fill, NULL},
    {0x7d5c80, {0x02,0x29,0x0b,0x46,0xf0,0xb5,0x85,0xb0}, software_blit, NULL},
    {0x774ef0, {0x2d,0xe9,0xf0,0x41,0x84,0xb0,0x05,0x46}, software_present, NULL},
    {0x775120, {0xf0,0xb5,0x83,0xb0,0x44,0x1e,0x00,0xaf}, software_engine_wait, &original_engine_wait},
    {0x6fb28c, {0xb0,0xb5,0x0c,0x46,0x86,0xb0,0x1c,0x49}, software_headless_update, NULL},
    {0x63e170, {0x2d,0xe9,0xf0,0x4f,0x8d,0xb0,0x00,0xaf}, software_lz_decode, NULL},
    {0x848478, {0x2d,0xe9,0xf0,0x47,0x2d,0xed,0x04,0x8b}, (void *)software_gemini_solid, NULL},
    {0x848160, {0x2d,0xe9,0xf0,0x4f,0x2d,0xed,0x06,0x8b}, (void *)software_gemini_rect, NULL},
    {0x847e78, {0x2d,0xe9,0xf0,0x4f,0x2d,0xed,0x06,0x8b}, (void *)software_gemini_quad, NULL},
    {0x8485fc, {0x2d,0xe9,0xf0,0x4f,0x83,0xb0,0x02,0xaf}, (void *)software_gemini_line, NULL},
    {0x7c9ba0, {0x2d,0xe9,0xf0,0x4f,0x2d,0xed,0x02,0x8b}, software_slow_clear, NULL},
};

static void thumb_jump(unsigned char *where, uintptr_t to)
{
    const unsigned char instruction[] = {0xdf,0xf8,0x00,0xf0}; /* ldr.w pc,[pc,#0] */
    memcpy(where, instruction, 4);
    uint32_t target = to;
    memcpy(where + 4, &target, 4);
}

static int install_rm_hook(uintptr_t base, uint32_t offset, const unsigned char expected[12], entry_fn replacement, entry_fn *original)
{
    unsigned char *address = (void *)(base + offset);
    if (memcmp(address, expected, 12)) { record("RM.prologue.unsupported", offset); return -1; }
    uint16_t load = ui_u16(address + 6);
    if ((load & 0xf800) != 0x4800) return -1;
    uint32_t literal = *(uint32_t *)(((uintptr_t)(address + 10) & ~(uintptr_t)3) + (load & 255) * 4);
    unsigned char *code = mmap(NULL, 4096, PROT_READ|PROT_WRITE|PROT_EXEC, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
    if (code == MAP_FAILED) return -1;
    if (mprotect((void *)((uintptr_t)address & ~(uintptr_t)4095), 4096, PROT_READ|PROT_WRITE|PROT_EXEC)) {
        munmap(code, 4096); return -1;
    }
    memcpy(code, address, 12);
    uint16_t relocated = (load & 0xff00) | 3; /* pool at +20, PC at +8 */
    memcpy(code + 6, &relocated, 2);
    thumb_jump(code + 12, ((uintptr_t)address + 12) | 1);
    memcpy(code + 20, &literal, 4);
    *original = (entry_fn)((uintptr_t)code | 1);
    __builtin___clear_cache((char *)code, (char *)code + 24);
    thumb_jump(address, (uintptr_t)replacement);
    __builtin___clear_cache((char *)address, (char *)address + 8);
    return 0;
}

static void install(void *handle)
{
    void *getter = dlsym(handle, "_ZN2ux6wgtsys12WidgetSystem15sys_getInstanceEv");
    Dl_info info;
    if (!getter || !dladdr(getter, &info) || !info.dli_fbase || installed)
        return;
    uintptr_t base = (uintptr_t)info.dli_fbase;
    if (((uintptr_t)getter & ~(uintptr_t)1) - base != 0x616fe4)
        return;
    for (unsigned i = 0; i < sizeof hooks / sizeof hooks[0]; ++i) {
        if (memcmp((void *)(base + hooks[i].offset), hooks[i].prologue, 8)) {
            record("unsupported.prologue", hooks[i].offset);
            return;
        }
    }
    unsigned char *tramp = mmap(NULL, 4096, PROT_READ|PROT_WRITE|PROT_EXEC,
                                MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
    if (tramp == MAP_FAILED) { record("mmap.error", errno); return; }
    for (unsigned i = 0; i < sizeof hooks / sizeof hooks[0]; ++i) {
        uintptr_t address = base + hooks[i].offset;
        if (mprotect((void *)(address & ~(uintptr_t)4095), 4096, PROT_READ|PROT_WRITE|PROT_EXEC)) {
            record("mprotect.error", errno);
            munmap(tramp, 4096);
            return;
        }
        if (hooks[i].original) {
            memcpy(tramp + i * 16, (void *)address, 8);
            thumb_jump(tramp + i * 16 + 8, (address + 8) | 1);
            uintptr_t target = (uintptr_t)(tramp + i * 16) | 1;
            memcpy(hooks[i].original, &target, sizeof target);
        }
    }
    __builtin___clear_cache((char *)tramp, (char *)tramp + sizeof hooks / sizeof hooks[0] * 16);
    for (unsigned i = 0; i < sizeof hooks / sizeof hooks[0]; ++i) {
        unsigned char *address = (void *)(base + hooks[i].offset);
        thumb_jump(address, (uintptr_t)hooks[i].replacement);
        __builtin___clear_cache((char *)address, (char *)address + 8);
    }
    static const unsigned char executor[12] = {0x2d,0xe9,0xf0,0x4f,0x87,0xb0,0xc6,0x4d,0x04,0xaf,0x04,0x46};
    if (!install_rm_hook(base, 0x775260, executor, observe_rm_execute, &original_rm_execute))
        record("RM.hooks.installed", 1);
    installed = 1;
    object_base = base;
    sim_start_transport();
    record("hooks.installed.base", base);
}

/* Thread-safe LD_PRELOAD wrapper: preserves harness + initial --plugin entries + temp stub. */
static const char SIM_PRELOAD_OBS[]  = "/usr/lib/libuiobserve-sim.so";
static const char SIM_PRELOAD_STUB[] = "/usr/lib/libsim-temp-stub.so";
static const char SIM_PLUGINS_PFX[]  = "/usr/lib/sim-plugins/";
static char sim_init_plugins[1024];
static int sim_init_plugins_captured = 0;

static int sim_preload_has_token(const char *list, const char *tok, size_t tok_len)
{
    if (!list || !*list || !tok_len) return 0;
    const char *p = list;
    while (*p) {
        const char *sep = strchr(p, ':');
        size_t len = sep ? (size_t)(sep - p) : strlen(p);
        if (len == tok_len && memcmp(p, tok, tok_len) == 0) return 1;
        if (!sep) break;
        p = sep + 1;
    }
    return 0;
}

static int sim_preload_append_token(char *out, size_t cap, size_t *out_len,
                                    const char *tok, size_t tok_len)
{
    if (!tok || !tok_len) return 0;
    if (sim_preload_has_token(out, tok, tok_len)) return 0;
    size_t need = (*out_len > 0 ? 1u : 0u) + tok_len;
    if (*out_len + need >= cap) return -1;
    if (*out_len > 0) out[(*out_len)++] = ':';
    memcpy(out + *out_len, tok, tok_len);
    *out_len += tok_len;
    out[*out_len] = '\0';
    return 0;
}

static void sim_capture_init_plugins_locked(void)
{
    if (sim_init_plugins_captured) return;
    sim_init_plugins_captured = 1;
    sim_init_plugins[0] = '\0';
    const char *cur = getenv("LD_PRELOAD");
    if (!cur || !*cur) return;
    size_t out_len = 0;
    const size_t pfx_len = sizeof(SIM_PLUGINS_PFX) - 1u;
    const char *p = cur;
    while (*p) {
        const char *sep = strchr(p, ':');
        size_t len = sep ? (size_t)(sep - p) : strlen(p);
        if (len > pfx_len && memcmp(p, SIM_PLUGINS_PFX, pfx_len) == 0) {
            (void)sim_preload_append_token(sim_init_plugins, sizeof sim_init_plugins, &out_len, p, len);
        }
        if (!sep) break;
        p = sep + 1;
    }
}

static int sim_build_wrapped_preload_locked(const char *val, char *out, size_t cap)
{
    if (!out || cap == 0) return -1;
    out[0] = '\0';
    size_t out_len = 0;
    sim_capture_init_plugins_locked();

    if (sim_preload_append_token(out, cap, &out_len, SIM_PRELOAD_OBS, sizeof(SIM_PRELOAD_OBS) - 1u) < 0)
        return -1;
    if (val && *val) {
        const char *p = val;
        while (*p) {
            const char *sep = strchr(p, ':');
            size_t len = sep ? (size_t)(sep - p) : strlen(p);
            if (len > 0 && sim_preload_append_token(out, cap, &out_len, p, len) < 0)
                return -1;
            if (!sep) break;
            p = sep + 1;
        }
    }
    if (sim_init_plugins[0]) {
        const char *p = sim_init_plugins;
        while (*p) {
            const char *sep = strchr(p, ':');
            size_t len = sep ? (size_t)(sep - p) : strlen(p);
            if (len > 0 && sim_preload_append_token(out, cap, &out_len, p, len) < 0)
                return -1;
            if (!sep) break;
            p = sep + 1;
        }
    }
    if (sim_preload_append_token(out, cap, &out_len, SIM_PRELOAD_STUB, sizeof(SIM_PRELOAD_STUB) - 1u) < 0)
        return -1;
    return 0;
}

static int (*sim_get_real_setenv(void))(const char *, const char *, int)
{
    static int (*real_setenv)(const char *, const char *, int) = NULL;
    if (!real_setenv) real_setenv = (int (*)(const char *, const char *, int))dlsym(RTLD_NEXT, "setenv");
    return real_setenv;
}

static int sim_apply_wrapped_preload(const char *value, int overwrite)
{
    int (*real_setenv)(const char *, const char *, int) = sim_get_real_setenv();
    if (!real_setenv) { errno = ENOSYS; return -1; }
    pthread_mutex_lock(&sim_env_mtx);
    if (!overwrite && getenv("LD_PRELOAD") != NULL) {
        pthread_mutex_unlock(&sim_env_mtx);
        return 0;
    }
    char wrapped[2048];
    if (sim_build_wrapped_preload_locked(value, wrapped, sizeof wrapped) < 0) {
        pthread_mutex_unlock(&sim_env_mtx);
        errno = ENAMETOOLONG;
        return -1;
    }
    int rc = real_setenv("LD_PRELOAD", wrapped, overwrite);
    pthread_mutex_unlock(&sim_env_mtx);
    return rc;
}

int setenv(const char *name, const char *value, int overwrite)
{
    if (name && !strcmp(name, "LD_PRELOAD")) {
        return sim_apply_wrapped_preload(value, overwrite);
    }
    int (*real_setenv)(const char *, const char *, int) = sim_get_real_setenv();
    if (!real_setenv) { errno = ENOSYS; return -1; }
    return real_setenv(name, value, overwrite);
}

int putenv(char *string)
{
    static int (*real_putenv)(char *) = NULL;
    if (!real_putenv) real_putenv = (int (*)(char *))dlsym(RTLD_NEXT, "putenv");
    if (!real_putenv) { errno = ENOSYS; return -1; }
    char * volatile vstr = string;
    if (vstr && !strncmp(vstr, "LD_PRELOAD=", 11)) {
        return sim_apply_wrapped_preload(vstr + 11, 1);
    }
    return real_putenv(string);
}

/* Reserve /dev/ttyAM0 exclusively for sim_transport_main (which uses SYS_open),
 * preventing libosal_ulogio.so's UART shell thread from stealing RX bytes or
 * clobbering termios/txrx_enable. */
static inline int sim_is_reserved_uart(const char *path)
{
    const char * volatile vpath = path;
    return vpath && vpath[0] == '/' && strcmp(vpath, "/dev/ttyAM0") == 0;
}

int open(const char *path, int flags, ...)
{
    static int (*real_open)(const char *, int, ...) = NULL;
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, unsigned int);
        va_end(ap);
    }
    if (sim_is_reserved_uart(path)) {
        errno = EBUSY;
        return -1;
    }
    if (!real_open) real_open = (int (*)(const char *, int, ...))dlsym(RTLD_NEXT, "open");
    if (real_open) return (flags & O_CREAT) ? real_open(path, flags, mode) : real_open(path, flags);
    return (int)syscall(SYS_open, path, flags, mode);
}

int open64(const char *path, int flags, ...)
{
    static int (*real_open64)(const char *, int, ...) = NULL;
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, unsigned int);
        va_end(ap);
    }
    if (sim_is_reserved_uart(path)) {
        errno = EBUSY;
        return -1;
    }
    if (!real_open64) real_open64 = (int (*)(const char *, int, ...))dlsym(RTLD_NEXT, "open64");
    if (real_open64) return (flags & O_CREAT) ? real_open64(path, flags, mode) : real_open64(path, flags);
    return (int)syscall(SYS_open, path, flags | O_LARGEFILE, mode);
}

void *dlopen(const char *path, int flags)
{
    static void *(*native_dlopen)(const char *, int);
    if (!native_dlopen)
        native_dlopen = dlvsym(RTLD_NEXT, "dlopen", "GLIBC_2.4");
    if (!native_dlopen) { errno = ENOSYS; return NULL; }
    void *handle = native_dlopen(path, flags);
    if (handle && path && strstr(path, "libObj.so"))
        install(handle);
    if (handle && path && strstr(path, "viewUnified2.so")) {
        void *factory = dlsym(handle, "ViewRootSelectorToInstance");
        Dl_info info;
        if (factory && dladdr(factory, &info) &&
            (((uintptr_t)factory & ~(uintptr_t)1) - (uintptr_t)info.dli_fbase == 0x41b6a8)) {
            views_base = (uintptr_t)info.dli_fbase;
            record("native.menu.views.base", views_base);
        }
    }
    return handle;
}

int osal_snd_msg(uint32_t queue, void *message)
{
    static int (*native_send)(uint32_t, void *);
    static int (*native_size)(void *);
    static int (*native_free)(uint32_t, void *);
    if (!native_send) native_send = dlsym(RTLD_NEXT, "osal_snd_msg");
    if (!native_size) native_size = dlsym(RTLD_NEXT, "osal_msg_size");
    if (!native_free) native_free = dlsym(RTLD_NEXT, "osal_free_msg");
    if (queue == 0x4015eu) return sim_capture_table_send(queue, message, native_size, native_send);
    /* Queue 0x0059000e is Sony's VDF hardware DSP queue (no receiver in QEMU);
     * immediately free its vpool buffer so repeated MENU/view transitions never
     * exhaust the pool and deadlock Appframework in vpool_alloc. */
    if (queue == 0x0059000eu && native_free) {
        if (message) native_free(queue, message);
        return 0;
    }
    if (!native_send) return -1;
    return native_send(queue, message);
}

__attribute__((constructor)) static void loaded(void)
{
    pthread_mutex_lock(&sim_env_mtx);
    sim_capture_init_plugins_locked();
    pthread_mutex_unlock(&sim_env_mtx);
    ui_morton_ensure_lut();
    record("library.loaded", 1);
}
