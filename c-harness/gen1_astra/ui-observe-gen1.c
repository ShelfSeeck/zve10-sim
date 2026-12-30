/* Unified Gen1 Astra (ARMv7 Cortex-A9) LD_PRELOAD observer & software rasterizer.
 * Parameterized at compile time by SIM_GEN1_PROFILE_HEADER (defaults to ZV-E10).
 * Adapted from chocotan/zve10-qemu (source/ui/ui-observe.c).
 * Upstream Copyright (c) 2026 chocotan (MIT License; see THIRD-PARTY.md).
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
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

#ifndef SIM_GEN1_PROFILE_HEADER
#define SIM_GEN1_PROFILE_HEADER "../../targets/zve10/harness/model_profile.h"
#endif

#define SIM_GEN1_SELECT_ACTIVE_PROFILE 1
#include SIM_GEN1_PROFILE_HEADER

#include "../common/sim_wire.h"
#include "ui-raster.h"
#include "shoot_fill.h"
#include "ui-gemini-raster.h"
#include "ui-present.h"
#include "ui-lz77.h"

/* Cold-start hooks only: install before IMDB invokes the UI lifecycle entries. */
typedef uintptr_t (*entry_fn)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);
static entry_fn original_draw;
#if SIM_GEN1_UI_LOOP_TICK != 0
static entry_fn original_ui_loop_tick;
#endif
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
static int  sim_has_pending_ui_work(void);
static void sim_wake_ui_repaint(void);
static void thumb_jump(unsigned char *where, uintptr_t to);

static pthread_mutex_t sim_env_mtx = PTHREAD_MUTEX_INITIALIZER;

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

static void record_fatal(const char *name, uintptr_t value)
{
    if (__sync_fetch_and_add(&sim_transport_fd, 0) >= 0) {
        sim_tline("SIM_FATAL pid=%d tid=%ld %s=%#lx\n",
                  getpid(), sim_gettid(), name, (unsigned long)value);
    }
    char line[160];
    int length = snprintf(line, sizeof line, "UI_OBSERVE pid=%d tid=%ld %s=%#lx\n",
                          getpid(), sim_gettid(), name, (unsigned long)value);
    if (length > 0 && length < (int)sizeof line)
        (void)write(2, line, (size_t)length);
}

static void record(const char *name, uintptr_t value)
{
    if (__sync_fetch_and_add(&sim_transport_fd, 0) >= 0) return;
    char line[160];
    int length = snprintf(line, sizeof line, "UI_OBSERVE pid=%d tid=%ld %s=%#lx\n",
                          getpid(), sim_gettid(), name, (unsigned long)value);
    if (length > 0 && length < (int)sizeof line)
        (void)write(2, line, (size_t)length);
}

static int sim_auto_menu_cached = -1;

static inline int sim_is_auto_menu(void)
{
    int v = sim_auto_menu_cached;
    if (__builtin_expect(v >= 0, 1)) return v;
    v = (getenv("SIM_AUTO_MENU") != NULL || access("/tmp/sim_auto_menu", F_OK) == 0) ? 1 : 0;
    sim_auto_menu_cached = v;
    return v;
}

#if SIM_GEN1_UI_LOOP_TICK != 0
static uintptr_t observe_ui_loop_tick(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d)
{
    if (draw_count > 0) {
        __sync_lock_test_and_set(&sim_ui_wake_pending, 0);
        ui_tid = sim_gettid();
        sim_run_pending_ui_cmds();
        if (!sim_is_auto_menu()) {
            sim_maybe_open_shoot_view(object_base, views_base, ui_tid);
        }
    }
    uintptr_t res = original_ui_loop_tick(a, b, c, d);
    if (draw_count > 0) {
        __sync_lock_test_and_set(&sim_ui_wake_pending, 0);
        if (sim_has_pending_ui_work()) {
            sim_wake_ui_repaint();
        }
    }
    return res;
}
#endif

