/* Hardware input injection, Sony UI self-pipe wakeup, and view navigation. */
#ifndef SIM_INPUT_H
#define SIM_INPUT_H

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

typedef struct {
    uint32_t vid;
    uint32_t param;
} sim_openview_req_t;

static pthread_mutex_t sim_evq_mtx = PTHREAD_MUTEX_INITIALIZER;
static sim_queued_ev_t sim_evq[64];
static unsigned sim_evq_head = 0, sim_evq_tail = 0;
static sim_openview_req_t sim_ovq[8];
static unsigned sim_ovq_head = 0, sim_ovq_tail = 0;
static int sim_dial_flipped = 0;
static volatile int sim_need_ui_sync = 0;
static volatile int sim_need_open_menu = 0;
static volatile int sim_stub_exp_mode = 1;

static void sim_wake_ui_repaint(void)
{
    if (!object_base) return;
    int wfd = *(volatile int *)(object_base + 0x1492208);
    if (wfd <= 2) return;
    if (__sync_lock_test_and_set(&sim_ui_wake_pending, 1) == 0) {
        char b = 1;
        ssize_t r;
        do { r = write(wfd, &b, 1); } while (r < 0 && errno == EINTR);
        if (r != 1) __sync_lock_release(&sim_ui_wake_pending);
    }
}

static void sim_evq_push(int is_tp, void *fn, const sim_infra_ev_t *pkt)
{
    pthread_mutex_lock(&sim_evq_mtx);
    unsigned next = (sim_evq_head + 1u) % 64u;
    if (next != sim_evq_tail) {
        sim_evq[sim_evq_head].is_tp = is_tp;
        sim_evq[sim_evq_head].fn = fn;
        sim_evq[sim_evq_head].pkt = *pkt;
        sim_evq_head = next;
    }
    pthread_mutex_unlock(&sim_evq_mtx);
    sim_wake_ui_repaint();
}

