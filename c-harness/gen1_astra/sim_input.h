/* Gen1 Astra hardware input injection, UI self-pipe wakeup, symbol lookup, and ViewManager navigation.
 * Parameterized via active model_profile.h (supports numeric views on ZV-E10/A7C and string views on A7M3).
 */
#ifndef SIM_INPUT_H
#define SIM_INPUT_H

#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../common/sim_wire.h"

/* Sony _InfraInputEvent wire layout */
typedef struct sim_infra_ev {
    uint32_t w0;
    uint32_t w1;
    uint32_t w2;
    uint32_t w3;
    uint32_t w4;
    uint32_t w5;
    uint32_t w6;
    uint32_t w7;
    uint32_t w8;
    uint32_t w9;
    uint32_t w10;
    uint32_t w11;
} sim_infra_ev_t;

typedef struct {
    int is_tp;
    void *fn;
    sim_infra_ev_t pkt;
} sim_queued_ev_t;

#define SIM_EVQ_CAP           256u
#define SIM_TP_MOVE_STATUS    0x80000001u
#define SIM_KEY_REPEAT_DELAY  500ull
#define SIM_KEY_REPEAT_PERIOD 150ull

typedef struct {
    sim_queued_ev_t items[SIM_EVQ_CAP];
    unsigned head;
    unsigned tail;
} sim_evq_ring_t;

/* Pure ring-buffer push with consecutive touch-move coalescing.
 * Returns: 1 = queued new slot, 2 = coalesced into previous pending move, -1 = full (dropped). */
SIM_MAYBE_UNUSED static int sim_evq_ring_push(sim_evq_ring_t *q, int is_tp, void *fn,
                                              const sim_infra_ev_t *pkt)
{
    if (!q || !pkt) return -1;
    if (is_tp && pkt->w2 == SIM_TP_MOVE_STATUS && q->head != q->tail) {
        unsigned prev = (q->head + SIM_EVQ_CAP - 1u) % SIM_EVQ_CAP;
        if (q->items[prev].is_tp && q->items[prev].pkt.w2 == SIM_TP_MOVE_STATUS) {
            q->items[prev].fn = fn;
            q->items[prev].pkt = *pkt;
            return 2;
        }
    }
    unsigned next = (q->head + 1u) % SIM_EVQ_CAP;
    if (next == q->tail) return -1;
    q->items[q->head].is_tp = is_tp;
    q->items[q->head].fn = fn;
    q->items[q->head].pkt = *pkt;
    q->head = next;
    return 1;
}

SIM_MAYBE_UNUSED static int sim_evq_ring_pop(sim_evq_ring_t *q, sim_queued_ev_t *out)
{
    if (!q || !out || q->tail == q->head) return 0;
    *out = q->items[q->tail];
    q->tail = (q->tail + 1u) % SIM_EVQ_CAP;
    return 1;
}

/* Only navigation arrows and power-zoom rocker should auto-repeat while held. */
SIM_MAYBE_UNUSED static int sim_is_repeatable_key(uint32_t base)
{
    uint32_t code = base & ~0xFu;
    return (code == 0x15010050u || /* UP */
            code == 0x15010060u || /* DOWN */
            code == 0x15010070u || /* RIGHT */
            code == 0x15010080u || /* LEFT */
            code == 0x15010200u || /* ZOOM_T */
            code == 0x15010210u) ? 1 : 0; /* ZOOM_W */
}

/* Pure helpers for poll()-based repeat/watchdog scheduling in sim_transport_main. */
SIM_MAYBE_UNUSED static int sim_held_key_remaining_ms(uint32_t held_code,
                                                      uint64_t next_ms,
                                                      uint64_t now_ms)
{
    if (held_code == 0u) return -1;
    if (now_ms >= next_ms) return 0;
    uint64_t diff = next_ms - now_ms;
    return (diff > 60000ull) ? 60000 : (int)diff;
}

#define SIM_TRANSPORT_IDLE_POLL_MS 50

SIM_MAYBE_UNUSED static int sim_min_nonneg_timeout(int a, int b)
{
    if (a < 0) return b;
    if (b < 0) return a;
    return (a < b) ? a : b;
}

SIM_MAYBE_UNUSED static int sim_transport_poll_timeout_ms(int key_tmo, int wd_tmo)
{
    int tmo = sim_min_nonneg_timeout(key_tmo, wd_tmo);
    return (tmo >= 0) ? tmo : SIM_TRANSPORT_IDLE_POLL_MS;
}

#ifndef SIM_INPUT_HOST_TEST

#include <dlfcn.h>

/* Forward declarations resolved by sim_model_bridge.h (included right after sim_input.h) */
static void     sim_install_model_bridge(void);
static void     sim_model_bridge_tick_on_ui(void);
static int      sim_model_bridge_has_pending(void);
static int      sim_model_bridge_needs_watchdog(void);
static int      sim_model_bridge_sd_rescan(void);
static uint32_t sim_exp_mode_to_rec_view(int exp_mode);
static uint8_t sim_shoot_exp_to_bkup_val(int shoot_mode, int exp_mode);

#ifndef SIM_GEN1_P_VIEW_MANAGER
#define SIM_GEN1_P_VIEW_MANAGER     0x149221cu
#define SIM_GEN1_UI_WAKE_FD         0x1492208u
#define SIM_GEN1_ROOT_VPTR          0xbacc50u
#define SIM_GEN1_ROOT_PAGE_VPTR     0u
#define SIM_GEN1_SHOOT_PAGE_VPTR    0u
#define SIM_GEN1_OWNER_OFF          0x154u
#define SIM_GEN1_OWNER_VPTR         0xbace80u
#define SIM_GEN1_OPEN_MENU_FN       0x47de27u
#define SIM_GEN1_MENU_ENABLE_FN     0x590f35u
#define SIM_GEN1_MENU_IS_OPEN_FN    0x5910b5u
#define SIM_GEN1_CLOSE_VIEW_FN      0x41a7d9u
#define SIM_GEN1_OPEN_VIEW_FN       0x41a7b1u
#define SIM_GEN1_EXPMODE_GET_OFF    0x44121cu
#define SIM_GEN1_EXPMODE_SET_OFF    0x4412b0u
#define SIM_GEN1_VIEW_IS_STRING     0
#define SIM_GEN1_VIEW_ROOT_ID       0xa3u
#define SIM_GEN1_VIEW_SHOOT_ID      0xc3u
#define SIM_GEN1_VIEW_MOVIE_ID      0x7bu
#define SIM_GEN1_VIEW_CLOSE_ID_0    0xa4u
#define SIM_GEN1_VIEW_CLOSE_ID_1    0x34u
#define SIM_GEN1_VIEW_MENU_ID_0     0x11u
#define SIM_GEN1_VIEW_MENU_ID_1     0x5au
#define SIM_GEN1_VIEW_MENU_ID_2     0xbau
#endif