static uintptr_t observe_draw(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d)
{
    ui_tid = sim_gettid();
    sim_run_pending_ui_cmds();
    ++draw_count;
    sim_draw_t0_us = sim_now_us();
    uintptr_t result = original_draw(a, b, c, d);
    uint64_t t1 = sim_now_us();
    sim_last_draw_us = (t1 >= sim_draw_t0_us) ? (uint32_t)(t1 - sim_draw_t0_us) : 0u;
    sim_draw_t0_us = 0;
    if (sim_is_auto_menu()) try_original_menu();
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

/* Persistent single 128 MB /dev/mem arena (lock-free pointer add), with 32-slot cache fallback. */
struct surface_mapping {
    void *base;
    unsigned char *pixels;
    size_t length;
    int cached;
};

#define SURF_ARENA_MAX_BYTES (128u * 1024u * 1024u)
#define SURF_CACHE_SLOTS 32
struct surf_cache_entry {
    uint32_t aligned_phys;
    size_t length;
    void *base;
};
static pthread_mutex_t surf_cache_mtx = PTHREAD_MUTEX_INITIALIZER;
static unsigned char * volatile surf_arena_base = NULL;
static size_t surf_arena_len = 0u;
static volatile int surf_arena_failed = 0;
static struct surf_cache_entry surf_cache[SURF_CACHE_SLOTS];
static unsigned surf_cache_used = 0;

static void surf_arena_ensure(void)
{
    pthread_mutex_lock(&surf_cache_mtx);
    if (!surf_arena_base && !surf_arena_failed) {
        size_t full_len = (size_t)(SIM_GEN1_SURFACE_PHYS_END - SIM_GEN1_SURFACE_PHYS_START);
        size_t try_len = full_len > SURF_ARENA_MAX_BYTES ? SURF_ARENA_MAX_BYTES : full_len;
        if (memory_fd < 0) {
            memory_fd = open("/dev/mem", O_RDWR | O_CLOEXEC);
        }
        if (memory_fd >= 0 && try_len > 0u) {
            void *base = mmap(NULL, try_len, PROT_READ | PROT_WRITE, MAP_SHARED,
                              memory_fd, (off_t)SIM_GEN1_SURFACE_PHYS_START);
            if (base != MAP_FAILED) {
                surf_arena_len = try_len;
                __sync_synchronize();
                surf_arena_base = (unsigned char *)base;
            } else {
                surf_arena_failed = 1;
            }
        } else {
            surf_arena_failed = 1;
        }
    }
    pthread_mutex_unlock(&surf_cache_mtx);
}

static int map_surface(uint32_t physical, size_t span, struct surface_mapping *m)
{
    if (physical < SIM_GEN1_SURFACE_PHYS_START ||
        physical >= SIM_GEN1_SURFACE_PHYS_END ||
        span > SIM_GEN1_SURFACE_PHYS_END - physical)
        return -5;

    unsigned char *arena = surf_arena_base;
    if (__builtin_expect(arena == NULL && !surf_arena_failed, 0)) {
        surf_arena_ensure();
        arena = surf_arena_base;
    }
    if (__builtin_expect(arena != NULL, 1)) {
        size_t off = (size_t)(physical - SIM_GEN1_SURFACE_PHYS_START);
        if (off <= surf_arena_len && span <= surf_arena_len - off) {
            m->base = arena;
            m->pixels = arena + off;
            m->length = surf_arena_len;
            m->cached = 1;
            return 0;
        }
    }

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
        char dbg[192];
        int dn = snprintf(dbg, sizeof dbg,
                          "UI_OBSERVE GPE.clear p1=%#x p15=%#x p16=%#x p17=%#x p18=%#x diff=%u\n",
                          request[1], request[15], request[16], request[17], request[18],
                          request[16] - request[15]);
        if (dn > 0 && dn < (int)sizeof dbg)
            (void)write(2, dbg, (size_t)dn);
        record_fatal("GPE.clear.UNSUPPORTED", request[15]);
        _exit(71);
    }
    int result = ui_range_clear(dst.pixels, span, request);
    __sync_synchronize();
    int uerr = unmap_surface(&dst);
    if (uerr || result) {
        record_fatal("GPE.clear.error", result ? (uintptr_t)result : (uintptr_t)errno);
        _exit(71);
    }
}

