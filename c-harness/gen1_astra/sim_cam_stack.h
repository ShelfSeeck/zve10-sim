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
#define SIM_CAM_KEY_MOVIE        0x150104C0u

/* Shooting modes (Still / Movie / S&Q) */
#define SIM_CAM_SHOOT_STILL      0
#define SIM_CAM_SHOOT_MOVIE      1
#define SIM_CAM_SHOOT_SQ         2

/* Callback notification bitmask into sim_model_bridge.h (NULL in standalone host tests) */
#define SIM_CAM_NOTIFY_EXPOSURE  (1u << 0)
#define SIM_CAM_NOTIFY_AF        (1u << 1)
#define SIM_CAM_NOTIFY_ZOOM      (1u << 2)
#define SIM_CAM_NOTIFY_MOVIE_REC (1u << 3)
#define SIM_CAM_NOTIFY_ALL       0xFFFFFFFFu

typedef void (*sim_cam_notify_fn_t)(uint32_t mask);
static sim_cam_notify_fn_t sim_cam_notify_hook = NULL;

static inline void sim_cam_notify(uint32_t mask)
{
    sim_cam_notify_fn_t fn = sim_cam_notify_hook;
    if (fn) fn(mask);
}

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

    /* Color / WB / Creative Style / Picture Profile / DRO / Picture Effect */
    int wb_mode;          /* Legacy wire 0..7 (0=AWB) */
    int wb_fw;            /* Sony FW WB code 0x01..0x12 (0x01=AWB) */
    int prior_awb;        /* 1=Standard, 2=Ambience, 3=White */
    int wb_kelvin;        /* 2500..9900 (default 5500) */
    int wb_ab;            /* -9..+9 amber-blue */
    int wb_gm;            /* -9..+9 green-magenta */
    int style;            /* Sony FW Creative Style 1..14 (1=STD) */
    int style_contrast;   /* -3..+3 */
    int style_saturation; /* -3..+3 */
    int style_sharpness;  /* -3..+3 */
    int pp;               /* 0=OFF .. 15 */
    int dro_mode;         /* 0=OFF, 1=DRO Auto, 2..6=DRO Lv1..5, 7=HDR Auto, 8..13=HDR 1..6EV */
    int pic_effect;       /* 0=OFF .. */
    int pic_effect_opt;   /* Picture Effect sub-option */
    int soft_skin;        /* 0=OFF, 1=Lo, 2=Mid, 3=Hi */

    /* Body / Shooting / Audio / SteadyShot / Touch-AF */
    int shoot_mode;       /* 0=Still, 1=Movie, 2=S&Q */
    int bg_defocus;       /* 0=OFF, 1=Clear, 2=Defocus (C1 Background Defocus) */
    int af_area;          /* 1=Wide (default), 2=Zone, 3=Center, 4..6=Spot S/M/L, 7=Expand, 8=Tracking */
    int af_mode_fw;       /* Sony FW AF mode: 1=AF-S, 2=AF-A, 3=AF-C, 4=DMF, 5=MF */
    int af_local_num;     /* Flexible spot sub-index */
    int af_tracking;      /* 0=off, 1=tracking */
    int af_w_shutter;     /* 1=ON, 0=OFF */
    int pre_af;           /* 0=OFF, 1=ON */
    int af_area_auto_clear;/* 0=OFF, 1=ON */
    int af_area_limit;    /* bitmask/flag */
    int face_af;          /* 1=ON, 0=OFF */
    int face_target;      /* 0=Human, 1=Animal */
    int face_frame_disp;  /* 1=ON, 0=OFF */
    int animal_eye_disp;  /* 1=ON, 0=OFF */
    int rl_eye_select;    /* 0=Auto, 1=Right, 2=Left */
    int priority_reg_face;/* 1=ON, 0=OFF */
    int mf_assist;        /* 1=ON, 0=OFF */
    int focus_magnif_af;  /* 1=ON, 0=OFF */
    int peaking_disp;     /* 0=OFF, 1=ON */
    int peaking_level;    /* 1=Lo, 2=Mid, 3=Hi */
    int peaking_color;    /* 1=Red, 2=Yellow, 3=White, 4=Blue */
    int touch_af_on;      /* 0=off, 1=on */
    int touch_af_x;       /* 0..639 */
    int touch_af_y;       /* 0..479 */
    int no_lens_release;  /* 1=Enable, 0=Disable */
    int silent_shoot;     /* 0=OFF, 1=ON */
    int front_curtain;    /* 1=ON, 2=OFF */
    int shutter_type;     /* 0=Auto, 1=Mech, 2=Elec */
    int wireless_flash;   /* 0=OFF, 1=ON */
    int audio_rec_level;  /* 0..31 (default 26) */
    int movie_audio_rec;  /* 1=ON, 0=OFF */
    int audio_level_disp; /* 1=ON, 0=OFF */
    int audio_out_timing; /* 0=Live, 1=LipSync */
    int wind_noise_red;   /* 0=OFF, 1=Auto */
    int movie_af_speed;   /* 3..9 (default 6) */
    int movie_af_sens;    /* 3..7 (default 5) */
    int movie_auto_slow;  /* 1=ON, 0=OFF */
    int rec_lamp;         /* 1=ON, 0=OFF */
    int drive_mode;       /* Wire enum: 0=Single, 1..4=Cont, 5..7=SelfTimer 10/5/2s, 8=Bracket */
    int drive_fw_cat;     /* Sony FW 0x0f/0x0c category: 0=Single, 1=Cont, 2=SelfTimer, 3=Bracket */
    int drive_cont_speed; /* Continuous speed sub-code */
    int self_timer_sec;   /* 0, 2, 5, 10 */
    int bracket_ev;       /* Bracket EV code */
    int bracket_order;    /* 0=0->- ->+, 1=- ->0->+ */
    int bracket_selftimer;/* 0=OFF, 1=2s, 2=5s, 3=10s */
    int auto_image_extract;/* 0=OFF, 1=ON */
    int interval_on;      /* 0=OFF, 1=ON */
    int interval_start_s; /* 1.. */
    int interval_sec;     /* 1..60 */
    int interval_shots;   /* 1..9999 */
    int interval_ae_track;/* 0=High, 1=Mid, 2=Low */
    int interval_priority;/* 0=OFF, 1=ON */
    int metering_mode;    /* Sony FW: 1=Multi, 3=Center, 4=Spot, 5=Avg, 6=Highlight */
    int spot_size;        /* 2=Std, 3=Large */
    int exp_step;         /* 2=1/3 EV, 3=1/2 EV */
    int exp_comp_set;     /* 0=Ambient&Flash, 1=Ambient only */
    int face_det_multi;   /* 1=ON, 0=OFF */
    int iso_auto_min;     /* FW ISO index (default 11 = ISO 100) */
    int iso_auto_max;     /* FW ISO index (default 29 = ISO 6400) */
    int record_format;    /* 0=JPEG, 1=RAW, 2=RAW&JPEG */
    int jpeg_quality;     /* 0=Std, 1=Fine, 2=ExtraFine */
    int image_size;       /* 0=L, 1=M, 2=S */
    int aspect_ratio;     /* 0=4:3, 1=3:2, 2=16:9, 3=1:1 */
    int pano_size;        /* 0=Std, 1=Wide */
    int pano_dir;         /* 0=Right, 1=Left, 2=Up, 3=Down */
    int long_exp_nr;      /* 1=ON, 0=OFF */
    int high_iso_nr;      /* 0=Off, 1=Normal, 2=Low */
    int color_space;      /* 0=sRGB, 1=AdobeRGB */
    int lens_comp_shading;/* 0=Off, 1=Auto */
    int lens_comp_ca;     /* 0=Off, 1=Auto */
    int lens_comp_dist;   /* 0=Off, 1=Auto */
    int steadyshot_still; /* 0=OFF, 1=ON, 2=Active (default 1) */
    int steadyshot_movie; /* 0=OFF, 1=Standard, 2=Active (default 1) */
    int ss_adj;           /* 0=Auto, 1=Manual */
    int ss_focal_len;     /* Manual SteadyShot focal length mm (default 50) */
    int zoom_setting;     /* 0=OpticalOnly, 1=ClearImage, 2=Digital */
    int wt_zoom_stby;     /* 8..15 (default 10) */
    int wt_zoom_rec;      /* 8..15 (default 10) */
    int zebra_disp;       /* 0=OFF, 1=ON */
    int zebra_level;      /* 0..10 */
    int grid_line;        /* 0=OFF, 1..3 */
    int liveview_disp;    /* 0=Setting Effect ON, 1=OFF */
    int auto_review;      /* 0=OFF, 1=2s, 2=5s, 3=10s */
    int product_showcase; /* 0=OFF, 1=ON */
    int touch_op;         /* 1=ON, 0=OFF */
    int touch_func;       /* 1=TouchFocus, 2=TouchTracking, 3=TouchShutter */
    int audio_signals;    /* 1=ON, 2=Auto, 3=ShutterOnly, 4=OFF */
    int monitor_brightness;/* -2..+2 */
    int airplane_mode;    /* 0=OFF, 1=ON */
    int bt_on;            /* 0=OFF, 1=ON */
    int wifi_on;          /* 0=OFF, 1=ON */
    int live_streaming;   /* 0=OFF, 1=ON */
    int cleaning_state;   /* 0=idle/invalid, 1=READY, 2=IN_EXEC, 3=COMP_OK */
} sim_cam_state_t;

