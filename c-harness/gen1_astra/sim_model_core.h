/* Gen1 Astra ModelManager core: exposure ladders, DataService packers, DCF playback scanner.
 * Pure helpers compile standalone on host (SIM_MODEL_BRIDGE_HOST_TEST) for ASan/UBSan tests. */
#ifndef SIM_MODEL_CORE_H
#define SIM_MODEL_CORE_H

#include <dirent.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../common/sim_wire.h"
#include "sim_cam_stack.h"

/* ============================================================================
 * 1. Portable 1/3-Stop Exposure Ladders & Firmware Enum Conversions
 * ============================================================================ */

/* Sony ZV-E10 ModelCamera ISO enum (viewUnified2.so:0x5bc54c / table 0xd70258):
 *   58 (0x3a) = AUTO; 7..41 = 40..102400 in 1/3-stop increments. */
#define SIM_FW_ISO_AUTO      58
#define SIM_FW_ISO_MIN_IDX   7
#define SIM_FW_ISO_MAX_IDX   41
#define SIM_ISO_LADDER_LEN   35

static const int sim_iso_ladder[SIM_ISO_LADDER_LEN] = {
    40, 50, 64, 80,                                  /* 7..10 */
    100, 125, 160, 200, 250, 320, 400, 500, 640,     /* 11..19 */
    800, 1000, 1250, 1600, 2000, 2500, 3200, 4000,   /* 20..27 */
    5000, 6400, 8000, 10000, 12800, 16000, 20000,    /* 28..34 */
    25600, 32000, 40000, 51200, 64000, 80000, 102400 /* 35..41 */
};

SIM_MAYBE_UNUSED static int sim_iso_to_model(int iso)
{
    if (iso <= 0) return SIM_FW_ISO_AUTO;
    int best_i = 0;
    int best_diff = abs(iso - sim_iso_ladder[0]);
    for (int i = 1; i < SIM_ISO_LADDER_LEN; ++i) {
        int d = abs(iso - sim_iso_ladder[i]);
        if (d < best_diff) {
            best_diff = d;
            best_i = i;
        }
    }
    return SIM_FW_ISO_MIN_IDX + best_i;
}

SIM_MAYBE_UNUSED static int sim_iso_from_model(int model_iso)
{
    if (model_iso == SIM_FW_ISO_AUTO || model_iso <= 0) return 0;
    if (model_iso < SIM_FW_ISO_MIN_IDX) return sim_iso_ladder[0];
    if (model_iso > SIM_FW_ISO_MAX_IDX) return sim_iso_ladder[SIM_ISO_LADDER_LEN - 1];
    return sim_iso_ladder[model_iso - SIM_FW_ISO_MIN_IDX];
}

/* Backup key 0x010708bf exposure dial byte value
 * (viewUnified2.so CmnViewExpMode::openNextShootingView 0x6d26ea..0x6d2874):
 *   Still: 0x01=AUTO, 0x02=P, 0x03=A, 0x04=S, 0x05=M;
 *   Movie: 0x14 (Movie P/A/S/M -> ViewMovieRecPatch 0x20000012);
 *   S&Q:   0x27 (S&Q -> ViewMovieRecPatch 0x20000013). */
SIM_MAYBE_UNUSED static uint8_t sim_exp_mode_to_bkup_val(int exp_mode)
{
    switch (exp_mode) {
    case SIM_CAM_EXP_AUTO: return 0x01u;
    case SIM_CAM_EXP_P:    return 0x02u;
    case SIM_CAM_EXP_A:    return 0x03u;
    case SIM_CAM_EXP_S:    return 0x04u;
    case SIM_CAM_EXP_M:    return 0x05u;
    default:               return 0x02u;
    }
}

SIM_MAYBE_UNUSED static uint8_t sim_shoot_exp_to_bkup_val(int shoot_mode, int exp_mode)
{
    if (shoot_mode == SIM_CAM_SHOOT_MOVIE) return 0x14u;
    if (shoot_mode == SIM_CAM_SHOOT_SQ)    return 0x27u;
    return sim_exp_mode_to_bkup_val(exp_mode);
}