static uintptr_t software_present(uintptr_t params, uintptr_t b, uintptr_t c, uintptr_t d)
{
    (void)b; (void)c; (void)d;
    const unsigned char *p = (void *)params;
    size_t span = ui_present_span(p);
    if (present_completed_tid || !span) {
        if (!present_completed_tid) present_completed_tid = sim_gettid();
        return 0;
    }
    struct surface_mapping src, dst;
    if (map_surface(ui_u32(p), span, &src)) {
        record_fatal("GPE.present.source.error", errno);
        _exit(71);
    }
    if (map_surface(ui_u32(p + 4), span, &dst)) {
        record_fatal("GPE.present.destination.error", errno);
        unmap_surface(&src);
        _exit(71);
    }
    int result = ui_present_copy(dst.pixels, span, src.pixels, span, p);
    __sync_synchronize();
    if (!result) sim_on_present_pixels(dst.pixels, ui_u32(p + 4), ++sim_present_seq);
    int unmap_error = unmap_surface(&dst);
    unmap_error |= unmap_surface(&src);
    if (result || unmap_error) {
        record_fatal("GPE.present.copy.error", result ? (uintptr_t)result : (uintptr_t)errno);
        _exit(71);
    }
    present_completed_tid = sim_gettid();
    return 0;
}

static uintptr_t software_engine_wait(uintptr_t engine, uintptr_t b, uintptr_t c, uintptr_t d)
{
    uint32_t status = ui_present_take_completion(&present_completed_tid, sim_gettid(), (unsigned)engine);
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
    if (!root || *(uint32_t *)root != views_base + SIM_GEN1_ROOT_VPTR ||
        *(uint32_t *)(root + SIM_GEN1_OWNER_OFF) != views_base + SIM_GEN1_OWNER_VPTR ||
        *(uint32_t *)(root + 0x24) != manager) return;
    menu_attempted = 1;
#if SIM_GEN1_MENU_ENABLE_FN != 0
    ((void (*)(int))(views_base + SIM_GEN1_MENU_ENABLE_FN))(1);
#endif
#if SIM_GEN1_MENU_IS_OPEN_FN != 0
    if (((unsigned (*)(void))(views_base + SIM_GEN1_MENU_IS_OPEN_FN))()) return;
#endif
    ((void (*)(void *, int))(views_base + SIM_GEN1_OPEN_MENU_FN))((void *)(root + SIM_GEN1_OWNER_OFF), 0);
}

#include "ui-gemini-backend.h"
#include "ui-slow-clear.h"

struct gen1_hook_binding {
    const struct sim_gen1_hook_spec *spec;
    void *replacement;
    void *original;
};

static void thumb_jump(unsigned char *where, uintptr_t to)
{
    const unsigned char instruction[] = {0xdf,0xf8,0x00,0xf0}; /* ldr.w pc,[pc,#0] */
    memcpy(where, instruction, 4);
    uint32_t target = (uint32_t)to;
    memcpy(where + 4, &target, 4);
}