static pthread_mutex_t sim_cam_mtx = PTHREAD_MUTEX_INITIALIZER;
static volatile int sim_cam_fw_exp_mode = SIM_CAM_EXP_P;

/* Sony FW WB code (0x01..0x12) <-> legacy wire wb_mode (0..7) conversion. */
SIM_MAYBE_UNUSED static int sim_wb_fw_to_legacy(int wb_fw)
{
    switch (wb_fw) {
    case 0x01: return 0; /* AWB */
    case 0x02: return 1; /* Daylight */
    case 0x04: return 2; /* Shade */
    case 0x03: return 3; /* Cloudy */
    case 0x09: return 4; /* Incandescent */
    case 0x05:
    case 0x06:
    case 0x07:
    case 0x08: return 5; /* Fluorescent */
    case 0x0a:
    case 0x12: return 6; /* Flash / Underwater */
    case 0x0b:
    case 0x0c:
    case 0x0d:
    case 0x0e: return 7; /* Custom / C.Temp */
    default:   return 0;
    }
}

SIM_MAYBE_UNUSED static int sim_wb_legacy_to_fw(int wb_mode)
{
    switch (wb_mode) {
    case 0:  return 0x01; /* AWB */
    case 1:  return 0x02; /* Daylight */
    case 2:  return 0x04; /* Shade */
    case 3:  return 0x03; /* Cloudy */
    case 4:  return 0x09; /* Incandescent */
    case 5:  return 0x05; /* Fluorescent 0 */
    case 6:  return 0x0a; /* Flash */
    case 7:  return 0x0e; /* C.Temp/Filter */
    default: return 0x01;
    }
}