static void *sim_resolve_sym(const char *sym)
{
    void *p = dlsym(RTLD_DEFAULT, sym);
    if (!p) {
        void *h = dlopen("/usr/lib/libObj.so", RTLD_NOLOAD | RTLD_LAZY);
        if (h) p = dlsym(h, sym);
    }
    if (!p && views_base) {
        void *h = dlopen("/usr/lib/viewUnified2.so", RTLD_NOLOAD | RTLD_LAZY);
        if (h) p = dlsym(h, sym);
    }
    return p;
}

/* Shared 43-slot Sony ViewManager lookup for root view.
 * Special check_id == SIM_VIEW_CHECK_ANY_MENU checks for any native menu view.
 * Special check_id == SIM_VIEW_CHECK_SHOOT checks for the model's shoot view. */
#define SIM_VIEW_CHECK_ANY_MENU 0xFFFFFFFFu
#define SIM_VIEW_CHECK_SHOOT    0xFFFFFFFEu

static uintptr_t sim_find_view_root(uintptr_t obj_b, uintptr_t *out_mgr,
                                    unsigned check_id, int *has_check)
{
    if (out_mgr) *out_mgr = 0;
    if (has_check) *has_check = 0;
    if (!obj_b) return 0;
    uintptr_t manager = *(uint32_t *)(obj_b + SIM_GEN1_P_VIEW_MANAGER);
    if (!manager || *(uint32_t *)manager != 43u) return 0;
    const uint32_t *slots = (const uint32_t *)(uintptr_t)*(uint32_t *)(manager + 32);
    if (!slots) return 0;
    if (out_mgr) *out_mgr = manager;
    uintptr_t root = 0;
    for (unsigned i = 0; i < 43u; ++i) {
        uintptr_t entry = slots[i * 4u + 1u];
        if (!entry) continue;
        uint32_t raw_id = slots[i * 4u + 2u];
#if SIM_GEN1_VIEW_IS_STRING
        const char *id_str = (raw_id >= 0x10000u) ? (const char *)(uintptr_t)raw_id : NULL;
        if (has_check && check_id) {
            if (check_id == SIM_VIEW_CHECK_ANY_MENU) {
                if (id_str &&
                    (strcmp(id_str, SIM_GEN1_VIEW_CLOSE_STR_0) == 0 ||
                     strcmp(id_str, SIM_GEN1_VIEW_CLOSE_STR_1) == 0)) {
                    *has_check = 1;
                }
            } else if (check_id == SIM_VIEW_CHECK_SHOOT) {
                if ((id_str && strcmp(id_str, SIM_GEN1_VIEW_SHOOT_STR) == 0) ||
                    (views_base && SIM_GEN1_SHOOT_PAGE_VPTR &&
                     *(uint32_t *)entry == views_base + SIM_GEN1_SHOOT_PAGE_VPTR)) {
                    *has_check = 1;
                }
            } else if (raw_id == check_id) {
                *has_check = 1;
            }
        }
        if ((id_str && strcmp(id_str, SIM_GEN1_VIEW_ROOT_STR) == 0) ||
            (views_base && *(uint32_t *)entry == views_base + SIM_GEN1_ROOT_VPTR)) {
            root = entry;
        }
#else
        unsigned id = raw_id;
        if (has_check && check_id) {
            if (check_id == SIM_VIEW_CHECK_ANY_MENU) {
                if (id == SIM_GEN1_VIEW_MENU_ID_0 ||
                    id == SIM_GEN1_VIEW_MENU_ID_1 ||
                    id == SIM_GEN1_VIEW_MENU_ID_2) {
                    *has_check = 1;
                }
            } else if (check_id == SIM_VIEW_CHECK_SHOOT) {
                if (id == SIM_GEN1_VIEW_SHOOT_ID ||
                    (views_base && SIM_GEN1_SHOOT_PAGE_VPTR &&
                     *(uint32_t *)entry == views_base + SIM_GEN1_SHOOT_PAGE_VPTR)) {
                    *has_check = 1;
                }
            } else if (id == check_id) {
                *has_check = 1;
            }
        }
        if (id == SIM_GEN1_VIEW_ROOT_ID) root = entry;
#endif
    }
    return root;
}

static void sim_handle_log_status(const char *arg)
{
    (void)arg;
    typedef int (*fn_bool_t)(void);
    static fn_bool_t f_menu, f_fn, f_qn, f_caut, f_ufb, f_init, f_idn, f_wb, f_pb;
    static int resolved = 0;
    if (!resolved && views_base) {
        f_menu = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus22getMenuExistenceStatusEv");
        f_fn   = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus24getFnMenuExistenceStatusEv");
        f_qn   = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus27getQNaviMenuExistenceStatusEv");
        f_caut = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus20getCautionModeStatusEv");
        f_ufb  = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus28getUserFeedBackCautionStatusEv");
        f_init = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus16getInitialStatusEv");
        f_idn  = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus13isSetInitDoneEv");
        f_wb   = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus20getWBExistenceStatusEv");
        f_pb   = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus20getPbExistenceStatusEv");
        resolved = 1;
    }
    sim_tline("SIM_LOG_STATUS menu=%d fn=%d qn=%d caut=%d ufb=%d init=%d initdone=%d wb=%d pb=%d frames=%" PRIu64 "\n",
              f_menu ? f_menu() : -1,
              f_fn ? f_fn() : -1,
              f_qn ? f_qn() : -1,
              f_caut ? f_caut() : -1,
              f_ufb ? f_ufb() : -1,
              f_init ? f_init() : -1,
              f_idn ? f_idn() : -1,
              f_wb ? f_wb() : -1,
              f_pb ? f_pb() : -1,
              sim_present_seq);
}