static int install_rm_hook(uintptr_t base, const struct sim_gen1_rm_hook_spec *spec,
                           entry_fn replacement, entry_fn *original)
{
    if (!spec || !spec->offset) return -1;
    unsigned char *address = (void *)(base + spec->offset);
    if (!sim_gen1_prologue_matches(address, spec->prologue, spec->prologue_mask, 12)) {
        record("RM.prologue.unsupported", spec->offset);
        return -1;
    }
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
    const struct sim_gen1_model_profile *prof = &SIM_GEN1_ACTIVE_PROFILE;
    uintptr_t base = (uintptr_t)info.dli_fbase;
    if (((uintptr_t)getter & ~(uintptr_t)1) - base != prof->sys_get_instance)
        return;

    const struct gen1_hook_binding bindings[] = {
        { &prof->draw,            (void *)observe_draw,             &original_draw },
#if SIM_GEN1_UI_LOOP_TICK != 0
        { &prof->ui_loop_tick,    (void *)observe_ui_loop_tick,     &original_ui_loop_tick },
#endif
        { &prof->init,            (void *)software_init,            NULL },
        { &prof->exit_fn,         (void *)software_exit,            NULL },
        { &prof->fill,            (void *)software_fill,            NULL },
        { &prof->blit,            (void *)software_blit,            NULL },
        { &prof->present,         (void *)software_present,         NULL },
        { &prof->engine_wait,     (void *)software_engine_wait,     &original_engine_wait },
        { &prof->headless_update, (void *)software_headless_update, NULL },
        { &prof->lz_decode,       (void *)software_lz_decode,       NULL },
        { &prof->gemini_solid,    (void *)software_gemini_solid,    NULL },
        { &prof->gemini_rect,     (void *)software_gemini_rect,     NULL },
        { &prof->gemini_quad,     (void *)software_gemini_quad,     NULL },
        { &prof->gemini_line,     (void *)software_gemini_line,     NULL },
#if SIM_GEN1_SLOW_CLEAR != 0
        { &prof->slow_clear,      (void *)software_slow_clear,      NULL },
#endif
    };
    const size_t n_hooks = sizeof bindings / sizeof bindings[0];

    for (size_t i = 0; i < n_hooks; ++i) {
        if (!bindings[i].spec->offset) continue;
        if (!sim_gen1_prologue_matches((const uint8_t *)(base + bindings[i].spec->offset),
                                       bindings[i].spec->prologue,
                                       bindings[i].spec->prologue_mask, 8)) {
            record("unsupported.prologue", bindings[i].spec->offset);
            return;
        }
    }
    unsigned char *tramp = mmap(NULL, 4096, PROT_READ|PROT_WRITE|PROT_EXEC,
                                MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
    if (tramp == MAP_FAILED) { record("mmap.error", errno); return; }
    for (size_t i = 0; i < n_hooks; ++i) {
        if (!bindings[i].spec->offset) continue;
        uintptr_t address = base + bindings[i].spec->offset;
        if (mprotect((void *)(address & ~(uintptr_t)4095), 4096, PROT_READ|PROT_WRITE|PROT_EXEC)) {
            record("mprotect.error", errno);
            munmap(tramp, 4096);
            return;
        }
        if (bindings[i].original) {
            memcpy(tramp + i * 16, (void *)address, 8);
            thumb_jump(tramp + i * 16 + 8, (address + 8) | 1);
            uintptr_t target = (uintptr_t)(tramp + i * 16) | 1;
            memcpy(bindings[i].original, &target, sizeof target);
        }
    }
    __builtin___clear_cache((char *)tramp, (char *)tramp + n_hooks * 16);
    for (size_t i = 0; i < n_hooks; ++i) {
        if (!bindings[i].spec->offset) continue;
        unsigned char *address = (void *)(base + bindings[i].spec->offset);
        thumb_jump(address, (uintptr_t)bindings[i].replacement);
        __builtin___clear_cache((char *)address, (char *)address + 8);
    }
    if (!install_rm_hook(base, &prof->rm_execute, observe_rm_execute, &original_rm_execute))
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

/* Reserve /dev/ttyAM0 exclusively for sim_transport_main (which uses sim_open_raw),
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
    return sim_open_raw(path, flags, mode);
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
    return sim_open_raw(path, flags | O_LARGEFILE, mode);
}

void *dlopen(const char *path, int flags)
{
    static void *(*native_dlopen)(const char *, int);
    if (!native_dlopen) {
#if defined(__arm__)
        native_dlopen = dlvsym(RTLD_NEXT, "dlopen", "GLIBC_2.4");
#else
        native_dlopen = (void *(*)(const char *, int))dlsym(RTLD_NEXT, "dlopen");
#endif
    }
    if (!native_dlopen) { errno = ENOSYS; return NULL; }
    void *handle = native_dlopen(path, flags);
    if (!handle && path) {
        static char logged_fails[8][128];
        static int logged_count = 0;
        int seen = 0;
        for (int i = 0; i < logged_count; ++i) {
            if (strcmp(logged_fails[i], path) == 0) { seen = 1; break; }
        }
        if (!seen && logged_count < 8) {
            const char *err = dlerror();
            snprintf(logged_fails[logged_count++], sizeof logged_fails[0], "%s", path);
            sim_tline("SIM_DLOPEN_FAIL path=%s err=%s\n", path, err ? err : "unknown");
        }
    }
    if (handle && path && strstr(path, "libObj.so"))
        install(handle);
    if (handle && path && strstr(path, "viewUnified2.so")) {
        void *factory = dlsym(handle, "ViewRootSelectorToInstance");
        Dl_info info;
        if (factory && dladdr(factory, &info) &&
            (((uintptr_t)factory & ~(uintptr_t)1) - (uintptr_t)info.dli_fbase == SIM_GEN1_VIEW_ROOT_SELECTOR)) {
            views_base = (uintptr_t)info.dli_fbase;
            record("native.menu.views.base", views_base);
        }
    }
    return handle;
}

int dlclose(void *handle)
{
    /* Sony libObj.so:0x8a5076 can call dlclose(NULL) after a failed dlopen() lands in loaded_libs.
     * Copy through volatile so -O3 cannot elide the guard via glibc's nonnull attribute on dlclose. */
    void *volatile vh = handle;
    if (!vh) return 0;
    static int (*native_dlclose)(void *);
    if (!native_dlclose) {
#if defined(__arm__)
        native_dlclose = dlvsym(RTLD_NEXT, "dlclose", "GLIBC_2.4");
#else
        native_dlclose = (int (*)(void *))dlsym(RTLD_NEXT, "dlclose");
#endif
    }
    if (!native_dlclose) { errno = ENOSYS; return -1; }
    return native_dlclose(handle);
}

/* Table-driven generic OSAL IPC shims for absent hardware DSP/RF queues.
 * Queue 0x0092026f (temperature) is deliberately NOT in this table so RTLD_NEXT
 * delegates it straight to libsim-temp-stub.so.
 * Queue 0x011006e9 is left untouched until confirmed receiver-less in guest libs.
 * osal_snd_sync_direct (0x0090013d/0x00900141) is left unhooked until its exact
 * parameter count/signature is verified against guest libosal. */
struct sim_osal_sync_stub_entry {
    uint32_t queue;
    const char *label;
    int seen;
};

static struct sim_osal_sync_stub_entry sim_osal_sync_stubs[] = {
    { 0x00924220u, "OSAL.sync.audio_level_meter", 0 },
    { 0x014d8417u, "OSAL.sync.airplane_rf",       0 },
    { 0x0147840cu, "OSAL.sync.wifi_net",          0 },
    { 0x00920572u, "OSAL.sync.apo_power",         0 },
};

int osal_snd_sync_msg(uint32_t queue, void *message)
{
    static int (*native_sync)(uint32_t, void *);
    for (size_t i = 0; i < sizeof sim_osal_sync_stubs / sizeof sim_osal_sync_stubs[0]; ++i) {
        if (sim_osal_sync_stubs[i].queue == queue) {
            if (!__sync_lock_test_and_set(&sim_osal_sync_stubs[i].seen, 1)) {
                record(sim_osal_sync_stubs[i].label, queue);
            }
            return 0;
        }
    }
    if (!native_sync) native_sync = dlsym(RTLD_NEXT, "osal_snd_sync_msg");
    if (!native_sync) return -1;
    return native_sync(queue, message);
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