/* Sony FW Drive (0x0f/0x0c category + speed + self-timer) <-> canonical wire drive (0..8). */
SIM_MAYBE_UNUSED static int sim_drive_fw_to_wire(int cat, int cont_speed, int self_timer_sec)
{
    if (cat == 0) return 0; /* Single */
    if (cat == 1) {
        int s = (cont_speed < 0) ? 0 : ((cont_speed > 3) ? 3 : cont_speed);
        return 1 + s; /* 1=cont_lo .. 4=cont_hi_plus */
    }
    if (cat == 2) {
        if (self_timer_sec > 0 && self_timer_sec <= 2) return 7; /* 2s */
        if (self_timer_sec > 2 && self_timer_sec <= 5) return 6; /* 5s */
        return 5; /* 10s */
    }
    if (cat == 3) return 8; /* Bracket */
    return 0;
}

SIM_MAYBE_UNUSED static void sim_drive_wire_to_fw(int wire_drive, int *out_cat,
                                                  int *out_speed, int *out_timer)
{
    int cat = 0, spd = 0, tmr = 0;
    if (wire_drive >= 1 && wire_drive <= 4) {
        cat = 1; spd = wire_drive - 1;
    } else if (wire_drive == 5) {
        cat = 2; tmr = 10;
    } else if (wire_drive == 6) {
        cat = 2; tmr = 5;
    } else if (wire_drive == 7) {
        cat = 2; tmr = 2;
    } else if (wire_drive == 8) {
        cat = 3;
    }
    if (out_cat)   *out_cat   = cat;
    if (out_speed) *out_speed = spd;
    if (out_timer) *out_timer = tmr;
}

