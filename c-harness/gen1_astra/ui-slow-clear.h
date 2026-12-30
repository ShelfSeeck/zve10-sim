/* Native slow clear hook (parameterized for Gen1 Astra models that provide slow_clear).
 * Adapted from chocotan/zve10-qemu (Copyright (c) 2026 chocotan, MIT License).
 */
#ifndef UI_SLOW_CLEAR_H
#define UI_SLOW_CLEAR_H

#ifndef SIM_GEN1_SLOW_CLEAR_GL_FN
#define SIM_GEN1_SLOW_CLEAR_GL_FN       0x7bbb41u
#define SIM_GEN1_SLOW_CLEAR_OUTER_OFF   0x145cbc8u
#define SIM_GEN1_SLOW_CLEAR_OUTER_VPTR  0x13bf558u
#define SIM_GEN1_SLOW_CLEAR_POST_FN     0x791e91u
#endif

#if defined(SIM_GEN1_SLOW_CLEAR) && SIM_GEN1_SLOW_CLEAR != 0
static uintptr_t software_slow_clear(uintptr_t thread, uintptr_t mask, uintptr_t c, uintptr_t d)
{
    (void)c; (void)d;
    if (mask != 0x4500 && mask != 0x500) gemini_cpu_unsupported("GPE.clear.slow.mask", mask);
    uintptr_t gl = ((uintptr_t (*)(uintptr_t))(object_base + SIM_GEN1_SLOW_CLEAR_GL_FN))(thread);
    uintptr_t outer = ui_u32((void *)(object_base + SIM_GEN1_SLOW_CLEAR_OUTER_OFF));
    if (!gemini_cpu_pointer(outer, 0x14) || ui_u32((void *)outer) != object_base + SIM_GEN1_SLOW_CLEAR_OUTER_VPTR)
        gemini_cpu_unsupported("GPE.clear.slow.outer", outer);
    uintptr_t s = ui_u32((void *)(outer + 0x10)), target[6];
    if (!gemini_cpu_pointer(s, 0x174) || ui_u32((void *)s) != object_base + SIM_GEN1_GEMINI_STATE_VPTR ||
        !gemini_cpu_current(s) || gemini_cpu_target(s, target) || gl != target[3] ||
        !*(unsigned char *)(gl + 0x1875) || *(unsigned char *)(gl + 0x1876) ||
        ui_u32((void *)(gl + 0x1878)) != target[5] || ui_u32((void *)(gl + 0x1880)) != 640 ||
        ui_u32((void *)(gl + 0x1884)) != 480 || ui_u32((void *)(gl + 0x1888)) != 4 ||
        ui_u32((void *)(gl + 0x698)) != 0x01010101 || ui_u32((void *)(gl + 0x69c)) ||
        ui_u32((void *)(gl + 0x6a0)) != UINT32_MAX || ui_u32((void *)(gl + 0x6a8)) ||
        ui_u32((void *)(gl + 0x6ac)) || ui_u32((void *)(gl + 0x6b0)) || ui_u32((void *)(gl + 0x6b4)))
        gemini_cpu_unsupported("GPE.clear.slow.state", gl);
    uint32_t rect[4] = {0, 0, 640, 480};
    if (*(unsigned char *)(gl + 0x608))
        for (unsigned i = 0; i < 4; ++i) rect[i] = ui_u32((void *)(gl + 0x60c + i * 4));
    if (rect[0] > 640 || rect[1] > 480 || rect[2] > 640 - rect[0] || rect[3] > 480 - rect[1])
        gemini_cpu_unsupported("GPE.clear.slow.scissor", rect[0]);
#if SIM_GEN1_GEMINI_FINISH_FN != 0
    ((void (*)(void))(object_base + SIM_GEN1_GEMINI_FINISH_FN))();
#endif
    if (mask & 0x4000) {
        struct surface_mapping mapping;
        if (map_surface((uint32_t)target[5], UI_PRESENT_BYTES, &mapping))
            gemini_cpu_unsupported("GPE.clear.slow.map", target[5]);
        int result = ui_slow_clear_pixels(mapping.pixels, UI_PRESENT_BYTES, rect);
        unmap_surface(&mapping);
        if (result) gemini_cpu_unsupported("GPE.clear.slow.copy", (uintptr_t)result);
    }
    ((void (*)(uintptr_t))(object_base + SIM_GEN1_SLOW_CLEAR_POST_FN))(gl);
    return 0;
}
#endif
#endif