/* ViewStlrec boot element (viewUnified2.so CmnViewExpMode::openNextShootingView 0x6d28ac..0x6d28bc):
 *   1=AUTO (0x01), 3=P (0x02), 4=A (0x03), 5=S (0x04), 6=M (0x05). */
SIM_MAYBE_UNUSED static uint32_t sim_exp_mode_to_rec_view(int exp_mode)
{
    switch (exp_mode) {
    case SIM_CAM_EXP_AUTO: return 1u;
    case SIM_CAM_EXP_P:    return 3u;
    case SIM_CAM_EXP_A:    return 4u;
    case SIM_CAM_EXP_S:    return 5u;
    case SIM_CAM_EXP_M:    return 6u;
    default:               return 3u;
    }
}

/* Standard 1/3-stop F-number ladder in F*10 (F1.0 .. F64). */
static const int sim_aperture_x10_ladder[] = {
    10, 11, 12, 14, 16, 18, 20, 22, 25, 28,
    32, 35, 40, 45, 50, 56, 63, 71, 80, 90,
    100, 110, 130, 140, 160, 180, 200, 220,
    250, 290, 320, 360, 400, 450, 510, 570, 640
};

SIM_MAYBE_UNUSED static int sim_step_aperture_x10(int cur_x10, int delta,
                                                  int open_ap_x100, int min_ap_x100)
{
    const int n = (int)(sizeof sim_aperture_x10_ladder / sizeof sim_aperture_x10_ladder[0]);
    int lo = (open_ap_x100 > 0) ? (open_ap_x100 / 10) : 10;
    int hi = (min_ap_x100 >= open_ap_x100 && min_ap_x100 > 0) ? (min_ap_x100 / 10) : 640;
    if (hi < lo) hi = lo;

    int best = 0;
    int best_d = abs(cur_x10 - sim_aperture_x10_ladder[0]);
    for (int i = 1; i < n; ++i) {
        int d = abs(cur_x10 - sim_aperture_x10_ladder[i]);
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    int idx = best + delta;
    if (idx < 0) idx = 0;
    if (idx >= n) idx = n - 1;
    int val = sim_aperture_x10_ladder[idx];
    if (val < lo) val = lo;
    if (val > hi) val = hi;
    return val;
}

/* Standard 1/3-stop shutter speed ladder ordered slowest (30s) -> fastest (1/4000s). */
typedef struct {
    int num;
    int den;
} sim_shutter_frac_t;

static const sim_shutter_frac_t sim_shutter_ladder[] = {
    {30, 1},   {25, 1},   {20, 1},   {15, 1},   {13, 1},   {10, 1},
    {8, 1},    {6, 1},    {5, 1},    {4, 1},    {32, 10},  {25, 10},
    {2, 1},    {16, 10},  {13, 10},  {1, 1},    {8, 10},   {6, 10},
    {5, 10},   {4, 10},   {1, 3},    {1, 4},    {1, 5},    {1, 6},
    {1, 8},    {1, 10},   {1, 13},   {1, 15},   {1, 20},   {1, 25},
    {1, 30},   {1, 40},   {1, 50},   {1, 60},   {1, 80},   {1, 100},
    {1, 125},  {1, 160},  {1, 200},  {1, 250},  {1, 320},  {1, 400},
    {1, 500},  {1, 640},  {1, 800},  {1, 1000}, {1, 1250}, {1, 1600},
    {1, 2000}, {1, 2500}, {1, 3200}, {1, 4000}
};

static inline uint64_t sim_shutter_us(int num, int den)
{
    if (num <= 0 || den <= 0) return 8000ull; /* 1/125s fallback */
    return ((uint64_t)(unsigned)num * 1000000ull) / (uint64_t)(unsigned)den;
}

SIM_MAYBE_UNUSED static void sim_step_shutter(int cur_num, int cur_den, int delta,
                                              int *out_num, int *out_den)
{
    const int n = (int)(sizeof sim_shutter_ladder / sizeof sim_shutter_ladder[0]);
    uint64_t cur_us = sim_shutter_us(cur_num, cur_den);
    int best = 0;
    uint64_t best_d = UINT64_MAX;
    for (int i = 0; i < n; ++i) {
        uint64_t u = sim_shutter_us(sim_shutter_ladder[i].num, sim_shutter_ladder[i].den);
        uint64_t d = (cur_us >= u) ? (cur_us - u) : (u - cur_us);
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    int idx = best + delta;
    if (idx < 0) idx = 0;
    if (idx >= n) idx = n - 1;
    if (out_num) *out_num = sim_shutter_ladder[idx].num;
    if (out_den) *out_den = sim_shutter_ladder[idx].den;
}

SIM_MAYBE_UNUSED static int sim_ev_x10_to_steps(int ev_x10)
{
    return (ev_x10 * 3 + (ev_x10 >= 0 ? 5 : -5)) / 10;
}

SIM_MAYBE_UNUSED static int sim_steps_to_ev_x10(int steps)
{
    return (steps * 10 + (steps >= 0 ? 1 : -1)) / 3;
}

/* ModelStillRec (0x0f, 0x28) flash mode mapping (viewUnified2.so:0x7046d2):
 *   sim_cam_state: 0=OFF, 1=AUTO, 2=FILL, 3=SLOW, 4=REAR, 5=WIRELESS
 *   firmware:      2=OFF, 1=AUTO, 0=FILL, 3=SLOW, 4=REAR, 6=WIRELESS */
SIM_MAYBE_UNUSED static int sim_flash_mode_to_fw(int mode)
{
    switch (mode) {
    case SIM_CAM_FLASH_OFF:      return 2;
    case SIM_CAM_FLASH_AUTO:     return 1;
    case SIM_CAM_FLASH_FILL:     return 0;
    case SIM_CAM_FLASH_SLOW:     return 3;
    case SIM_CAM_FLASH_REAR:     return 4;
    case SIM_CAM_FLASH_WIRELESS: return 6;
    default:                     return 1;
    }
}

SIM_MAYBE_UNUSED static int sim_flash_mode_from_fw(int fw)
{
    switch (fw) {
    case 2: return SIM_CAM_FLASH_OFF;
    case 1: return SIM_CAM_FLASH_AUTO;
    case 0: return SIM_CAM_FLASH_FILL;
    case 3: return SIM_CAM_FLASH_SLOW;
    case 4: return SIM_CAM_FLASH_REAR;
    case 6: return SIM_CAM_FLASH_WIRELESS;
    default: return SIM_CAM_FLASH_AUTO;
    }
}

/* ModelCamera (0x0b, 0x0e) FocusMode / AFMode mapping (#102):
 *   sim_cam_state.focus_mode: 0=AF-S, 1=AF-C, 2=DMF, 3=MF
 *   fmode (0x125/0x126): 0=AF, 1=MF, 2=DMF
 *   afmode (0x128/0x129): 1=AF-S, 2=AF-A, 3=AF-C, 4=DMF, 5=MF */
SIM_MAYBE_UNUSED static void sim_focus_mode_to_fw(int focus_mode, int *out_fmode, int *out_afmode)
{
    int fm = 0, af = 1;
    switch (focus_mode) {
    case 0: fm = 0; af = 1; break; /* AF-S */
    case 1: fm = 0; af = 3; break; /* AF-C */
    case 2: fm = 2; af = 4; break; /* DMF */
    case 3: fm = 1; af = 5; break; /* MF */
    default: fm = 0; af = 1; break;
    }
    if (out_fmode) *out_fmode = fm;
    if (out_afmode) *out_afmode = af;
}

SIM_MAYBE_UNUSED static int sim_focus_mode_from_fw(int has_fmode, int fmode, int has_afmode, int afmode)
{
    if (has_afmode) {
        if (afmode == 5) return 3; /* MF */
        if (afmode == 4) return 2; /* DMF */
        if (afmode == 3) return 1; /* AF-C */
        return 0;                  /* AF-S / AF-A */
    }
    if (has_fmode) {
        if (fmode == 1) return 3; /* MF */
        if (fmode == 2) return 2; /* DMF */
        return 0;                 /* AF */
    }
    return 0;
}

/* ============================================================================
 * 2. DataService Buffer Packer (DM_DATAID 0..5)
 * ============================================================================ */

SIM_MAYBE_UNUSED static int sim_ds_fill_buf(int dm_id, unsigned char *buf, size_t cap,
                                            const sim_cam_state_t *st)
{
    if (!buf || !st) return -1;
    if (dm_id == 0) {
        if (cap < 32u) return -1;
        memset(buf, 0, 32u);
        uint16_t cur = (uint16_t)(st->aperture_x10 * 10);
        uint16_t open_ap = (uint16_t)st->open_ap;
        uint16_t min_ap = (uint16_t)st->min_ap;
        uint16_t valid = (st->open_ap > 0) ? 1u : 0u;
        memcpy(buf + 0x00, &cur, 2);
        memcpy(buf + 0x06, &open_ap, 2);
        memcpy(buf + 0x08, &min_ap, 2);
        memcpy(buf + 0x0a, &valid, 2);
        return 32;
    }
    if (dm_id == 1) {
        if (cap < 32u) return -1;
        memset(buf, 0, 32u);
        uint16_t cur_num = (uint16_t)st->shutter_num;
        uint16_t cur_den = (uint16_t)st->shutter_den;
        uint16_t min_num = 1u;
        uint16_t min_den = 4000u;
        uint16_t max_num = 30u;
        uint16_t max_den = 1u;
        uint16_t valid = 1u;
        memcpy(buf + 0x00, &cur_num, 2);
        memcpy(buf + 0x02, &cur_den, 2);
        memcpy(buf + 0x04, &min_num, 2);
        memcpy(buf + 0x06, &min_den, 2);
        memcpy(buf + 0x08, &max_num, 2);
        memcpy(buf + 0x0a, &max_den, 2);
        memcpy(buf + 0x0e, &valid, 2);
        memcpy(buf + 0x12, &valid, 2);
        return 32;
    }
    if (dm_id == 2) {
        if (cap < 32u) return -1;
        memset(buf, 0, 32u);
        uint16_t status = 2u; /* ACT_ExposureCompensation_Classic requires status == 2 (valid) */
        int8_t ev_steps = (int8_t)sim_ev_x10_to_steps(st->ev_x10);
        uint16_t step_denom = 2u; /* ACT_IconExposureCompensation: 2=1/3 EV (div 3), 3=1/2 EV (div 2) */
        memcpy(buf + 0x02, &status, 2);
        buf[0x07] = (unsigned char)ev_steps;
        memcpy(buf + 0x0a, &step_denom, 2);
        return 32;
    }
    if (dm_id == 4) {
        if (cap < 64u) return -1;
        memset(buf, 0, 64u);
        buf[0x00] = st->af_locked ? ((st->focus_mode == 1) ? 4u : 1u) : 0u;
        uint16_t zpos = 0u;
        if (st->max_focal > st->min_focal && st->focal_x10 >= st->min_focal) {
            int span = st->max_focal - st->min_focal;
            int off = st->focal_x10 - st->min_focal;
            if (off > span) off = span;
            zpos = (uint16_t)((off * 100) / span);
        }
        memcpy(buf + 0x14, &zpos, 2);
        buf[0x1e] = (st->max_focal > st->min_focal) ? 1u : 0u;
        buf[0x2b] = 0u; /* never suppress green AF lock dot */
        return 64;
    }
    if (dm_id == 5) {
        if (cap < 32u) return -1;
        memset(buf, 0, 32u);
        uint16_t rem = 99u;
        memcpy(buf + 0x00, &rem, 2);
        memcpy(buf + 0x02, &rem, 2);
        return 32;
    }
    return -1;
}

/* ============================================================================
 * 3. Live DCF Photo Scanner & Playback State Machine
 * ============================================================================ */

#define SIM_PB_MAX_PHOTOS 512

typedef struct {
    char rel_path[96];
    uint16_t folder_num;
    uint16_t file_num;
    uint32_t file_size;
    uint32_t mtime;
    uint8_t protected_flag;
    uint8_t rating;      /* 0..5 */
    uint8_t orientation; /* 0..3 */
    uint8_t dpof_copies; /* 0..99 */
} sim_pb_photo_t;

typedef struct {
    int active;
    int scanned;
    int count;
    int index; /* 0-based into photos[] */
    sim_pb_photo_t photos[SIM_PB_MAX_PHOTOS];
} sim_pb_state_t;

static pthread_mutex_t sim_pb_mtx = PTHREAD_MUTEX_INITIALIZER;
SIM_MAYBE_UNUSED static sim_pb_state_t sim_pb_state;

static int sim_pb_is_jpg_name(const char *name)
{
    if (!name || name[0] == '.') return 0;
    size_t len = strlen(name);
    if (len >= 7u && strcmp(name + len - 7u, ".simtmp") == 0) return 0;
    const char *dot = strrchr(name, '.');
    if (!dot) return 0;
    char ext[8];
    size_t elen = strlen(dot + 1);
    if (elen == 0u || elen >= sizeof ext) return 0;
    for (size_t i = 0; i < elen; ++i) {
        unsigned char c = (unsigned char)dot[1 + i];
        ext[i] = (char)((c >= 'a' && c <= 'z') ? (c - ('a' - 'A')) : c);
    }
    ext[elen] = '\0';
    return (!strcmp(ext, "JPG") || !strcmp(ext, "JPEG")) ? 1 : 0;
}

static uint16_t sim_pb_parse_leading_u16(const char *s)
{
    unsigned v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (unsigned)(*s - '0');
        if (v > 65535u) return 65535u;
        ++s;
    }
    return (uint16_t)v;
}

static uint16_t sim_pb_parse_dcf_file_num(const char *name)
{
    const char *p = name;
    while (*p && (*p < '0' || *p > '9')) ++p;
    return sim_pb_parse_leading_u16(p);
}

static int sim_pb_cmp_photo(const void *a, const void *b)
{
    const sim_pb_photo_t *pa = (const sim_pb_photo_t *)a;
    const sim_pb_photo_t *pb = (const sim_pb_photo_t *)b;
    return strcmp(pa->rel_path, pb->rel_path);
}

SIM_MAYBE_UNUSED static int sim_pb_scan_dir(sim_pb_state_t *pb, const char *sd_root)
{
    if (!pb || !sd_root) return 0;
    char prev_path[96];
    prev_path[0] = '\0';
    if (pb->count > 0 && pb->index >= 0 && pb->index < pb->count) {
        snprintf(prev_path, sizeof prev_path, "%s", pb->photos[pb->index].rel_path);
    }

    /* Preserve per-photo transient metadata (rating, orientation, dpof) across rescans. */
    typedef struct {
        char rel_path[96];
        uint8_t rating;
        uint8_t orientation;
        uint8_t dpof_copies;
    } sim_pb_meta_t;
    int prev_cnt = pb->count;
    sim_pb_meta_t *prev_meta = NULL;
    if (prev_cnt > 0) {
        prev_meta = (sim_pb_meta_t *)malloc((size_t)prev_cnt * sizeof(sim_pb_meta_t));
        if (prev_meta) {
            for (int i = 0; i < prev_cnt; ++i) {
                memcpy(prev_meta[i].rel_path, pb->photos[i].rel_path, sizeof prev_meta[i].rel_path);
                prev_meta[i].rating      = pb->photos[i].rating;
                prev_meta[i].orientation = pb->photos[i].orientation;
                prev_meta[i].dpof_copies = pb->photos[i].dpof_copies;
            }
        }
    }

    pb->count = 0;
    pb->scanned = 1;

    char dcim_dir[256];
    snprintf(dcim_dir, sizeof dcim_dir, "%s/DCIM", sd_root);
    DIR *dd = opendir(dcim_dir);
    if (!dd) {
        free(prev_meta);
        pb->index = 0;
        return 0;
    }

    struct dirent *fde;
    while ((fde = readdir(dd)) != NULL && pb->count < SIM_PB_MAX_PHOTOS) {
        if (fde->d_name[0] == '.') continue;
        if (strlen(fde->d_name) > 32u) continue;
        char sub_path[640];
        snprintf(sub_path, sizeof sub_path, "%s/%s", dcim_dir, fde->d_name);
        struct stat dst;
        if (stat(sub_path, &dst) != 0 || !S_ISDIR(dst.st_mode)) continue;

        uint16_t folder_num = sim_pb_parse_leading_u16(fde->d_name);
        DIR *sd = opendir(sub_path);
        if (!sd) continue;
        struct dirent *jde;
        while ((jde = readdir(sd)) != NULL && pb->count < SIM_PB_MAX_PHOTOS) {
            if (!sim_pb_is_jpg_name(jde->d_name)) continue;
            if (strlen(jde->d_name) > 48u) continue;
            char full_jpg[1024];
            snprintf(full_jpg, sizeof full_jpg, "%s/%s", sub_path, jde->d_name);
            struct stat jst;
            if (stat(full_jpg, &jst) != 0 || !S_ISREG(jst.st_mode)) continue;

            sim_pb_photo_t *ent = &pb->photos[pb->count++];
            memset(ent, 0, sizeof *ent);
            snprintf(ent->rel_path, sizeof ent->rel_path, "DCIM/%.32s/%.48s", fde->d_name, jde->d_name);
            ent->folder_num = folder_num ? folder_num : 100u;
            ent->file_num = sim_pb_parse_dcf_file_num(jde->d_name);
            ent->file_size = (uint32_t)jst.st_size;
            ent->mtime = (uint32_t)jst.st_mtime;
            ent->protected_flag = ((jst.st_mode & 0222) == 0) ? 1u : 0u;
            if (prev_meta) {
                for (int k = 0; k < prev_cnt; ++k) {
                    if (strcmp(prev_meta[k].rel_path, ent->rel_path) == 0) {
                        ent->rating      = prev_meta[k].rating;
                        ent->orientation = prev_meta[k].orientation;
                        ent->dpof_copies = prev_meta[k].dpof_copies;
                        break;
                    }
                }
            }
        }
        closedir(sd);
    }
    closedir(dd);
    free(prev_meta);

    if (pb->count > 1) {
        qsort(pb->photos, (size_t)pb->count, sizeof pb->photos[0], sim_pb_cmp_photo);
    }

    if (pb->count == 0) {
        pb->index = 0;
    } else if (prev_path[0]) {
        int found = -1;
        for (int i = 0; i < pb->count; ++i) {
            if (strcmp(pb->photos[i].rel_path, prev_path) == 0) {
                found = i;
                break;
            }
        }
        if (found >= 0) {
            pb->index = found;
        } else if (pb->index >= pb->count) {
            pb->index = pb->count - 1;
        }
    } else if (pb->index < 0 || pb->index >= pb->count) {
        pb->index = pb->count - 1;
    }
    return pb->count;
}

static void sim_pb_emit_locked(const sim_pb_state_t *pb, const char *action)
{
    if (!pb || !action) return;
    if (pb->count > 0 && pb->index >= 0 && pb->index < pb->count) {
        sim_tline(SIM_WIRE_FMT_PB_EVENT, action, pb->index + 1, pb->count,
                  pb->photos[pb->index].rel_path);
    } else {
        sim_tline(SIM_WIRE_FMT_PB_EVENT, action, 0, 0, "-");
    }
}

SIM_MAYBE_UNUSED static int sim_pb_open(sim_pb_state_t *pb, const char *sd_root)
{
    pthread_mutex_lock(&sim_pb_mtx);
    sim_pb_scan_dir(pb, sd_root);
    pb->active = 1;
    pb->index = (pb->count > 0) ? (pb->count - 1) : 0;
    sim_pb_emit_locked(pb, "open");
    int cnt = pb->count;
    pthread_mutex_unlock(&sim_pb_mtx);
    return cnt;
}

SIM_MAYBE_UNUSED static int sim_pb_step(sim_pb_state_t *pb, int delta)
{
    pthread_mutex_lock(&sim_pb_mtx);
    if (pb->count > 0) {
        int next = (pb->index + (delta % pb->count) + pb->count) % pb->count;
        pb->index = next;
        pb->active = 1;
        sim_pb_emit_locked(pb, "show");
    } else {
        sim_pb_emit_locked(pb, "show");
    }
    int idx = pb->index;
    pthread_mutex_unlock(&sim_pb_mtx);
    return idx;
}

SIM_MAYBE_UNUSED static void sim_pb_close(sim_pb_state_t *pb)
{
    pthread_mutex_lock(&sim_pb_mtx);
    int was_active = pb->active;
    pb->active = 0;
    pthread_mutex_unlock(&sim_pb_mtx);
    if (was_active) {
        sim_tline(SIM_WIRE_FMT_PB_EVENT_CLOSE);
    }
}

SIM_MAYBE_UNUSED static int sim_pb_rescan(sim_pb_state_t *pb, const char *sd_root)
{
    pthread_mutex_lock(&sim_pb_mtx);
    int cnt = sim_pb_scan_dir(pb, sd_root);
    if (pb->active) {
        sim_pb_emit_locked(pb, "show");
    }
    pthread_mutex_unlock(&sim_pb_mtx);
    return cnt;
}

/* ============================================================================
 * 4. Portable Thumb-2 Instruction-Boundary Prologue Validator
 * ============================================================================ */

/* Inspect Thumb/Thumb-2 bytes at `code` and determine the exact byte length >= need_bytes
 * aligned on an instruction boundary (max 14 bytes).
 * Rejects branches, IT blocks, PC-relative adds/adrs, and 32-bit PC-relative loads.
 * Allows at most one 16-bit `ldr rt, [pc, #imm]` (`0x48xx`), recording its offset in
 * `*out_ldr_lit_off` so the trampoline installer can relocate its literal pool safely.
 * Returns copied byte count (>= need_bytes) on success, or -1 if unsafe. */
SIM_MAYBE_UNUSED static int sim_thumb_decode_prologue_len(const uint8_t *code, size_t need_bytes,
                                                          int *out_ldr_lit_off)
{
    if (!code || need_bytes == 0u || need_bytes > 12u) return -1;
    if (out_ldr_lit_off) *out_ldr_lit_off = -1;
    int ldr_off = -1;
    size_t off = 0u;
    while (off < need_bytes) {
        if (off + 2u > 14u) return -1;
        uint16_t hw = (uint16_t)code[off] | ((uint16_t)code[off + 1u] << 8);
        int is_32 = ((hw & 0xF800u) == 0xE800u ||
                     (hw & 0xF800u) == 0xF000u ||
                     (hw & 0xF800u) == 0xF800u);
        if (is_32) {
            if (off + 4u > 14u) return -1;
            uint16_t hw2 = (uint16_t)code[off + 2u] | ((uint16_t)code[off + 3u] << 8);
            /* Reject 32-bit branches (b.w, bl, blx) and 32-bit PC-relative loads */
            if ((hw & 0xF800u) == 0xF000u && (hw2 & 0x8000u) != 0u) return -1;
            if ((hw & 0xFF7Fu) == 0xF85Fu) return -1;
            off += 4u;
        } else {
            /* 16-bit LDR (literal): 01001 rt imm8 */
            if ((hw & 0xF800u) == 0x4800u) {
                if (ldr_off >= 0) return -1; /* only one relocated literal supported */
                ldr_off = (int)off;
                off += 2u;
                continue;
            }
            /* Reject 16-bit branches, CBZ/CBNZ, ADR, ADD Rd, PC, IT blocks */
            if ((hw & 0xF000u) == 0xD000u) return -1; /* B<cc> / SVC */
            if ((hw & 0xF800u) == 0xE000u) return -1; /* B */
            if ((hw & 0xF500u) == 0xB100u) return -1; /* CBZ / CBNZ */
            if ((hw & 0xF800u) == 0xA000u) return -1; /* ADR */
            if ((hw & 0xFF78u) == 0x4478u) return -1; /* ADD Rd, PC */
            if ((hw & 0xFF00u) == 0xBF00u && (hw & 0x000Fu) != 0u) return -1; /* IT */
            off += 2u;
        }
    }
    if (out_ldr_lit_off) *out_ldr_lit_off = ldr_off;
    return (int)off;
}

#endif /* SIM_MODEL_CORE_H */