#define SIM_CAM_STATE_INIT_FIELDS \
    /* Exposure */ \
    .exp_mode = SIM_CAM_EXP_P, \
    .iso = 0, \
    .shutter_num = 1, \
    .shutter_den = 125, \
    .aperture_x10 = 35, \
    .ev_x10 = 0, \
    /* Optics / Lens (E PZ 16-50mm F3.5-5.6 OSS) */ \
    .min_focal = 160, \
    .max_focal = 500, \
    .open_ap = 350, \
    .min_ap = 2200, \
    .focal_x10 = 160, \
    .focus_mode = 0, \
    .focus_dist_cm = 200, \
    .af_locked = 0, \
    /* Flash / Strobe */ \
    .flash_mode = SIM_CAM_FLASH_AUTO, \
    .flash_comp_x10 = 0, \
    .flash_ready = 1, \
    .flash_fired_count = 0, \
    .shot_count = 0, \
    .last_fire_ms = 0, \
    /* Color / WB / Style / PP / DRO / PicEffect */ \
    .wb_mode = 0, \
    .wb_fw = 0x01, \
    .prior_awb = 1, \
    .wb_kelvin = 5500, \
    .wb_ab = 0, \
    .wb_gm = 0, \
    .style = 1, \
    .style_contrast = 0, \
    .style_saturation = 0, \
    .style_sharpness = 0, \
    .pp = 0, \
    .dro_mode = 1, \
    .pic_effect = 0, \
    .pic_effect_opt = 0, \
    .soft_skin = 0, \
    /* Body / Shooting / Audio / SteadyShot / Touch-AF */ \
    .shoot_mode = SIM_CAM_SHOOT_STILL, \
    .bg_defocus = 0, \
    .af_area = 1, \
    .af_mode_fw = 1, \
    .af_local_num = 0, \
    .af_tracking = 0, \
    .af_w_shutter = 1, \
    .pre_af = 0, \
    .af_area_auto_clear = 0, \
    .af_area_limit = 0, \
    .face_af = 1, \
    .face_target = 0, \
    .face_frame_disp = 1, \
    .animal_eye_disp = 1, \
    .rl_eye_select = 0, \
    .priority_reg_face = 1, \
    .mf_assist = 1, \
    .focus_magnif_af = 1, \
    .peaking_disp = 0, \
    .peaking_level = 2, \
    .peaking_color = 1, \
    .touch_af_on = 0, \
    .touch_af_x = 320, \
    .touch_af_y = 240, \
    .no_lens_release = 1, \
    .silent_shoot = 0, \
    .front_curtain = 1, \
    .shutter_type = 0, \
    .wireless_flash = 0, \
    .audio_rec_level = 26, \
    .movie_audio_rec = 1, \
    .audio_level_disp = 1, \
    .audio_out_timing = 0, \
    .wind_noise_red = 0, \
    .movie_af_speed = 6, \
    .movie_af_sens = 5, \
    .movie_auto_slow = 1, \
    .rec_lamp = 1, \
    .drive_mode = 0, \
    .drive_fw_cat = 0, \
    .drive_cont_speed = 0, \
    .self_timer_sec = 0, \
    .bracket_ev = 0, \
    .bracket_order = 0, \
    .bracket_selftimer = 0, \
    .auto_image_extract = 0, \
    .interval_on = 0, \
    .interval_start_s = 1, \
    .interval_sec = 1, \
    .interval_shots = 30, \
    .interval_ae_track = 0, \
    .interval_priority = 0, \
    .metering_mode = 1, \
    .spot_size = 2, \
    .exp_step = 2, \
    .exp_comp_set = 0, \
    .face_det_multi = 1, \
    .iso_auto_min = 11, \
    .iso_auto_max = 29, \
    .record_format = 0, \
    .jpeg_quality = 1, \
    .image_size = 0, \
    .aspect_ratio = 1, \
    .pano_size = 0, \
    .pano_dir = 0, \
    .long_exp_nr = 1, \
    .high_iso_nr = 1, \
    .color_space = 0, \
    .lens_comp_shading = 1, \
    .lens_comp_ca = 1, \
    .lens_comp_dist = 0, \
    .steadyshot_still = 1, \
    .steadyshot_movie = 1, \
    .ss_adj = 0, \
    .ss_focal_len = 50, \
    .zoom_setting = 0, \
    .wt_zoom_stby = 10, \
    .wt_zoom_rec = 10, \
    .zebra_disp = 0, \
    .zebra_level = 0, \
    .grid_line = 0, \
    .liveview_disp = 0, \
    .auto_review = 1, \
    .product_showcase = 0, \
    .touch_op = 1, \
    .touch_func = 1, \
    .audio_signals = 1, \
    .monitor_brightness = 0, \
    .airplane_mode = 0, \
    .bt_on = 0, \
    .wifi_on = 0, \
    .live_streaming = 0, \
    .cleaning_state = 1