static void sim_handle_keyin(const char *arg)
{
    char *end = NULL;
    uint32_t code = (uint32_t)strtoul(arg, &end, 16);
    if (end == arg) { sim_tline("SIM_ERR bad_keyin\n"); return; }
    while (*end == ' ') ++end;
    int do_press = 1, do_rel = 1;
    if (!strcmp(end, "press")) { do_press = 1; do_rel = 0; }
    else if (!strcmp(end, "release")) { do_press = 0; do_rel = 1; }
    else if (!strcmp(end, "click") || !*end) { do_press = 1; do_rel = 1; }
    else { sim_tline("SIM_ERR bad_keyin_mode\n"); return; }

    typedef int (*fn_cb_t)(int, sim_infra_ev_t *);
    static fn_cb_t cb = NULL;
    if (!cb) cb = (fn_cb_t)sim_resolve_sym("_ZN12InputService16callback_convertEiP16_InfraInputEvent");
    if (!cb) { sim_tline("SIM_ERR no_callback_convert\n"); return; }
    sim_infra_ev_t pkt;
    if (do_press) {
        memset(&pkt, 0, sizeof pkt);
        pkt.w0 = code & ~0xFu;
        pkt.w2 = 1u;
        pkt.w4 = 1u;
        sim_evq_push(0, (void *)cb, &pkt);
    }
    if (do_press && do_rel) usleep(25000);
    if (do_rel) {
        memset(&pkt, 0, sizeof pkt);
        pkt.w0 = code & ~0xFu;
        pkt.w3 = 1u;
        pkt.w4 = 1u;
        sim_evq_push(0, (void *)cb, &pkt);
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
    if (!cb) cb = (fn_cb_t)sim_resolve_sym("_ZN12InputService16callback_convertEiP16_InfraInputEvent");
    if (!cb) { sim_tline("SIM_ERR no_callback_convert\n"); return; }
    uint32_t code = 0;
    if (!strcmp(which, "top")) code = sim_dial_flipped ? 0x150700D0u : 0x15070030u;
    else if (!strcmp(which, "wheel")) code = sim_dial_flipped ? 0x150701C0u : 0x15070040u;
    else { sim_tline("SIM_ERR bad_dial_name\n"); return; }

    if (delta > 32) delta = 32;
    else if (delta < -32) delta = -32;
    int steps = delta < 0 ? -delta : delta;
    for (int i = 0; i < steps; ++i) {
        sim_infra_ev_t pkt;
        memset(&pkt, 0, sizeof pkt);
        pkt.w0 = code;
        pkt.w2 = (delta > 0) ? 1u : 0u;
        pkt.w3 = (delta < 0) ? 1u : 0u;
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
        pkt.w0 = 0x11013001u; pkt.w1 = xy; pkt.w2 = 1u; pkt.w4 = 0x0002u;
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

static void sim_handle_flip(const char *arg)
{
    int fl = atoi(arg) ? 1 : 0;
    sim_flipped = fl;
    typedef void (*fn_r180_t)(int, int);
    fn_r180_t fn_r180 = (fn_r180_t)sim_resolve_sym("_ZN12InputService16setViewCoordR180Eb");
    if (fn_r180) fn_r180(fl, fl);
    sim_dial_flipped = fl;
    sim_tline("SIM_FLIP_OK %d r180=%p\n", fl, (void *)fn_r180);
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

static void sim_do_openview_on_ui(uint32_t vid, uint32_t param)
{
    if (!object_base || !views_base) { sim_tline("SIM_ERR no_bases\n"); return; }
    uintptr_t mgr = 0;
    uintptr_t root = sim_find_view_root(object_base, &mgr, 0, NULL);
    if (!mgr) { sim_tline("SIM_ERR no_mgr\n"); return; }
    if (!root) { sim_tline("SIM_ERR no_root\n"); return; }
    uintptr_t node = root + 0x154u;
    uintptr_t vptr = *(uint32_t *)node;
    void (*open_view)(void *, uint32_t, uint32_t) =
        vptr >= 0x1000u ? (void *)(uintptr_t)*(uint32_t *)(vptr + 0x20u) : NULL;
    if ((uintptr_t)open_view < 0x1000u) { sim_tline("SIM_ERR no_vtable_openview\n"); return; }
    open_view((void *)node, vid, param);
    sim_tline("SIM_OPENVIEW_OK 0x%lx flag=0x%lx\n", (unsigned long)vid, (unsigned long)param);
}

static void sim_handle_openview(const char *arg)
{
    unsigned long vid = 0, param = 1;
    int n = sscanf(arg, "%lx %lx", &vid, &param);
    if (n < 1 || !object_base) { sim_tline("SIM_ERR bad_openview\n"); return; }
    sim_queue_openview((uint32_t)vid, (uint32_t)param);
}

static void sim_handle_shootmode(const char *arg)
{
    char mode[16] = {0};
    if (sscanf(arg, "%15s", mode) != 1) {
        sim_tline("SIM_ERR bad_shootmode\n");
        return;
    }
    uint32_t vid = 0xc3u;
    if (!strcmp(mode, "movie") || !strcmp(mode, "1") ||
        !strcmp(mode, "sq") || !strcmp(mode, "2")) {
        vid = 0x7bu;
    } else if (!strcmp(mode, "still") || !strcmp(mode, "0")) {
        vid = 0xc3u;
    } else {
        sim_tline("SIM_ERR bad_shootmode\n");
        return;
    }
    sim_queue_openview(vid, 3u);
    sim_tline("SIM_SHOOTMODE_OK %s view=0x%lx\n", mode, (unsigned long)vid);
}

static void sim_handle_set_exp_mode(const char *arg)
{
    sim_stub_exp_mode = atoi(arg);
    sim_tline("SIM_EXP_MODE_SET %d\n", sim_stub_exp_mode);
}

static void sim_handle_set_rec(const char *arg)
{
    sim_movie_rec = atoi(arg) ? 1 : 0;
    sim_tline("SIM_REC_SET %d\n", sim_movie_rec);
}

static void sim_handle_repaint(const char *arg)
{
    (void)arg;
    __sync_lock_test_and_set(&sim_need_ui_sync, 1);
    sim_wake_ui_repaint();
    sim_tline("SIM_REPAINT_OK\n");
}

static int sim_stub_exp_get(void *self) { (void)self; return sim_stub_exp_mode; }
static void sim_stub_exp_set(int raw) { if (raw >= 1 && raw <= 4) sim_stub_exp_mode = raw; }

static void sim_patch_expmode_once(void)
{
    static int done = 0;
    if (done || !views_base) return;
    uintptr_t g = views_base + 0x44121Cu, s = views_base + 0x4412B0u;
    mprotect((void *)(g & ~4095u), 4096, PROT_READ | PROT_WRITE | PROT_EXEC);
    thumb_jump((unsigned char *)g, (uintptr_t)sim_stub_exp_get);
    thumb_jump((unsigned char *)s, (uintptr_t)sim_stub_exp_set);
    __builtin___clear_cache((char *)g, (char *)(s + 8));
    done = 1;
    sim_tline("SIM_EXPMODE_PATCHED mode=%d\n", sim_stub_exp_mode);
}

static void sim_do_open_menu_on_ui(void)
{
    if (!object_base || !views_base) { sim_tline("SIM_ERR no_bases\n"); return; }
    uintptr_t mgr = 0;
    uintptr_t root = sim_find_view_root(object_base, &mgr, 0, NULL);
    if (!mgr) { sim_tline("SIM_ERR no_mgr\n"); return; }
    if (!root) { sim_tline("SIM_ERR no_root\n"); return; }
    ((void (*)(int))(views_base + 0x590f35u))(1);
    if (((unsigned (*)(void))(views_base + 0x5910b5u))()) {
        sim_tline("SIM_OPEN_MENU_SKIP already_open\n");
        return;
    }
    ((void (*)(void *, int))(views_base + 0x47de27u))((void *)(root + 0x154), 0);
    sim_tline("SIM_OPEN_MENU_OK root=%p\n", (void *)root);
}

static void sim_handle_open_menu(const char *arg)
{
    (void)arg;
    __sync_lock_test_and_set(&sim_need_open_menu, 1);
    __sync_lock_test_and_set(&sim_need_ui_sync, 1);
    sim_wake_ui_repaint();
}

static void sim_run_pending_ui_cmds(void)
{
    sim_install_cam_stubs();
    sim_patch_expmode_once();
    int drained = 0;
    for (;;) {
        sim_queued_ev_t ev;
        pthread_mutex_lock(&sim_evq_mtx);
        if (sim_evq_tail == sim_evq_head) {
            pthread_mutex_unlock(&sim_evq_mtx);
            break;
        }
        ev = sim_evq[sim_evq_tail];
        sim_evq_tail = (sim_evq_tail + 1u) % 64u;
        pthread_mutex_unlock(&sim_evq_mtx);
        typedef int (*fn_ev_t)(int, sim_infra_ev_t *);
        if (ev.fn) ((fn_ev_t)ev.fn)(3, &ev.pkt);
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

static void sim_maybe_open_shoot_view(uintptr_t obj_b, uintptr_t vw_b, long cur_ui_tid)
{
    static int shoot_state = 0; /* 0=not requested, 1=requested, 2=announced */
    static uint64_t shoot_req_frame = 0;
    static int shoot_wait_ticks = 0;
    static int shoot_retries = 0;
    if (shoot_state >= 2 || !obj_b || !vw_b || syscall(224) != cur_ui_tid) return;
    if (__sync_fetch_and_add(&sim_transport_fd, 0) < 0) return;

    uintptr_t manager = 0;
    int has_shoot = 0;
    uintptr_t root = sim_find_view_root(obj_b, &manager, 0xc3u, &has_shoot);
    if (!manager || !*(uint32_t *)(manager + 8) || !*(uint32_t *)(manager + 12) ||
        !*(uint32_t *)(manager + 16) || !*(uint32_t *)(manager + 28)) {
        return;
    }

    if (shoot_state == 0) {
        if (has_shoot) {
            if (sim_present_seq > 0) {
                shoot_state = 2;
                sim_tline("SIM_SHOOT_OPENED existing=1\n");
            } else {
                shoot_req_frame = sim_present_seq;
                shoot_state = 1;
                sim_wake_ui_repaint();
            }
            return;
        }
        if (!root || *(uint32_t *)root != vw_b + 0xbacc50u ||
            *(uint32_t *)(root + 0x154) != vw_b + 0xbace80u ||
            *(uint32_t *)(root + 0x24) != manager) return;
        shoot_req_frame = sim_present_seq;
        shoot_state = 1;
        shoot_wait_ticks = 0;
        ((void (*)(void *, int))(vw_b + 0x41a7d9u))((void *)(root + 0x154), 0xa4);
        ((void (*)(void *, int))(vw_b + 0x41a7d9u))((void *)(root + 0x154), 0x34);
        ((void (*)(void *, int, int))(vw_b + 0x41a7b1u))((void *)(root + 0x154), 0xc3, 3);
        sim_wake_ui_repaint();
        return;
    }

    /* Phase 1: wait until 0xc3 is registered in ViewManager and has presented at least 1 frame. */
    shoot_wait_ticks++;
    if (has_shoot) {
        if (sim_present_seq > shoot_req_frame || shoot_wait_ticks >= 20) {
            shoot_state = 2;
            sim_tline("SIM_SHOOT_OPENED root=%p frames=%" PRIu64 "\n", (void *)root, sim_present_seq);
        }
        return;
    }
    if (shoot_wait_ticks >= 4 && shoot_retries < 5 &&
        root && *(uint32_t *)root == vw_b + 0xbacc50u &&
        *(uint32_t *)(root + 0x154) == vw_b + 0xbace80u &&
        *(uint32_t *)(root + 0x24) == manager) {
        shoot_retries++;
        shoot_wait_ticks = 0;
        shoot_req_frame = sim_present_seq;
        ((void (*)(void *, int))(vw_b + 0x41a7d9u))((void *)(root + 0x154), 0xa4);
        ((void (*)(void *, int))(vw_b + 0x41a7d9u))((void *)(root + 0x154), 0x34);
        ((void (*)(void *, int, int))(vw_b + 0x41a7b1u))((void *)(root + 0x154), 0xc3, 3);
        sim_wake_ui_repaint();
    } else if (shoot_wait_ticks >= 25) {
        shoot_state = 2;
        sim_tline("SIM_SHOOT_OPENED root=%p fallback=1\n", (void *)root);
    }
}

#endif
