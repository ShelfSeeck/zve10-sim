/* Gen1 Astra virtual camera hardware stack, wire command handlers, and physical key hooks.
 * Strict ARMv7 soft-float GLIBC <= 2.11 compatible; also testable standalone on host with ASan/UBSan.
 */
#ifndef SIM_CAM_STACK_H
#define SIM_CAM_STACK_H

#include <pthread.h>
#include <stdint.h>
#include <string.h>

#include "../common/sim_wire.h"

/* Physical hardware key codes (Gen1 Astra InputService, matches targets/zve10/manifest.json) */
#define SIM_CAM_KEY_SHUTTER_S1   0x15010020u
#define SIM_CAM_KEY_SHUTTER_S2   0x15010030u
#define SIM_CAM_KEY_ZOOM_T       0x15010200u
#define SIM_CAM_KEY_ZOOM_W       0x15010210u

/* Exposure modes */
#define SIM_CAM_EXP_AUTO         0
#define SIM_CAM_EXP_P            1
#define SIM_CAM_EXP_A            2
#define SIM_CAM_EXP_S            3
#define SIM_CAM_EXP_M            4

/* Flash / Strobe modes */
#define SIM_CAM_FLASH_OFF        0
#define SIM_CAM_FLASH_AUTO       1
#define SIM_CAM_FLASH_FILL       2
#define SIM_CAM_FLASH_SLOW       3
#define SIM_CAM_FLASH_REAR       4
#define SIM_CAM_FLASH_WIRELESS   5
#define SIM_CAM_FLASH_RECYCLE_MS 800ull

typedef struct {
    /* Exposure */
    int exp_mode;       /* 0=AUTO, 1=P, 2=A, 3=S, 4=M */
    int iso;            /* 0=AUTO or 50..102400 */
    int shutter_num;    /* numerator (default 1) */
    int shutter_den;    /* denominator (default 125 -> 1/125s) */
    int aperture_x10;   /* F-number * 10 (default 35 -> F3.5) */
    int ev_x10;         /* EV comp * 10 (-50..+50, default 0) */

    /* Optics / Lens (default E PZ 16-50mm F3.5-5.6 OSS) */
    int min_focal;      /* min focal_x10 (160 = 16.0mm) */
    int max_focal;      /* max focal_x10 (500 = 50.0mm) */
    int open_ap;        /* open aperture * 100 (350 = F3.50) */
    int min_ap;         /* min aperture * 100 (2200 = F22.00) */
    int focal_x10;      /* current focal_x10 (default 160 = 16.0mm) */
    int focus_mode;     /* 0=AF-S, 1=AF-C, 2=DMF/MF, 3=MF */
    int focus_dist_cm;  /* focus distance in cm (default 200 = 2.0m) */
    int af_locked;      /* 1 while Shutter S1 held */

    /* Flash / Strobe */
    int flash_mode;     /* 0=OFF, 1=AUTO, 2=FILL, 3=SLOW, 4=REAR, 5=WIRELESS */
    int flash_comp_x10; /* -30..+30 (-3.0..+3.0 EV) */
    int flash_ready;    /* 1=ready, 0=recharging */
    uint32_t flash_fired_count;
    uint32_t shot_count;
    uint64_t last_fire_ms;

    /* Color / WB / Creative Style / Picture Profile */
    int wb_mode;        /* 0=AUTO .. 10 */
    int wb_kelvin;      /* 2500..9900 (default 5500) */
    int wb_ab;          /* -9..+9 amber-blue */
    int wb_gm;          /* -9..+9 green-magenta */
    int style;          /* 1=STD */
    int pp;             /* 0=OFF */
} sim_cam_state_t;

static pthread_mutex_t sim_cam_mtx = PTHREAD_MUTEX_INITIALIZER;
static volatile int sim_cam_fw_exp_mode = SIM_CAM_EXP_P;