static const sim_cam_state_t sim_cam_state_defaults = {
    SIM_CAM_STATE_INIT_FIELDS
};

static sim_cam_state_t sim_cam_state = {
    SIM_CAM_STATE_INIT_FIELDS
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
    pthread_mutex_lock(&sim_cam_mtx);
    if (!sim_cam_state.flash_ready) {
        sim_cam_refresh_flash_locked(&sim_cam_state, sim_mono_ms());
    }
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

/* Map internal (shoot_mode, exp_mode) to Sony ModelCamera (0x0b, 0x0f) firmware enum
 * (verified on live ZV-E10 HUD & viewUnified2.so:0x42ed50, 0x6e2ae4):
 *   Still (0): 1=P, 2=A, 3=S, 4=M (extended: 0x15..0x18)
 *   Movie (1): 0x1b..0x1e (27..30: Movie P/A/S/M)
 *   S&Q   (2): 0x3e..0x41 (62..65: S&Q P/A/S/M) */
SIM_MAYBE_UNUSED static int sim_cam_fw_exp_mode_for_shoot(int shoot_mode, int exp_mode)
{
    int base = (exp_mode >= SIM_CAM_EXP_P && exp_mode <= SIM_CAM_EXP_M) ? exp_mode : SIM_CAM_EXP_P;
    if (shoot_mode == SIM_CAM_SHOOT_MOVIE) return 0x1b + (base - 1);
    if (shoot_mode == SIM_CAM_SHOOT_SQ)    return 0x3e + (base - 1);
    return base;
}

/* Inverse mapping from raw firmware exposure mode enum to (shoot_mode, exp_mode).
 * Returns 1 if recognized, 0 otherwise. */
SIM_MAYBE_UNUSED static int sim_cam_exp_mode_from_fw_raw(int raw, int *out_shoot_mode, int *out_exp_mode)
{
    if (raw >= SIM_CAM_EXP_P && raw <= SIM_CAM_EXP_M) {
        if (out_shoot_mode) *out_shoot_mode = SIM_CAM_SHOOT_STILL;
        if (out_exp_mode)   *out_exp_mode = raw;
        return 1;
    }
    if (raw >= 0x15 && raw <= 0x18) {
        if (out_shoot_mode) *out_shoot_mode = SIM_CAM_SHOOT_STILL;
        if (out_exp_mode)   *out_exp_mode = raw - 0x15 + SIM_CAM_EXP_P;
        return 1;
    }
    if (raw >= 0x1b && raw <= 0x1e) {
        if (out_shoot_mode) *out_shoot_mode = SIM_CAM_SHOOT_MOVIE;
        if (out_exp_mode)   *out_exp_mode = raw - 0x1b + SIM_CAM_EXP_P;
        return 1;
    }
    if (raw >= 0x3e && raw <= 0x41) {
        if (out_shoot_mode) *out_shoot_mode = SIM_CAM_SHOOT_SQ;
        if (out_exp_mode)   *out_exp_mode = raw - 0x3e + SIM_CAM_EXP_P;
        return 1;
    }
    return 0;
}

SIM_MAYBE_UNUSED static int sim_cam_get_shoot_mode(void)
{
    pthread_mutex_lock(&sim_cam_mtx);
    int v = sim_cam_state.shoot_mode;
    pthread_mutex_unlock(&sim_cam_mtx);
    return v;
}

SIM_MAYBE_UNUSED static void sim_cam_set_shoot_mode(int mode)
{
    int m = sim_cam_clamp_i32(mode, SIM_CAM_SHOOT_STILL, SIM_CAM_SHOOT_SQ);
    pthread_mutex_lock(&sim_cam_mtx);
    sim_cam_state.shoot_mode = m;
    pthread_mutex_unlock(&sim_cam_mtx);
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
    pthread_mutex_lock(&sim_cam_mtx);
    if (!sim_cam_state.flash_ready) {
        sim_cam_refresh_flash_locked(&sim_cam_state, sim_mono_ms());
    }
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
              s->focal_x10, s->focus_mode, s->focus_dist_cm,
              s->metering_mode, s->af_area, s->drive_mode, s->dro_mode,
              s->silent_shoot, s->steadyshot_still, s->steadyshot_movie,
              s->audio_rec_level, s->aspect_ratio, s->wb_fw, s->style,
              s->touch_af_x, s->touch_af_y, s->cleaning_state);
}