typedef struct {
    uint32_t vid;
    uint32_t param;
} sim_openview_req_t;

static pthread_mutex_t sim_evq_mtx = PTHREAD_MUTEX_INITIALIZER;
static sim_evq_ring_t sim_evq;
static sim_openview_req_t sim_ovq[8];
static unsigned sim_ovq_head = 0, sim_ovq_tail = 0;
static volatile int sim_need_ui_sync = 0;
static volatile int sim_need_open_menu = 0;
static volatile int sim_pending_shootmode = -1;
static volatile int sim_pending_flip = -1;
static volatile int sim_stub_exp_mode = 1;
static volatile int sim_boot_shoot_waiting = 0;

/* Held-key auto-repeat state (protected by sim_evq_mtx) */
static uint32_t sim_held_key_code = 0u;
static void    *sim_held_key_cb = NULL;
static uint64_t sim_held_key_next_ms = 0ull;
static uint32_t sim_held_key_rep_cnt = 0u;
static uint32_t sim_last_rep_code = 0u;
static uint32_t sim_last_rep_cnt = 0u;

static void sim_wake_ui_repaint(void)
{
#if SIM_GEN1_UI_WAKE_FD != 0
    if (!object_base) return;
    int wfd = *(volatile int *)(object_base + SIM_GEN1_UI_WAKE_FD);
    if (wfd <= 2) return;
    if (__sync_lock_test_and_set(&sim_ui_wake_pending, 1) == 0) {
        char b = 1;
        ssize_t r;
        do { r = write(wfd, &b, 1); } while (r < 0 && errno == EINTR);
        if (r != 1) __sync_lock_release(&sim_ui_wake_pending);
    }
#endif
}

static void sim_evq_push(int is_tp, void *fn, const sim_infra_ev_t *pkt)
{
    pthread_mutex_lock(&sim_evq_mtx);
    int rc = sim_evq_ring_push(&sim_evq, is_tp, fn, pkt);
    pthread_mutex_unlock(&sim_evq_mtx);
    if (rc < 0) {
        sim_tline("SIM_WARN evq_drop\n");
    }
    sim_wake_ui_repaint();
}

static void sim_handle_keyin(const char *arg)
{
    char *end = NULL;
    uint32_t code = (uint32_t)strtoul(arg, &end, 16);
    if (end == arg) { sim_tline("SIM_ERR bad_keyin\n"); return; }
    while (*end == ' ') ++end;
    int do_press = 0, do_rel = 0, do_rep = 0, has_explicit_rep = 0;
    uint32_t rep_cnt = 1u;
    if (!strcmp(end, "press")) {
        do_press = 1;
    } else if (!strcmp(end, "release")) {
        do_rel = 1;
    } else if (!strncmp(end, "repeat", 6) && (end[6] == '\0' || end[6] == ' ')) {
        do_rep = 1;
        if (end[6] == ' ') {
            unsigned long v = strtoul(end + 7, NULL, 10);
            if (v > 0ul && v < 10000ul) {
                rep_cnt = (uint32_t)v;
                has_explicit_rep = 1;
            }
        }
    } else if (!strcmp(end, "click") || !*end) {
        do_press = 1;
        do_rel = 1;
    } else {
        sim_tline("SIM_ERR bad_keyin_mode\n");
        return;
    }

    typedef int (*fn_cb_t)(int, sim_infra_ev_t *);
    static fn_cb_t cb = NULL;
    if (!cb) cb = (fn_cb_t)sim_resolve_sym("_ZN12InputService16callback_convertEiP16_InfraInputEvent");
    if (!cb) { sim_tline("SIM_ERR no_callback_convert\n"); return; }

    uint32_t base = code & ~0xFu;
    sim_infra_ev_t pkt;

    if (do_rep) {
        pthread_mutex_lock(&sim_evq_mtx);
        if (!has_explicit_rep) {
            if (sim_held_key_code == base) {
                rep_cnt = ++sim_held_key_rep_cnt;
            } else if (sim_last_rep_code == base) {
                rep_cnt = ++sim_last_rep_cnt;
            } else {
                sim_last_rep_code = base;
                sim_last_rep_cnt = 1u;
                rep_cnt = 1u;
            }
        } else {
            if (sim_held_key_code == base) sim_held_key_rep_cnt = rep_cnt;
            sim_last_rep_code = base;
            sim_last_rep_cnt = rep_cnt;
        }
        if (sim_held_key_code == base) {
            sim_held_key_next_ms = sim_mono_ms() + SIM_KEY_REPEAT_PERIOD;
        }
        pthread_mutex_unlock(&sim_evq_mtx);
        memset(&pkt, 0, sizeof pkt);
        pkt.w0 = base;
        pkt.w2 = 1u;
        pkt.w4 = 1u;
        pkt.w5 = rep_cnt;
        sim_evq_push(0, (void *)cb, &pkt);
        if (base == SIM_CAM_KEY_ZOOM_W || base == SIM_CAM_KEY_ZOOM_T) {
            sim_cam_on_key(base, 1);
        }
        sim_tline("SIM_KEYIN_OK 0x%08x\n", (unsigned)code);
        return;
    }

    if (do_press) {
        memset(&pkt, 0, sizeof pkt);
        pkt.w0 = base;
        pkt.w2 = 1u;
        pkt.w4 = 1u;
        if (!do_rel) {
            pthread_mutex_lock(&sim_evq_mtx);
            sim_last_rep_code = base;
            sim_last_rep_cnt = 0u;
            if (sim_is_repeatable_key(base)) {
                sim_held_key_code = base;
                sim_held_key_cb = (void *)cb;
                sim_held_key_next_ms = sim_mono_ms() + SIM_KEY_REPEAT_DELAY;
                sim_held_key_rep_cnt = 0u;
            }
            pthread_mutex_unlock(&sim_evq_mtx);
        }
        sim_evq_push(0, (void *)cb, &pkt);
        sim_cam_on_key(base, 1);
    }
    if (do_press && do_rel) usleep(5000);
    if (do_rel) {
        pthread_mutex_lock(&sim_evq_mtx);
        if (sim_held_key_code == base) {
            sim_held_key_code = 0u;
            sim_held_key_cb = NULL;
            sim_held_key_rep_cnt = 0u;
        }
        if (sim_last_rep_code == base) {
            sim_last_rep_code = 0u;
            sim_last_rep_cnt = 0u;
        }
        pthread_mutex_unlock(&sim_evq_mtx);
        memset(&pkt, 0, sizeof pkt);
        pkt.w0 = base;
        pkt.w3 = 1u;
        pkt.w4 = 1u;
        sim_evq_push(0, (void *)cb, &pkt);
        sim_cam_on_key(base, 0);
    }
    sim_tline("SIM_KEYIN_OK 0x%08x\n", (unsigned)code);
}