static const sim_cam_state_t sim_cam_state_defaults = {
    /* Exposure */
    .exp_mode = SIM_CAM_EXP_P,
    .iso = 0,
    .shutter_num = 1,
    .shutter_den = 125,
    .aperture_x10 = 35,
    .ev_x10 = 0,
    /* Optics / Lens (E PZ 16-50mm F3.5-5.6 OSS) */
    .min_focal = 160,
    .max_focal = 500,
    .open_ap = 350,
    .min_ap = 2200,
    .focal_x10 = 160,
    .focus_mode = 0,
    .focus_dist_cm = 200,
    .af_locked = 0,
    /* Flash / Strobe */
    .flash_mode = SIM_CAM_FLASH_AUTO,
    .flash_comp_x10 = 0,
    .flash_ready = 1,
    .flash_fired_count = 0,
    .shot_count = 0,
    .last_fire_ms = 0,
    /* Color / WB */
    .wb_mode = 0,
    .wb_kelvin = 5500,
    .wb_ab = 0,
    .wb_gm = 0,
    .style = 1,
    .pp = 0,
};

static sim_cam_state_t sim_cam_state = {
    .exp_mode = SIM_CAM_EXP_P,
    .iso = 0,
    .shutter_num = 1,
    .shutter_den = 125,
    .aperture_x10 = 35,
    .ev_x10 = 0,
    .min_focal = 160,
    .max_focal = 500,
    .open_ap = 350,
    .min_ap = 2200,
    .focal_x10 = 160,
    .focus_mode = 0,
    .focus_dist_cm = 200,
    .af_locked = 0,
    .flash_mode = SIM_CAM_FLASH_AUTO,
    .flash_comp_x10 = 0,
    .flash_ready = 1,
    .flash_fired_count = 0,
    .shot_count = 0,
    .last_fire_ms = 0,
    .wb_mode = 0,
    .wb_kelvin = 5500,
    .wb_ab = 0,
    .wb_gm = 0,
    .style = 1,
    .pp = 0,
};