static int sim_cam_apply_kv(sim_cam_state_t *st, const char *key, const char *val)
{
    int iv = 0;
    if (sim_wire_parse_i32(val, &iv) != 0) return -1;

    if (!strcmp(key, "exp_mode")) {
        st->exp_mode = sim_cam_clamp_i32(iv, SIM_CAM_EXP_AUTO, SIM_CAM_EXP_M);
    } else if (!strcmp(key, "iso")) {
        st->iso = (iv <= 0) ? 0 : sim_cam_clamp_i32(iv, 40, 102400);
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
        st->wb_fw = sim_wb_legacy_to_fw(st->wb_mode);
    } else if (!strcmp(key, "wb_fw")) {
        st->wb_fw = sim_cam_clamp_i32(iv, 0x01, 0x12);
        st->wb_mode = sim_wb_fw_to_legacy(st->wb_fw);
    } else if (!strcmp(key, "prior_awb")) {
        st->prior_awb = sim_cam_clamp_i32(iv, 1, 3);
    } else if (!strcmp(key, "wb_kelvin")) {
        st->wb_kelvin = sim_cam_clamp_i32(iv, 2500, 9900);
    } else if (!strcmp(key, "wb_ab")) {
        st->wb_ab = sim_cam_clamp_i32(iv, -9, 9);
    } else if (!strcmp(key, "wb_gm")) {
        st->wb_gm = sim_cam_clamp_i32(iv, -9, 9);
    } else if (!strcmp(key, "style") || !strcmp(key, "cs")) {
        st->style = (iv <= 0) ? 1 : sim_cam_clamp_i32(iv, 1, 14);
    } else if (!strcmp(key, "style_contrast")) {
        st->style_contrast = sim_cam_clamp_i32(iv, -3, 3);
    } else if (!strcmp(key, "style_saturation")) {
        st->style_saturation = sim_cam_clamp_i32(iv, -3, 3);
    } else if (!strcmp(key, "style_sharpness")) {
        st->style_sharpness = sim_cam_clamp_i32(iv, -3, 3);
    } else if (!strcmp(key, "pp")) {
        st->pp = sim_cam_clamp_i32(iv, 0, 15);
    } else if (!strcmp(key, "dro") || !strcmp(key, "dro_mode")) {
        st->dro_mode = sim_cam_clamp_i32(iv, 0, 15);
    } else if (!strcmp(key, "pic_effect")) {
        st->pic_effect = sim_cam_clamp_i32(iv, 0, 31);
    } else if (!strcmp(key, "soft_skin")) {
        st->soft_skin = sim_cam_clamp_i32(iv, 0, 3);
    } else if (!strcmp(key, "flash_mode")) {
        st->flash_mode = sim_cam_clamp_i32(iv, SIM_CAM_FLASH_OFF, SIM_CAM_FLASH_WIRELESS);
    } else if (!strcmp(key, "flash_comp_x10")) {
        st->flash_comp_x10 = sim_cam_clamp_i32(iv, -30, 30);
    } else if (!strcmp(key, "focal_x10")) {
        st->focal_x10 = sim_cam_clamp_i32(iv, 80, 6000);
    } else if (!strcmp(key, "focus_mode")) {
        st->focus_mode = sim_cam_clamp_i32(iv, 0, 3);
        st->af_mode_fw = (st->focus_mode == 1) ? 3 : ((st->focus_mode == 2) ? 4 : ((st->focus_mode == 3) ? 5 : 1));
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
    } else if (!strcmp(key, "shoot_mode")) {
        st->shoot_mode = sim_cam_clamp_i32(iv, SIM_CAM_SHOOT_STILL, SIM_CAM_SHOOT_SQ);
    } else if (!strcmp(key, "bg_defocus")) {
        st->bg_defocus = sim_cam_clamp_i32(iv, 0, 2);
    } else if (!strcmp(key, "af_area")) {
        st->af_area = sim_cam_clamp_i32(iv, 0, 15);
    } else if (!strcmp(key, "touch_af_on")) {
        st->touch_af_on = iv ? 1 : 0;
    } else if (!strcmp(key, "touch_af_x") || !strcmp(key, "touch_x")) {
        st->touch_af_x = sim_cam_clamp_i32(iv, 0, 639);
    } else if (!strcmp(key, "touch_af_y") || !strcmp(key, "touch_y")) {
        st->touch_af_y = sim_cam_clamp_i32(iv, 0, 479);
    } else if (!strcmp(key, "no_lens_release")) {
        st->no_lens_release = iv ? 1 : 0;
    } else if (!strcmp(key, "silent") || !strcmp(key, "silent_shoot")) {
        st->silent_shoot = iv ? 1 : 0;
    } else if (!strcmp(key, "front_curtain")) {
        st->front_curtain = sim_cam_clamp_i32(iv, 1, 2);
    } else if (!strcmp(key, "audio_rec_level") || !strcmp(key, "audio_lvl")) {
        st->audio_rec_level = sim_cam_clamp_i32(iv, 0, 31);
    } else if (!strcmp(key, "drive_mode") || !strcmp(key, "drive")) {
        st->drive_mode = sim_cam_clamp_i32(iv, 0, 15);
        sim_drive_wire_to_fw(st->drive_mode, &st->drive_fw_cat,
                             &st->drive_cont_speed, &st->self_timer_sec);
    } else if (!strcmp(key, "metering_mode") || !strcmp(key, "metering")) {
        st->metering_mode = (iv == 0) ? 1 : sim_cam_clamp_i32(iv, 1, 15);
    } else if (!strcmp(key, "steadyshot_still") || !strcmp(key, "ss_still")) {
        st->steadyshot_still = sim_cam_clamp_i32(iv, 0, 2);
    } else if (!strcmp(key, "steadyshot_movie") || !strcmp(key, "ss_movie")) {
        st->steadyshot_movie = sim_cam_clamp_i32(iv, 0, 2);
    } else if (!strcmp(key, "aspect") || !strcmp(key, "aspect_ratio")) {
        st->aspect_ratio = sim_cam_clamp_i32(iv, 0, 3);
    } else if (!strcmp(key, "iso_auto_min")) {
        st->iso_auto_min = sim_cam_clamp_i32(iv, 7, 41);
    } else if (!strcmp(key, "iso_auto_max")) {
        st->iso_auto_max = sim_cam_clamp_i32(iv, 7, 41);
    } else if (!strcmp(key, "product_showcase")) {
        st->product_showcase = iv ? 1 : 0;
    } else if (!strcmp(key, "liveview_disp")) {
        st->liveview_disp = iv ? 1 : 0;
    } else if (!strcmp(key, "auto_review")) {
        st->auto_review = sim_cam_clamp_i32(iv, 0, 3);
    } else if (!strcmp(key, "airplane_mode")) {
        st->airplane_mode = iv ? 1 : 0;
    } else if (!strcmp(key, "bt_on")) {
        st->bt_on = iv ? 1 : 0;
    } else if (!strcmp(key, "wifi_on")) {
        st->wifi_on = iv ? 1 : 0;
    } else if (!strcmp(key, "cleaning")) {
        st->cleaning_state = sim_cam_clamp_i32(iv, 0, 4);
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
    sim_cam_notify(SIM_CAM_NOTIFY_ALL);
    sim_cam_emit_state_snapshot(&next);
}

/* Host-initiated capture sync: updates shot_count & flash recycle without emitting a duplicate
 * SIM_CAM_EVENT capture line back to host. Format: "flash_fired=<0|1>". */
SIM_MAYBE_UNUSED static void sim_cam_handle_shot_sync_at(const char *arg, uint64_t now_ms)
{
    if (!arg) {
        sim_tline("SIM_ERR bad_cam_shot_sync\n");
        return;
    }
    int flash_fired = 0;
    int tokens = 0;
    const char *cur = arg;
    char key[32], val[32];
    for (;;) {
        int rc = sim_wire_next_kv(&cur, key, sizeof key, val, sizeof val);
        if (rc == 0) break;
        if (rc < 0) {
            sim_tline("SIM_ERR bad_cam_shot_sync\n");
            return;
        }
        int iv = 0;
        if (sim_wire_parse_i32(val, &iv) != 0) {
            sim_tline("SIM_ERR bad_cam_shot_sync\n");
            return;
        }
        if (!strcmp(key, "flash_fired")) {
            flash_fired = iv ? 1 : 0;
        }
        tokens++;
    }
    if (tokens == 0) {
        sim_tline("SIM_ERR bad_cam_shot_sync\n");
        return;
    }
    uint32_t shots = 0;
    int ready = 1;
    pthread_mutex_lock(&sim_cam_mtx);
    sim_cam_refresh_flash_locked(&sim_cam_state, now_ms);
    sim_cam_state.shot_count++;
    if (flash_fired) {
        sim_cam_state.flash_fired_count++;
        sim_cam_state.flash_ready = 0;
        sim_cam_state.last_fire_ms = now_ms ? now_ms : 1ull;
    }
    shots = sim_cam_state.shot_count;
    ready = sim_cam_state.flash_ready;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_cam_notify(SIM_CAM_NOTIFY_EXPOSURE);
    sim_tline("SIM_CAM_SHOT_SYNC_OK shots=%u flash_ready=%d\n", (unsigned)shots, ready);
}

SIM_MAYBE_UNUSED static void sim_cam_handle_shot_sync(const char *arg)
{
    sim_cam_handle_shot_sync_at(arg, sim_mono_ms());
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
        sim_cam_notify(SIM_CAM_NOTIFY_AF);
        sim_tline(SIM_WIRE_FMT_CAM_EV_AF_LOCK, locked, dist_cm);
    } else if (base == SIM_CAM_KEY_SHUTTER_S2) {
        if (!pressed) return;
        int flash_fired = 0;
        int focal_x10 = 0, aperture_x10 = 0, shutter_num = 0, shutter_den = 0, iso = 0;
        pthread_mutex_lock(&sim_cam_mtx);
        sim_cam_refresh_flash_locked(&sim_cam_state, now_ms);
        if (!sim_cam_state.silent_shoot) {
            if (sim_cam_state.flash_mode >= SIM_CAM_FLASH_FILL &&
                sim_cam_state.flash_mode <= SIM_CAM_FLASH_WIRELESS) {
                flash_fired = sim_cam_state.flash_ready ? 1 : 0;
            } else if (sim_cam_state.flash_mode == SIM_CAM_FLASH_AUTO) {
                /* Defer AUTO flash decision to host AE/luma when strobe is charged. */
                flash_fired = sim_cam_state.flash_ready ? -1 : 0;
            }
        }
        sim_cam_state.shot_count++;
        if (flash_fired == 1) {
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
        sim_cam_notify(SIM_CAM_NOTIFY_ZOOM);
        sim_tline(SIM_WIRE_FMT_CAM_EV_ZOOM, focal_x10);
    }
}

SIM_MAYBE_UNUSED static void sim_cam_on_key(uint32_t key_code, int pressed)
{
    sim_cam_on_key_at(key_code, pressed, sim_mono_ms());
}

#endif