static void sim_handle_dial(const char *arg)
{
    char which[16] = {0};
    int delta = 0;
    if (sscanf(arg, "%15s %d", which, &delta) != 2 || delta == 0) {
        sim_tline("SIM_ERR bad_dial\n");
        return;
    }
    typedef int (*fn_cb_t)(int, sim_infra_ev_t *);
    static fn_cb_t cb = NULL;
    if (!cb) {
        cb = (fn_cb_t)sim_resolve_sym("_ZN12InputService26callback_dial_signed_speedEiP16_InfraInputEvent");
#if defined(SIM_GEN1_P_VIEW_MANAGER) && (SIM_GEN1_P_VIEW_MANAGER == 0x149221cu)
        if (!cb && object_base) cb = (fn_cb_t)(object_base + 0x11ece5u);
#endif
    }
    if (!cb) { sim_tline("SIM_ERR no_callback_dial\n"); return; }

    uint32_t code = 0u;
    if (!strcmp(which, "top"))        code = 0x15070030u;
    else if (!strcmp(which, "wheel")) code = 0x15070040u;
    else { sim_tline("SIM_ERR bad_dial_name\n"); return; }

    if (delta > 32) delta = 32;
    else if (delta < -32) delta = -32;
    int steps = delta < 0 ? -delta : delta;
    uint32_t step_val = (delta > 0) ? 1u : (uint32_t)-1;
    for (int i = 0; i < steps; ++i) {
        sim_infra_ev_t pkt;
        memset(&pkt, 0, sizeof pkt);
        pkt.w0 = code;
        pkt.w2 = step_val;
        pkt.w3 = step_val;
        pkt.w4 = 1u;
        sim_evq_push(0, (void *)cb, &pkt);
        if (i + 1 < steps) usleep(12000);
    }
    sim_tline("SIM_DIAL_OK %s %d\n", which, delta);
}

static void sim_handle_touch(const char *arg)
{
    char op[16] = {0};
    int x = 0, y = 0;
    if (sscanf(arg, "%15s %d %d", op, &x, &y) != 3) {
        sim_tline("SIM_ERR bad_touch\n");
        return;
    }
    if (x < 0) x = 0;
    if (x > 639) x = 639;
    if (y < 0) y = 0;
    if (y > 479) y = 479;
    typedef int (*fn_tp_t)(int, sim_infra_ev_t *);
    static fn_tp_t tp = NULL;
    if (!tp) tp = (fn_tp_t)sim_resolve_sym("_ZN12InputService11callback_tpEiP16_InfraInputEvent");
    if (!tp) { sim_tline("SIM_ERR no_callback_tp\n"); return; }

    sim_infra_ev_t pkt;
    uint32_t xy = (((uint32_t)(uint16_t)x) << 16) | (uint32_t)(uint16_t)y;
    if (!strcmp(op, "down") || !strcmp(op, "tap")) {
        memset(&pkt, 0, sizeof pkt);
        pkt.w0 = 0x11013001u; pkt.w1 = xy; pkt.w2 = 1u; pkt.w4 = 0x0002u;
        sim_evq_push(1, (void *)tp, &pkt);
    }
    if (!strcmp(op, "tap")) usleep(12000);
    if (!strcmp(op, "move")) {
        memset(&pkt, 0, sizeof pkt);
        pkt.w0 = 0x11013001u; pkt.w1 = xy; pkt.w2 = SIM_TP_MOVE_STATUS; pkt.w4 = 0x0002u;
        sim_evq_push(1, (void *)tp, &pkt);
    }
    if (!strcmp(op, "up") || !strcmp(op, "tap")) {
        memset(&pkt, 0, sizeof pkt);
        pkt.w0 = 0x11013001u; pkt.w1 = xy; pkt.w3 = 1u; pkt.w4 = 0x0002u;
        sim_evq_push(1, (void *)tp, &pkt);
    }
    if (strcmp(op, "move") != 0) {
        sim_tline("SIM_TOUCH_OK %s %d %d\n", op, x, y);
    }
}

static void sim_do_flip_on_ui(int fl)
{
    typedef void (*fn_r180_t)(int);
    typedef void (*fn_flip_t)(int, int);
    static fn_r180_t fn_r180 = NULL;
    static fn_flip_t fn_flip = NULL;
    static int flip_resolved = 0;
    if (!flip_resolved && object_base) {
        fn_r180 = (fn_r180_t)sim_resolve_sym("_ZN12InputService16setViewCoordR180Eb");
        fn_flip = (fn_flip_t)sim_resolve_sym("_ZN12InputService13setFlipStatusEbb");
        flip_resolved = 1;
    }
    if (fn_r180) fn_r180(fl);
    if (fn_flip) fn_flip(fl, 1);
    sim_tline("SIM_FLIP_OK %d r180=%p flip=%p\n", fl, (void *)fn_r180, (void *)fn_flip);
}

static void sim_handle_flip(const char *arg)
{
    int fl = atoi(arg) ? 1 : 0;
    sim_flipped = fl;
    __sync_lock_test_and_set(&sim_pending_flip, fl);
    __sync_lock_test_and_set(&sim_need_ui_sync, 1);
    sim_wake_ui_repaint();
}

