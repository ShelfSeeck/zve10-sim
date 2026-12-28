/* Gen3 BIONZ XR2 (AArch64 CXD90201 / Sony A7M5 "a7v") virtual LCD & UART bridge definitions. */
#ifndef SIM_GEN3_BRIDGE_H
#define SIM_GEN3_BRIDGE_H

#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIM_GEN3_MODEL_DEFAULT    "a7m5"
#define SIM_GEN3_SOC_NAME         "CXD90201"

/* Virtual LCD physical RAM window on CXD90201 */
#define SIM_GEN3_LCD_PHYS_START   UINT64_C(0x2F0000000)
#define SIM_GEN3_LCD_PHYS_END     UINT64_C(0x2F0800000)
#define SIM_GEN3_LCD_RANGE_BYTES  (SIM_GEN3_LCD_PHYS_END - SIM_GEN3_LCD_PHYS_START)

#define SIM_GEN3_LCD_WIDTH        640u
#define SIM_GEN3_LCD_HEIGHT       480u
#define SIM_GEN3_LCD_BPP          2u
#define SIM_GEN3_LCD_STRIDE       (SIM_GEN3_LCD_WIDTH * SIM_GEN3_LCD_BPP)
#define SIM_GEN3_LCD_BYTES        (SIM_GEN3_LCD_WIDTH * SIM_GEN3_LCD_HEIGHT * SIM_GEN3_LCD_BPP)
#define SIM_GEN3_LCD_FORMAT_RGBA4444 1u

#define SIM_GEN3_FRAME_MAGIC      UINT32_C(0x334E4547) /* "GEN3" LE */

struct sim_gen3_frame_hdr {
    uint32_t magic;
    uint16_t width;
    uint16_t height;
    uint32_t pixel_format;
    uint32_t stride;
    uint64_t phys_addr;
    uint64_t seq;
    uint64_t fnv1a64;
};

_Static_assert(sizeof(struct sim_gen3_frame_hdr) == 40u, "sim_gen3_frame_hdr must be 40 bytes");
_Static_assert(SIM_GEN3_LCD_BYTES == 614400u, "Gen3 LCD frame must be 640x480 RGBA4444 (614400 bytes)");
_Static_assert(SIM_GEN3_LCD_RANGE_BYTES == UINT64_C(0x800000), "Gen3 LCD window must be 8 MiB");

static inline int sim_gen3_lcd_phys_valid(uint64_t phys, size_t len)
{
    if (len == 0u || len > SIM_GEN3_LCD_RANGE_BYTES) return 0;
    if (phys < SIM_GEN3_LCD_PHYS_START || phys >= SIM_GEN3_LCD_PHYS_END) return 0;
    if ((uint64_t)len > SIM_GEN3_LCD_PHYS_END - phys) return 0;
    return 1;
}

static inline uint64_t sim_gen3_fnv1a64(const uint8_t *data, size_t len)
{
    uint64_t h = UINT64_C(0xcbf29ce484222325);
    if (!data || len == 0u) return h;
    for (size_t i = 0; i < len; ++i) {
        h ^= (uint64_t)data[i];
        h *= UINT64_C(0x100000001b3);
    }
    return h;
}

static inline void sim_gen3_init_frame_hdr(struct sim_gen3_frame_hdr *hdr,
                                           uint64_t phys, uint64_t seq,
                                           const uint8_t *pixels, size_t len)
{
    memset(hdr, 0, sizeof *hdr);
    hdr->magic = SIM_GEN3_FRAME_MAGIC;
    hdr->width = SIM_GEN3_LCD_WIDTH;
    hdr->height = SIM_GEN3_LCD_HEIGHT;
    hdr->pixel_format = SIM_GEN3_LCD_FORMAT_RGBA4444;
    hdr->stride = SIM_GEN3_LCD_STRIDE;
    hdr->phys_addr = phys;
    hdr->seq = seq;
    hdr->fnv1a64 = sim_gen3_fnv1a64(pixels, len);
}

static inline int sim_gen3_format_frame_line(char *out, size_t cap,
                                             uint64_t seq, uint64_t phys,
                                             uint32_t draw_us)
{
    if (!out || cap == 0u || !sim_gen3_lcd_phys_valid(phys, SIM_GEN3_LCD_BYTES)) return -1;
    int n = snprintf(out, cap, "UI_FRAME %" PRIu64 " %016" PRIx64 " %u\n",
                     seq, phys, (unsigned)draw_us);
    if (n <= 0 || (size_t)n >= cap) return -1;
    return n;
}

static inline int sim_gen3_parse_frame_line(const char *line,
                                            uint64_t *out_seq,
                                            uint64_t *out_phys,
                                            uint32_t *out_draw_us)
{
    if (!line || strncmp(line, "UI_FRAME ", 9) != 0) return -1;
    unsigned long long seq = 0, phys = 0;
    unsigned int draw_us = 0;
    char extra[4] = {0};
    if (sscanf(line + 9, "%llu %llx %u %3s", &seq, &phys, &draw_us, extra) != 3) {
        return -1;
    }
    if (!sim_gen3_lcd_phys_valid((uint64_t)phys, SIM_GEN3_LCD_BYTES)) return -2;
    if (out_seq) *out_seq = (uint64_t)seq;
    if (out_phys) *out_phys = (uint64_t)phys;
    if (out_draw_us) *out_draw_us = (uint32_t)draw_us;
    return 0;
}

static inline int sim_gen3_format_ready_line(char *out, size_t cap, const char *model_id)
{
    if (!out || cap == 0u) return -1;
    const char *m = (model_id && *model_id) ? model_id : SIM_GEN3_MODEL_DEFAULT;
    int n = snprintf(out, cap,
                     "SIM_HARNESS_READY gen3 model=%s soc=%s lcd=0x%" PRIx64 "..0x%" PRIx64 "\n",
                     m, SIM_GEN3_SOC_NAME, SIM_GEN3_LCD_PHYS_START, SIM_GEN3_LCD_PHYS_END);
    if (n <= 0 || (size_t)n >= cap) return -1;
    return n;
}

#endif
