/* Fast zero-overhead headless commit gate for zve10-sim.
 * Adapted from chocotan/zve10-qemu (Copyright (c) 2026 chocotan, MIT License).
 * Acquires Sony's output semaphore and retires references via 0x6fafb9 without
 * per-frame 614KB malloc/memcpy/fsync("/tmp/zve10-headless.json") overhead.
 */
#ifndef ZVE10_UI_HEADLESS_H
#define ZVE10_UI_HEADLESS_H

#include <dlfcn.h>
#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#ifndef UI_HEADLESS_FN
#define UI_HEADLESS_FN(offset, type) ((type)(object_base + (offset)))
#endif

enum { HEADLESS_BYTES = 640 * 480 * 2, HEADLESS_MAX_PAGES = 151 };
struct headless_segment { uint64_t physical; size_t offset, length; };
struct headless_snapshot {
    unsigned char *pixels;
    uint32_t bitmap, physical, key;
    unsigned index, segments;
    uint64_t frame, fingerprint;
    unsigned char descriptor[32];
    struct headless_segment page[HEADLESS_MAX_PAGES];
};
static uint64_t headless_native_frames;
static unsigned native_glyph_draws, native_glyph_images;
static uintptr_t native_glyph_bitmaps[64];

static void headless_fail(const char *phase, uintptr_t detail)
{
    record(phase, detail);
    _exit(71);
}
static inline uint32_t headless_u32(const void *p)
{
    uint32_t value;
    memcpy(&value, p, sizeof value);
    return value;
}
static uint64_t headless_fingerprint(const unsigned char *pixels, size_t length)
{
    uint64_t value = UINT64_C(0xcbf29ce484222325);
    for (size_t i = 0; i < length; ++i)
        value = (value ^ pixels[i]) * UINT64_C(0x100000001b3);
    return value;
}

static uintptr_t software_headless_update(uintptr_t records, uintptr_t count,
                                          uintptr_t unused2, uintptr_t unused3)
{
    (void)unused2; (void)unused3;
    if (!object_base || count < 1 || count > 2 ||
        records != object_base + 0x145d0f0 + 0xb0 ||
        headless_u32((void *)(object_base + 0x145d0f0 + 0x5c)) != count ||
        headless_u32((void *)(object_base + 0x145dbc0)) != object_base + 0x6f6cf7 ||
        headless_u32((void *)(object_base + 0x145dbb8)) != object_base + 0x145d0f0)
        headless_fail("headless.error.transaction", records);
    uint32_t sid = headless_u32((void *)(object_base + 0x145dbc4));
    static int (*wait_sem)(uint32_t, uint32_t) = NULL;
    if (!wait_sem) wait_sem = dlsym(RTLD_NEXT, "osal_wai_sem_tmo");
    if (!wait_sem) wait_sem = dlsym(RTLD_DEFAULT, "osal_wai_sem_tmo");
    if (!sid || !wait_sem) headless_fail("headless.error.gate", sid);
    int status = wait_sem(sid, UINT32_MAX);
    if (status) headless_fail("headless.error.gate_wait", (uintptr_t)(intptr_t)status);
    headless_native_frames++;
    /* Signal acquired gate, retire bitmap references, and unlock manager. */
    UI_HEADLESS_FN(0x6fafb9, void (*)(void))();
    return 0;
}

#endif