static void sim_queue_openview(uint32_t vid, uint32_t param)
{
    pthread_mutex_lock(&sim_evq_mtx);
    unsigned next = (sim_ovq_head + 1u) % 8u;
    if (next != sim_ovq_tail) {
        sim_ovq[sim_ovq_head].vid = vid;
        sim_ovq[sim_ovq_head].param = param;
        sim_ovq_head = next;
    }
    pthread_mutex_unlock(&sim_evq_mtx);
    __sync_lock_test_and_set(&sim_need_ui_sync, 1);
    sim_wake_ui_repaint();
}

static int sim_invoke_vtable_openview(uintptr_t root, uintptr_t view_key, uint32_t param)
{
    uintptr_t node = root + SIM_GEN1_OWNER_OFF;
    uintptr_t vptr = *(uint32_t *)node;
    void (*open_view)(void *, uintptr_t, uint32_t) =
        vptr >= 0x1000u ? (void *)(uintptr_t)*(uint32_t *)(vptr + 0x20u) : NULL;
    if ((uintptr_t)open_view < 0x1000u) return -1;
    open_view((void *)node, view_key, param);
    return 0;
}

static void sim_do_openview_on_ui(uint32_t vid, uint32_t param)
{
    if (!object_base || !views_base) { sim_tline("SIM_ERR no_bases\n"); return; }
    uintptr_t mgr = 0;
    uintptr_t root = sim_find_view_root(object_base, &mgr, 0, NULL);
    if (!mgr) { sim_tline("SIM_ERR no_mgr\n"); return; }
    if (!root) { sim_tline("SIM_ERR no_root\n"); return; }
    if (sim_invoke_vtable_openview(root, (uintptr_t)vid, param) != 0) {
        sim_tline("SIM_ERR no_vtable_openview\n");
        return;
    }
    sim_tline("SIM_OPENVIEW_OK 0x%lx flag=0x%lx\n", (unsigned long)vid, (unsigned long)param);
}

static void sim_handle_openview(const char *arg)
{
    unsigned long vid = 0, param = 1;
    int n = sscanf(arg, "%lx %lx", &vid, &param);
    if (n < 1 || !object_base) { sim_tline("SIM_ERR bad_openview\n"); return; }
    sim_queue_openview((uint32_t)vid, (uint32_t)param);
}

static void sim_do_shootmode_on_ui(int sm)
{
    if (!object_base || !views_base) return;
    sim_cam_state_t st;
    sim_cam_snapshot(&st);

    /* Write native Sony Backup keys matching CmnViewExpMode::openNextShootingView
     * (viewUnified2.so:0x6d26ea..0x6d2874):
     *   0x01071d27: shoot mode (0=Still, 1=Movie, 2=S&Q)
     *   0x0107156a: S&Q flag (0=Still/Movie, 1=S&Q)
     *   0x010708bf: exposure dial byte (0x01..0x05=Still, 0x14=Movie, 0x27=S&Q) */
    typedef int (*fn_bk_write_t)(int, const void *);
    static fn_bk_write_t fn_bk = NULL;
    static int bk_checked = 0;
    if (!bk_checked) {
        fn_bk = (fn_bk_write_t)sim_resolve_sym("_ZN21CmnViewModelIfWrapper11backupWriteEiPKv");
        if (!fn_bk) fn_bk = (fn_bk_write_t)sim_resolve_sym("_ZN13BackupManager10Bkup_WriteEiPKv");
        bk_checked = 1;
    }
    if (fn_bk) {
        uint8_t mode_buf[4] = { (uint8_t)sm, 0u, 0u, 0u };
        uint8_t exp_buf[4]  = { sim_shoot_exp_to_bkup_val(sm, st.exp_mode), 0u, 0u, 0u };
        (void)fn_bk(0x01071d27, mode_buf);
        /* Match CmnViewExpMode::openNextShootingView (viewUnified2.so:0x6d26ea..0x6d28cc):
         * only write S&Q flag 0x0107156a for Movie/S&Q so ViewMovieRecPatch::UserTerminate
         * does not see it cleared prematurely during S&Q/Movie -> Still teardown. */
        if (sm != SIM_CAM_SHOOT_STILL) {
            uint8_t sq_buf[4] = { (sm == SIM_CAM_SHOOT_SQ) ? 1u : 0u, 0u, 0u, 0u };
            (void)fn_bk(0x0107156a, sq_buf);
        }
        (void)fn_bk(0x010708bf, exp_buf);
    }

    /* Note: do NOT call CmnForUseMultipleViewStatus::setMovieModeStatus() before the old
     * shooting view closes — CmnViewExpMode::openNextShootingView (0x6d2624..0x6d2880) leaves
     * MovieModeStatus management to ViewMovieRecPatch / ViewStlrec lifecycle transitions so
     * getCurrentMovieModelId() stays consistent during ViewMovieRecPatch teardown. */

#if !SIM_GEN1_VIEW_IS_STRING
    uint32_t target_vid = (sm == SIM_CAM_SHOOT_STILL) ? SIM_GEN1_VIEW_SHOOT_ID : SIM_GEN1_VIEW_MOVIE_ID;
    /* Plain rv (no 0x20000000/0x40000000) selects ViewStlrec full shooting HUD layout 0x0b
     * in both UserGetLoadInfo (0x296338) and UserGetReloadInfo (0x2963b8). */
    uint32_t boot_elem = (sm == SIM_CAM_SHOOT_MOVIE) ? 0x20000012u :
                         (sm == SIM_CAM_SHOOT_SQ)    ? 0x20000013u :
                         sim_exp_mode_to_rec_view(st.exp_mode);

    /* Match CmnViewExpMode::openNextShootingView (viewUnified2.so:0x6d287c):
     * open shooting view directly via viewManagerIf::openView(vid, boot_elem). */
    typedef void (*fn_vmif_openview_t)(int, int);
    static fn_vmif_openview_t fn_vmif_ov = NULL;
    static int vmif_checked = 0;
    if (!vmif_checked) {
        fn_vmif_ov = (fn_vmif_openview_t)sim_resolve_sym("_ZN13viewManagerIf8openViewEii");
        vmif_checked = 1;
    }
    if (fn_vmif_ov) {
        fn_vmif_ov((int)target_vid, (int)boot_elem);
    } else {
        uintptr_t mgr = 0;
        uintptr_t root = sim_find_view_root(object_base, &mgr, 0, NULL);
        if (root) {
#if SIM_GEN1_OPEN_VIEW_FN != 0
            ((void (*)(void *, int, int))(views_base + SIM_GEN1_OPEN_VIEW_FN))(
                (void *)(root + SIM_GEN1_OWNER_OFF), (int)target_vid, (int)boot_elem);
#else
            (void)sim_invoke_vtable_openview(root, (uintptr_t)target_vid, boot_elem);
#endif
        }
    }
#endif
    sim_cam_notify(SIM_CAM_NOTIFY_EXPOSURE);
}