static inline int sim_cam_clamp_i32(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

SIM_MAYBE_UNUSED static void sim_cam_state_reset(void)
{
    pthread_mutex_lock(&sim_cam_mtx);
    sim_cam_state = sim_cam_state_defaults;
    sim_cam_fw_exp_mode = SIM_CAM_EXP_P;
    pthread_mutex_unlock(&sim_cam_mtx);
}

static void sim_cam_refresh_flash_locked(sim_cam_state_t *st, uint64_t now_ms)
{
    if (!st->flash_ready && st->last_fire_ms != 0ull &&
        now_ms >= st->last_fire_ms &&
        (now_ms - st->last_fire_ms) >= SIM_CAM_FLASH_RECYCLE_MS) {
        st->flash_ready = 1;
    }
}

SIM_MAYBE_UNUSED static void sim_cam_snapshot(sim_cam_state_t *out)
{
    if (!out) return;
    uint64_t now_ms = sim_mono_ms();
    pthread_mutex_lock(&sim_cam_mtx);
    sim_cam_refresh_flash_locked(&sim_cam_state, now_ms);
    *out = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
}

SIM_MAYBE_UNUSED static void sim_cam_sync_exp_mode_from_fw(int mode)
{
    if (mode >= SIM_CAM_EXP_P && mode <= SIM_CAM_EXP_M) {
        sim_cam_fw_exp_mode = mode;
    }
    if (mode >= SIM_CAM_EXP_AUTO && mode <= SIM_CAM_EXP_M) {
        pthread_mutex_lock(&sim_cam_mtx);
        sim_cam_state.exp_mode = mode;
        pthread_mutex_unlock(&sim_cam_mtx);
    }
}

SIM_MAYBE_UNUSED static int sim_cam_get_fw_exp_mode(void)
{
    return sim_cam_fw_exp_mode;
}

SIM_MAYBE_UNUSED static int sim_cam_get_focal_x10(void)
{
    pthread_mutex_lock(&sim_cam_mtx);
    int v = sim_cam_state.focal_x10;
    pthread_mutex_unlock(&sim_cam_mtx);
    return v;
}

SIM_MAYBE_UNUSED static int sim_cam_get_aperture_x10(void)
{
    pthread_mutex_lock(&sim_cam_mtx);
    int v = sim_cam_state.aperture_x10;
    pthread_mutex_unlock(&sim_cam_mtx);
    return v;
}

SIM_MAYBE_UNUSED static int sim_cam_get_open_ap(void)
{
    pthread_mutex_lock(&sim_cam_mtx);
    int v = sim_cam_state.open_ap;
    pthread_mutex_unlock(&sim_cam_mtx);
    return v;
}

SIM_MAYBE_UNUSED static int sim_cam_get_min_ap(void)
{
    pthread_mutex_lock(&sim_cam_mtx);
    int v = sim_cam_state.min_ap;
    pthread_mutex_unlock(&sim_cam_mtx);
    return v;
}

SIM_MAYBE_UNUSED static int sim_cam_get_focus_mode(void)
{
    pthread_mutex_lock(&sim_cam_mtx);
    int v = sim_cam_state.focus_mode;
    pthread_mutex_unlock(&sim_cam_mtx);
    return v;
}

SIM_MAYBE_UNUSED static int sim_cam_get_focus_dist_cm(void)
{
    pthread_mutex_lock(&sim_cam_mtx);
    int v = sim_cam_state.focus_dist_cm;
    pthread_mutex_unlock(&sim_cam_mtx);
    return v;
}

SIM_MAYBE_UNUSED static int sim_cam_get_flash_mode(void)
{
    pthread_mutex_lock(&sim_cam_mtx);
    int v = sim_cam_state.flash_mode;
    pthread_mutex_unlock(&sim_cam_mtx);
    return v;
}

SIM_MAYBE_UNUSED static int sim_cam_get_flash_ready(void)
{
    uint64_t now_ms = sim_mono_ms();
    pthread_mutex_lock(&sim_cam_mtx);
    sim_cam_refresh_flash_locked(&sim_cam_state, now_ms);
    int v = sim_cam_state.flash_ready;
    pthread_mutex_unlock(&sim_cam_mtx);
    return v;
}

static void sim_cam_emit_state_snapshot(const sim_cam_state_t *s)
{
    sim_tline(SIM_WIRE_FMT_CAM_STATE,
              s->exp_mode, s->iso, s->shutter_num, s->shutter_den,
              s->aperture_x10, s->ev_x10,
              s->wb_mode, s->wb_kelvin, s->wb_ab, s->wb_gm,
              s->style, s->pp,
              s->flash_mode, s->flash_comp_x10, s->flash_ready,
              s->focal_x10, s->focus_mode, s->focus_dist_cm);
}

static int sim_cam_apply_kv(sim_cam_state_t *st, const char *key, const char *val)
{
    int iv = 0;
    if (sim_wire_parse_i32(val, &iv) != 0) return -1;

    if (!strcmp(key, "exp_mode")) {
        st->exp_mode = sim_cam_clamp_i32(iv, SIM_CAM_EXP_AUTO, SIM_CAM_EXP_M);
    } else if (!strcmp(key, "iso")) {
        st->iso = (iv <= 0) ? 0 : sim_cam_clamp_i32(iv, 50, 102400);
    } else if (!strcmp(key, "shutter_num")) {
        st->shutter_num = sim_cam_clamp_i32(iv, 1, 3600);
    } else if (!strcmp(key, "shutter_den")) {
        st->shutter_den = sim_cam_clamp_i32(iv, 1, 32000);
    } else if (!strcmp(key, "aperture_x10")) {
        st->aperture_x10 = sim_cam_clamp_i32(iv, 10, 640);
    } else if (!strcmp(key, "ev_x10")) {
        st->ev_x10 = sim_cam_clamp_i32(iv, -50, 50);
    } else if (!strcmp(key, "wb_mode")) {
        st->wb_mode = sim_cam_clamp_i32(iv, 0, 10);
    } else if (!strcmp(key, "wb_kelvin")) {
        st->wb_kelvin = sim_cam_clamp_i32(iv, 2500, 9900);
    } else if (!strcmp(key, "wb_ab")) {
        st->wb_ab = sim_cam_clamp_i32(iv, -9, 9);
    } else if (!strcmp(key, "wb_gm")) {
        st->wb_gm = sim_cam_clamp_i32(iv, -9, 9);
    } else if (!strcmp(key, "style")) {
        st->style = sim_cam_clamp_i32(iv, 0, 31);
    } else if (!strcmp(key, "pp")) {
        st->pp = sim_cam_clamp_i32(iv, 0, 15);
    } else if (!strcmp(key, "flash_mode")) {
        st->flash_mode = sim_cam_clamp_i32(iv, SIM_CAM_FLASH_OFF, SIM_CAM_FLASH_WIRELESS);
    } else if (!strcmp(key, "flash_comp_x10")) {
        st->flash_comp_x10 = sim_cam_clamp_i32(iv, -30, 30);
    } else if (!strcmp(key, "focal_x10")) {
        st->focal_x10 = sim_cam_clamp_i32(iv, 80, 6000);
    } else if (!strcmp(key, "focus_mode")) {
        st->focus_mode = sim_cam_clamp_i32(iv, 0, 3);
    } else if (!strcmp(key, "focus_dist_cm")) {
        st->focus_dist_cm = sim_cam_clamp_i32(iv, 10, 100000);
    } else if (!strcmp(key, "min_focal")) {
        st->min_focal = sim_cam_clamp_i32(iv, 80, 6000);
        if (st->max_focal < st->min_focal) st->max_focal = st->min_focal;
    } else if (!strcmp(key, "max_focal")) {
        st->max_focal = sim_cam_clamp_i32(iv, 80, 6000);
        if (st->min_focal > st->max_focal) st->min_focal = st->max_focal;
    } else if (!strcmp(key, "open_ap")) {
        st->open_ap = sim_cam_clamp_i32(iv, 100, 6400);
        if (st->min_ap < st->open_ap) st->min_ap = st->open_ap;
    } else if (!strcmp(key, "min_ap")) {
        st->min_ap = sim_cam_clamp_i32(iv, 100, 6400);
        if (st->open_ap > st->min_ap) st->open_ap = st->min_ap;
    } else {
        /* Forward-compatible: ignore unrecognized numeric keys. */
        return 0;
    }
    return 1;
}

SIM_MAYBE_UNUSED static void sim_cam_handle_set(const char *arg)
{
    if (!arg) {
        sim_tline("SIM_ERR bad_cam_set\n");
        return;
    }
    uint64_t now_ms = sim_mono_ms();
    pthread_mutex_lock(&sim_cam_mtx);
    sim_cam_refresh_flash_locked(&sim_cam_state, now_ms);
    sim_cam_state_t next = sim_cam_state;

    const char *cur = arg;
    char key[32], val[32];
    int tokens = 0;
    int bad = 0;
    for (;;) {
        int rc = sim_wire_next_kv(&cur, key, sizeof key, val, sizeof val);
        if (rc == 0) break;
        if (rc < 0) {
            bad = 1;
            break;
        }
        if (sim_cam_apply_kv(&next, key, val) < 0) {
            bad = 1;
            break;
        }
        tokens++;
    }
    if (bad || tokens == 0) {
        pthread_mutex_unlock(&sim_cam_mtx);
        sim_tline("SIM_ERR bad_cam_set\n");
        return;
    }
    sim_cam_state = next;
    if (next.exp_mode >= SIM_CAM_EXP_P && next.exp_mode <= SIM_CAM_EXP_M) {
        sim_cam_fw_exp_mode = next.exp_mode;
    }
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_cam_emit_state_snapshot(&next);
}

SIM_MAYBE_UNUSED static void sim_cam_handle_flash_at(const char *arg, uint64_t now_ms)
{
    if (!arg) {
        sim_tline("SIM_ERR bad_cam_flash\n");
        return;
    }
    while (*arg == ' ' || *arg == '\t') ++arg;
    char op[16];
    size_t n = 0;
    while (arg[n] != '\0' && arg[n] != ' ' && arg[n] != '\t' && n + 1u < sizeof op) {
        op[n] = arg[n];
        ++n;
    }
    op[n] = '\0';

    if (!strcmp(op, "fire") || !strcmp(op, "test")) {
        int is_test = (!strcmp(op, "test"));
        pthread_mutex_lock(&sim_cam_mtx);
        sim_cam_refresh_flash_locked(&sim_cam_state, now_ms);
        int can_fire = sim_cam_state.flash_ready &&
                       (is_test || sim_cam_state.flash_mode != SIM_CAM_FLASH_OFF);
        if (can_fire) {
            sim_cam_state.flash_fired_count++;
            sim_cam_state.flash_ready = 0;
            sim_cam_state.last_fire_ms = now_ms ? now_ms : 1ull;
        }
        pthread_mutex_unlock(&sim_cam_mtx);
        sim_tline(SIM_WIRE_FMT_CAM_EV_FLASH, can_fire ? 1 : 0);
    } else if (!strcmp(op, "charge")) {
        sim_cam_state_t snap;
        pthread_mutex_lock(&sim_cam_mtx);
        sim_cam_state.flash_ready = 1;
        sim_cam_state.last_fire_ms = 0ull;
        snap = sim_cam_state;
        pthread_mutex_unlock(&sim_cam_mtx);
        sim_cam_emit_state_snapshot(&snap);
    } else {
        sim_tline("SIM_ERR bad_cam_flash\n");
    }
}

SIM_MAYBE_UNUSED static void sim_cam_handle_flash(const char *arg)
{
    sim_cam_handle_flash_at(arg, sim_mono_ms());
}

SIM_MAYBE_UNUSED static void sim_cam_handle_query(const char *arg)
{
    (void)arg;
    sim_cam_state_t snap;
    sim_cam_snapshot(&snap);
    sim_cam_emit_state_snapshot(&snap);
}

/* Physical input integration: S1 AF lock, S2 capture + flash logic, Zoom W/T stepping. */
SIM_MAYBE_UNUSED static void sim_cam_on_key_at(uint32_t key_code, int pressed, uint64_t now_ms)
{
    uint32_t base = key_code & ~0xFu;
    if (base == SIM_CAM_KEY_SHUTTER_S1) {
        int locked = pressed ? 1 : 0;
        int dist_cm = 0;
        pthread_mutex_lock(&sim_cam_mtx);
        sim_cam_state.af_locked = locked;
        dist_cm = sim_cam_state.focus_dist_cm;
        pthread_mutex_unlock(&sim_cam_mtx);
        sim_tline(SIM_WIRE_FMT_CAM_EV_AF_LOCK, locked, dist_cm);
    } else if (base == SIM_CAM_KEY_SHUTTER_S2) {
        if (!pressed) return;
        int flash_fired = 0;
        int focal_x10 = 0, aperture_x10 = 0, shutter_num = 0, shutter_den = 0, iso = 0;
        pthread_mutex_lock(&sim_cam_mtx);
        sim_cam_refresh_flash_locked(&sim_cam_state, now_ms);
        int want_flash = 0;
        if (sim_cam_state.flash_mode >= SIM_CAM_FLASH_FILL &&
            sim_cam_state.flash_mode <= SIM_CAM_FLASH_WIRELESS) {
            want_flash = 1;
        } else if (sim_cam_state.flash_mode == SIM_CAM_FLASH_AUTO) {
            want_flash = (sim_cam_state.iso >= 1600 || sim_cam_state.ev_x10 <= -10) ? 1 : 0;
        }
        flash_fired = (want_flash && sim_cam_state.flash_ready) ? 1 : 0;
        sim_cam_state.shot_count++;
        if (flash_fired) {
            sim_cam_state.flash_fired_count++;
            sim_cam_state.flash_ready = 0;
            sim_cam_state.last_fire_ms = now_ms ? now_ms : 1ull;
        }
        focal_x10 = sim_cam_state.focal_x10;
        aperture_x10 = sim_cam_state.aperture_x10;
        shutter_num = sim_cam_state.shutter_num;
        shutter_den = sim_cam_state.shutter_den;
        iso = sim_cam_state.iso;
        pthread_mutex_unlock(&sim_cam_mtx);
        sim_tline(SIM_WIRE_FMT_CAM_EV_CAPTURE,
                  flash_fired, focal_x10, aperture_x10, shutter_num, shutter_den, iso);
    } else if (base == SIM_CAM_KEY_ZOOM_W || base == SIM_CAM_KEY_ZOOM_T) {
        if (!pressed) return;
        int step = (base == SIM_CAM_KEY_ZOOM_T) ? 20 : -20;
        int focal_x10 = 0;
        pthread_mutex_lock(&sim_cam_mtx);
        sim_cam_state.focal_x10 = sim_cam_clamp_i32(
            sim_cam_state.focal_x10 + step,
            sim_cam_state.min_focal,
            sim_cam_state.max_focal);
        focal_x10 = sim_cam_state.focal_x10;
        pthread_mutex_unlock(&sim_cam_mtx);
        sim_tline(SIM_WIRE_FMT_CAM_EV_ZOOM, focal_x10);
    }
}

SIM_MAYBE_UNUSED static void sim_cam_on_key(uint32_t key_code, int pressed)
{
    sim_cam_on_key_at(key_code, pressed, sim_mono_ms());
}

#endif