static void sim_handle_shootmode(const char *arg)
{
    char mode[16] = {0};
    if (sscanf(arg, "%15s", mode) != 1) {
        sim_tline("SIM_ERR bad_shootmode\n");
        return;
    }
    int sm = SIM_CAM_SHOOT_STILL;
    if (!strcmp(mode, "still") || !strcmp(mode, "0")) {
        sm = SIM_CAM_SHOOT_STILL;
    } else if (!strcmp(mode, "movie") || !strcmp(mode, "1")) {
        sm = SIM_CAM_SHOOT_MOVIE;
    } else if (!strcmp(mode, "sq") || !strcmp(mode, "2")) {
        sm = SIM_CAM_SHOOT_SQ;
    } else {
        sim_tline("SIM_ERR bad_shootmode\n");
        return;
    }
    sim_cam_set_shoot_mode(sm);
    __sync_lock_test_and_set(&sim_pending_shootmode, sm);
    __sync_lock_test_and_set(&sim_need_ui_sync, 1);
    sim_wake_ui_repaint();
#if SIM_GEN1_VIEW_IS_STRING
    sim_tline("SIM_SHOOTMODE_OK %s view=%s\n", mode, SIM_GEN1_VIEW_SHOOT_STR);
#else
    uint32_t vid = (sm == SIM_CAM_SHOOT_STILL) ? SIM_GEN1_VIEW_SHOOT_ID : SIM_GEN1_VIEW_MOVIE_ID;
    sim_tline("SIM_SHOOTMODE_OK %s view=0x%lx\n", mode, (unsigned long)vid);
#endif
}

static void sim_handle_set_exp_mode(const char *arg)
{
    int mode = atoi(arg);
    sim_stub_exp_mode = mode;
    sim_cam_sync_exp_mode_from_fw(mode);
    sim_cam_notify(SIM_CAM_NOTIFY_EXPOSURE);
    sim_cam_handle_query("");
    sim_tline("SIM_EXP_MODE_SET %d\n", sim_stub_exp_mode);
    __sync_lock_test_and_set(&sim_need_ui_sync, 1);
    sim_wake_ui_repaint();
}

static void sim_handle_set_rec(const char *arg)
{
    sim_movie_rec = atoi(arg) ? 1 : 0;
    sim_cam_notify(SIM_CAM_NOTIFY_MOVIE_REC);
    sim_tline("SIM_REC_SET %d\n", sim_movie_rec);
}

static void sim_handle_sd_rescan(const char *arg)
{
    (void)arg;
    int cnt = sim_model_bridge_sd_rescan();
    sim_tline("SIM_SD_RESCAN_OK count=%d\n", cnt);
}

static void sim_handle_repaint(const char *arg)
{
    (void)arg;
    __sync_lock_test_and_set(&sim_need_ui_sync, 1);
    sim_wake_ui_repaint();
    sim_tline("SIM_REPAINT_OK\n");
}

#if SIM_GEN1_EXPMODE_GET_OFF != 0 && SIM_GEN1_EXPMODE_SET_OFF != 0
static int sim_stub_exp_get(void *self)
{
    (void)self;
    int fw_mode = sim_cam_get_fw_exp_mode();
    int base = (fw_mode >= SIM_CAM_EXP_P && fw_mode <= SIM_CAM_EXP_M) ? fw_mode : sim_stub_exp_mode;
    return sim_cam_fw_exp_mode_for_shoot(sim_cam_get_shoot_mode(), base);
}
static void sim_stub_exp_set(int raw)
{
    int sm = SIM_CAM_SHOOT_STILL, em = SIM_CAM_EXP_P;
    if (sim_cam_exp_mode_from_fw_raw(raw, &sm, &em)) {
        sim_stub_exp_mode = em;
        sim_cam_sync_exp_mode_from_fw(em);
        if (raw >= 0x1b) sim_cam_set_shoot_mode(sm);
        sim_cam_notify(SIM_CAM_NOTIFY_EXPOSURE);
    }
}
#endif

static void sim_patch_expmode_once(void)
{
#if SIM_GEN1_EXPMODE_GET_OFF != 0 && SIM_GEN1_EXPMODE_SET_OFF != 0
    static int done = 0;
    if (done || !views_base) return;
    uintptr_t g = views_base + SIM_GEN1_EXPMODE_GET_OFF;
    uintptr_t s = views_base + SIM_GEN1_EXPMODE_SET_OFF;
    mprotect((void *)(g & ~4095u), 4096, PROT_READ | PROT_WRITE | PROT_EXEC);
    thumb_jump((unsigned char *)g, (uintptr_t)sim_stub_exp_get);
    thumb_jump((unsigned char *)s, (uintptr_t)sim_stub_exp_set);
    __builtin___clear_cache((char *)g, (char *)(s + 8));
    done = 1;
    sim_tline("SIM_EXPMODE_PATCHED mode=%d\n", sim_stub_exp_mode);
#endif
}

static void sim_do_open_menu_on_ui(void)
{
    if (!object_base || !views_base) { sim_tline("SIM_ERR no_bases\n"); return; }
    uintptr_t mgr = 0;
    uintptr_t root = sim_find_view_root(object_base, &mgr, 0, NULL);
    if (!mgr) { sim_tline("SIM_ERR no_mgr\n"); return; }
    if (!root) { sim_tline("SIM_ERR no_root\n"); return; }
#if SIM_GEN1_MENU_ENABLE_FN != 0
    ((void (*)(int))(views_base + SIM_GEN1_MENU_ENABLE_FN))(1);
#endif
#if SIM_GEN1_MENU_IS_OPEN_FN != 0
    if (((unsigned (*)(void))(views_base + SIM_GEN1_MENU_IS_OPEN_FN))()) {
        sim_tline("SIM_OPEN_MENU_SKIP already_open\n");
        return;
    }
#endif
    ((void (*)(void *, int))(views_base + SIM_GEN1_OPEN_MENU_FN))((void *)(root + SIM_GEN1_OWNER_OFF), 0);
    sim_tline("SIM_OPEN_MENU_OK root=%p\n", (void *)root);
}

static void sim_handle_open_menu(const char *arg)
{
    (void)arg;
    __sync_lock_test_and_set(&sim_need_open_menu, 1);
    __sync_lock_test_and_set(&sim_need_ui_sync, 1);
    sim_wake_ui_repaint();
}

static int sim_has_pending_ui_work(void)
{
    int pending = 0;
    pthread_mutex_lock(&sim_evq_mtx);
    if (sim_evq.head != sim_evq.tail || sim_ovq_head != sim_ovq_tail) {
        pending = 1;
    }
    pthread_mutex_unlock(&sim_evq_mtx);
    if (pending) return 1;
    if (__sync_fetch_and_add(&sim_need_open_menu, 0) != 0) return 1;
    if (__sync_fetch_and_add(&sim_need_ui_sync, 0) != 0) return 1;
    if (__sync_fetch_and_add(&sim_pending_flip, 0) >= 0) return 1;
    if (__sync_fetch_and_add(&sim_pending_shootmode, 0) >= 0) return 1;
    return sim_model_bridge_has_pending();
}

/* Called only from sim_transport_main() so held-key repeat never busy-spins the RT UI thread. */
static int sim_held_key_timeout_ms(void)
{
    pthread_mutex_lock(&sim_evq_mtx);
    uint32_t code = sim_held_key_code;
    void *cb = sim_held_key_cb;
    uint64_t next_ms = sim_held_key_next_ms;
    pthread_mutex_unlock(&sim_evq_mtx);
    if (!code || !cb) return -1;
    return sim_held_key_remaining_ms(code, next_ms, sim_mono_ms());
}

static void sim_held_key_fire_repeat(void)
{
    uint32_t rep_code = 0u;
    void *rep_cb = NULL;
    uint32_t rep_cnt = 0u;
    pthread_mutex_lock(&sim_evq_mtx);
    if (sim_held_key_code && sim_held_key_cb) {
        uint64_t now_ms = sim_mono_ms();
        if (now_ms >= sim_held_key_next_ms) {
            sim_held_key_rep_cnt++;
            sim_held_key_next_ms = now_ms + SIM_KEY_REPEAT_PERIOD;
            rep_code = sim_held_key_code;
            rep_cb = sim_held_key_cb;
            rep_cnt = sim_held_key_rep_cnt;
        }
    }
    pthread_mutex_unlock(&sim_evq_mtx);
    if (!rep_code || !rep_cb) return;
    sim_infra_ev_t pkt;
    memset(&pkt, 0, sizeof pkt);
    pkt.w0 = rep_code;
    pkt.w2 = 1u;
    pkt.w4 = 1u;
    pkt.w5 = rep_cnt;
    sim_evq_push(0, rep_cb, &pkt);
    if (rep_code == SIM_CAM_KEY_ZOOM_W || rep_code == SIM_CAM_KEY_ZOOM_T) {
        sim_cam_on_key(rep_code, 1);
    }
}

static int sim_watchdog_poll_timeout_ms(void)
{
    if (__sync_fetch_and_add(&sim_boot_shoot_waiting, 0) != 0) return 30;
    if (sim_model_bridge_needs_watchdog()) return 30;
    return -1;
}

static void sim_run_pending_ui_cmds(void)
{
    sim_install_cam_stubs();
    sim_install_model_bridge();
    sim_patch_expmode_once();
    int drained = 0;
    for (;;) {
        sim_queued_ev_t ev;
        pthread_mutex_lock(&sim_evq_mtx);
        int ok = sim_evq_ring_pop(&sim_evq, &ev);
        pthread_mutex_unlock(&sim_evq_mtx);
        if (!ok) break;
        typedef int (*fn_ev_t)(int, sim_infra_ev_t *);
        if (ev.fn) ((fn_ev_t)ev.fn)(3, &ev.pkt);
        drained = 1;
    }

    int fl = __sync_lock_test_and_set(&sim_pending_flip, -1);
    if (fl >= 0) {
        sim_do_flip_on_ui(fl);
        drained = 1;
    }

    int sm = __sync_lock_test_and_set(&sim_pending_shootmode, -1);
    if (sm >= 0) {
        sim_do_shootmode_on_ui(sm);
        drained = 1;
    }

    for (;;) {
        sim_openview_req_t ov;
        pthread_mutex_lock(&sim_evq_mtx);
        if (sim_ovq_tail == sim_ovq_head) {
            pthread_mutex_unlock(&sim_evq_mtx);
            break;
        }
        ov = sim_ovq[sim_ovq_tail];
        sim_ovq_tail = (sim_ovq_tail + 1u) % 8u;
        pthread_mutex_unlock(&sim_evq_mtx);
        sim_do_openview_on_ui(ov.vid, ov.param);
        drained = 1;
    }

    sim_model_bridge_tick_on_ui();

    int do_menu = __sync_lock_test_and_set(&sim_need_open_menu, 0);
    int do_sync = __sync_lock_test_and_set(&sim_need_ui_sync, 0);
    if (do_menu) {
        sim_do_open_menu_on_ui();
    }
    if (do_sync || do_menu || drained) {
        static void (*fn_tick)(void) = NULL;
        static int tick_checked = 0;
        if (!tick_checked) {
            const char *sym = getenv("SIM_UI_TICK_SYM");
            if (sym && *sym) fn_tick = (void (*)(void))dlsym(RTLD_DEFAULT, sym);
            tick_checked = 1;
        }
        if (fn_tick) fn_tick();
    }
}

static void sim_request_shoot_view(uintptr_t vw_b, uintptr_t root)
{
#if SIM_GEN1_VIEW_IS_STRING
    (void)vw_b;
    (void)sim_invoke_vtable_openview(root, (uintptr_t)SIM_GEN1_VIEW_SHOOT_STR, 3u);
#elif SIM_GEN1_CLOSE_VIEW_FN != 0 && SIM_GEN1_OPEN_VIEW_FN != 0
    if (SIM_GEN1_VIEW_CLOSE_ID_0) {
        ((void (*)(void *, int))(vw_b + SIM_GEN1_CLOSE_VIEW_FN))(
            (void *)(root + SIM_GEN1_OWNER_OFF), (int)SIM_GEN1_VIEW_CLOSE_ID_0);
    }
    if (SIM_GEN1_VIEW_CLOSE_ID_1) {
        ((void (*)(void *, int))(vw_b + SIM_GEN1_CLOSE_VIEW_FN))(
            (void *)(root + SIM_GEN1_OWNER_OFF), (int)SIM_GEN1_VIEW_CLOSE_ID_1);
    }
    sim_cam_state_t st;
    sim_cam_snapshot(&st);
    uint32_t rv = sim_exp_mode_to_rec_view(st.exp_mode);
    ((void (*)(void *, int, int))(vw_b + SIM_GEN1_OPEN_VIEW_FN))(
        (void *)(root + SIM_GEN1_OWNER_OFF), (int)SIM_GEN1_VIEW_SHOOT_ID, (int)rv);
#else
    (void)vw_b;
    (void)sim_invoke_vtable_openview(root, (uintptr_t)SIM_GEN1_VIEW_SHOOT_ID, 3u);
#endif
}

static void sim_maybe_open_shoot_view(uintptr_t obj_b, uintptr_t vw_b, long cur_ui_tid)
{
    static int shoot_state = 0; /* 0=not requested, 1=requested, 2=announced */
    static uint64_t shoot_req_frame = 0;
    static uint64_t shoot_req_ms = 0;
    static int shoot_wait_ticks = 0;
    static int shoot_retries = 0;
    if (shoot_state >= 2 || !obj_b || !vw_b || sim_gettid() != cur_ui_tid) return;
    if (__sync_fetch_and_add(&sim_transport_fd, 0) < 0) return;

    uintptr_t manager = 0;
    int has_shoot = 0;
    uintptr_t root = sim_find_view_root(obj_b, &manager, SIM_VIEW_CHECK_SHOOT, &has_shoot);
    if (!manager || !*(uint32_t *)(manager + 8) || !*(uint32_t *)(manager + 12) ||
        !*(uint32_t *)(manager + 16) || !*(uint32_t *)(manager + 28)) {
        return;
    }

    if (shoot_state == 0) {
        if (has_shoot) {
            if (sim_present_seq > 0) {
                shoot_state = 2;
                __sync_lock_test_and_set(&sim_boot_shoot_waiting, 0);
#if SIM_GEN1_MENU_ENABLE_FN != 0
                ((void (*)(int))(vw_b + SIM_GEN1_MENU_ENABLE_FN))(1);
#endif
                sim_cam_notify(SIM_CAM_NOTIFY_ALL);
                sim_tline("SIM_SHOOT_OPENED existing=1\n");
            } else {
                shoot_req_frame = sim_present_seq;
                shoot_req_ms = sim_mono_ms();
                shoot_state = 1;
                __sync_lock_test_and_set(&sim_boot_shoot_waiting, 1);
                sim_wake_ui_repaint();
            }
            return;
        }
        if (!root || *(uint32_t *)root != vw_b + SIM_GEN1_ROOT_VPTR ||
            *(uint32_t *)(root + SIM_GEN1_OWNER_OFF) != vw_b + SIM_GEN1_OWNER_VPTR ||
            *(uint32_t *)(root + 0x24) != manager) return;
        shoot_req_frame = sim_present_seq;
        shoot_req_ms = sim_mono_ms();
        shoot_state = 1;
        __sync_lock_test_and_set(&sim_boot_shoot_waiting, 1);
        shoot_wait_ticks = 0;
        sim_request_shoot_view(vw_b, root);
        sim_wake_ui_repaint();
        return;
    }

    shoot_wait_ticks++;
    if (has_shoot) {
#if defined(SIM_GEN1_P_VIEW_MANAGER) && (SIM_GEN1_P_VIEW_MANAGER == 0x149221cu)
        uint32_t ptree = *(const volatile uint32_t *)(obj_b + 0x1459758u);
        if (ptree > 0u) {
            uint64_t now_ms = sim_mono_ms();
            if ((now_ms >= shoot_req_ms ? (now_ms - shoot_req_ms) : 0ull) < 4000ull) {
                return;
            }
        }
#endif
        if (sim_present_seq > shoot_req_frame || shoot_wait_ticks >= 20) {
            shoot_state = 2;
            __sync_lock_test_and_set(&sim_boot_shoot_waiting, 0);
#if SIM_GEN1_MENU_ENABLE_FN != 0
            ((void (*)(int))(vw_b + SIM_GEN1_MENU_ENABLE_FN))(1);
#endif
            sim_cam_notify(SIM_CAM_NOTIFY_ALL);
            sim_tline("SIM_SHOOT_OPENED root=%p frames=%" PRIu64 "\n", (void *)root, sim_present_seq);
        }
        return;
    }
    if (shoot_wait_ticks >= 4 && shoot_retries < 5 &&
        root && *(uint32_t *)root == vw_b + SIM_GEN1_ROOT_VPTR &&
        *(uint32_t *)(root + SIM_GEN1_OWNER_OFF) == vw_b + SIM_GEN1_OWNER_VPTR &&
        *(uint32_t *)(root + 0x24) == manager) {
        shoot_retries++;
        shoot_wait_ticks = 0;
        shoot_req_frame = sim_present_seq;
        sim_request_shoot_view(vw_b, root);
        sim_wake_ui_repaint();
    } else if (shoot_wait_ticks >= 25) {
        shoot_state = 2;
        __sync_lock_test_and_set(&sim_boot_shoot_waiting, 0);
        sim_cam_notify(SIM_CAM_NOTIFY_ALL);
        sim_tline("SIM_SHOOT_OPENED root=%p fallback=1\n", (void *)root);
    }
}

#endif /* !SIM_INPUT_HOST_TEST */

#endif
