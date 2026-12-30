/* Gen1 Astra ModelManager runtime: trampolines, ParamList ABI, DataService hooks, watchdog. */
#ifndef SIM_MODEL_RUNTIME_H
#define SIM_MODEL_RUNTIME_H

/* ============================================================================
 * 5. ARMv7 Runtime Bridge: Trampolines, ParamList, DataService, Model Tables
 * ============================================================================ */


#include <dlfcn.h>
#include <sys/mman.h>

#if defined(SIM_GEN1_P_VIEW_MANAGER) && (SIM_GEN1_P_VIEW_MANAGER == 0x149221cu)
#define SIM_BRIDGE_IS_ZVE10 1
#else
#define SIM_BRIDGE_IS_ZVE10 0
#endif

/* Shared RWX trampoline arena (32B per slot, up to 128 trampolines) */
static unsigned char *sim_tramp_page = NULL;
static size_t sim_tramp_used = 0u;

static int sim_thumb_install_trampoline(uintptr_t func_addr, uintptr_t hook_fn, void **out_orig)
{
    if (!func_addr || !hook_fn || !out_orig) return -1;
    uintptr_t raw = func_addr & ~(uintptr_t)1u;
    size_t need = ((raw & 2u) != 0u) ? 10u : 8u;
    int ldr_off = -1;
    int copied = sim_thumb_decode_prologue_len((const uint8_t *)raw, need, &ldr_off);
    if (copied < (int)need || copied > 14) return -1;

    if (!sim_tramp_page) {
        void *p = mmap(NULL, 4096u, PROT_READ | PROT_WRITE | PROT_EXEC,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) return -1;
        sim_tramp_page = (unsigned char *)p;
        sim_tramp_used = 0u;
    }
    if (sim_tramp_used + 32u > 4096u) return -1;

    unsigned char *slot = sim_tramp_page + sim_tramp_used;
    sim_tramp_used += 32u;
    memset(slot, 0, 32u);
    memcpy(slot, (const void *)raw, (size_t)copied);

    if (ldr_off >= 0) {
        uint16_t hw = (uint16_t)slot[ldr_off] | ((uint16_t)slot[ldr_off + 1] << 8);
        uintptr_t orig_pc = (raw + (uintptr_t)ldr_off + 4u) & ~(uintptr_t)3u;
        uint32_t literal = *(const uint32_t *)(orig_pc + (uintptr_t)(hw & 0xFFu) * 4u);
        size_t pool_off = 28u;
        memcpy(slot + pool_off, &literal, 4u);
        size_t new_pc = ((size_t)ldr_off + 4u) & ~(size_t)3u;
        uint16_t reloc = (uint16_t)((hw & 0xFF00u) | ((pool_off - new_pc) / 4u));
        slot[ldr_off] = (unsigned char)(reloc & 0xFFu);
        slot[ldr_off + 1] = (unsigned char)(reloc >> 8);
    }

    size_t joff = (size_t)copied;
    if ((joff & 2u) != 0u) {
        slot[joff] = 0x00u;
        slot[joff + 1u] = 0xbfu; /* nop.n for 4-byte Align(PC,4) */
        joff += 2u;
    }
    thumb_jump(slot + joff, (raw + (uintptr_t)copied) | 1u);
    __builtin___clear_cache((char *)slot, (char *)(slot + 32u));
    *out_orig = (void *)((uintptr_t)slot | 1u);

    sim_thumb_patch_addr(raw, hook_fn);
    return 0;
}

/* ---- ParamList / ParamBase C ABI Helpers (#115) ---- */
typedef void *(*sim_op_new_fn_t)(size_t);
typedef int   (*sim_pl_add_fn_t)(void *pl, unsigned long key, void *prm);
typedef void *(*sim_pl_get_fn_t)(const void *pl, unsigned long key, unsigned long type);
typedef void  (*sim_prm_num_ctor_t)(void *self, int32_t val);
typedef void  (*sim_prm_str_ctor_t)(void *self, const char *s);
typedef void  (*sim_prm_pt_ctor_t)(void *self, int32_t x, int32_t y);
typedef void  (*sim_prm_bool_ctor_t)(void *self, uint8_t val);
typedef void  (*sim_prm_bin_ctor_t)(void *self, const void *buf, size_t len);
typedef void  (*sim_prm_nl_ctor_t)(void *self);
typedef void  (*sim_prm_nl_add_t)(void *self, uint32_t val);
typedef void  (*sim_prm_set_ctor_t)(void *self, const void *std_set);
typedef void  (*sim_prm_cnt_ctor_t)(void *self, uint32_t group, uint32_t item);
typedef void  (*sim_prm_cnt_add_t)(void *self, uint32_t group, uint32_t item);
typedef void  (*sim_rb_rebalance_fn_t)(int insert_left, void *x, void *p, void *header);

static sim_op_new_fn_t       sim_fn_op_new       = NULL;
static sim_pl_add_fn_t       sim_fn_pl_add       = NULL;
static sim_pl_get_fn_t       sim_fn_pl_get       = NULL;
static sim_prm_num_ctor_t    sim_fn_prm_num      = NULL;
static sim_prm_str_ctor_t    sim_fn_prm_str      = NULL;
static sim_prm_pt_ctor_t     sim_fn_prm_pt       = NULL;
static sim_prm_bool_ctor_t   sim_fn_prm_bool     = NULL;
static sim_prm_bin_ctor_t    sim_fn_prm_bin      = NULL;
static sim_prm_nl_ctor_t     sim_fn_prm_nl_ctor  = NULL;
static sim_prm_nl_add_t      sim_fn_prm_nl_add   = NULL;
static sim_prm_set_ctor_t    sim_fn_prm_set      = NULL;
static sim_prm_cnt_ctor_t    sim_fn_prm_cnt_ctor = NULL;
static sim_prm_cnt_add_t     sim_fn_prm_cnt_add  = NULL;
static sim_rb_rebalance_fn_t sim_fn_rb_rebal     = NULL;

static void sim_pl_add_num(void *pl, uint32_t key, int32_t val)
{
    if (!pl || !sim_fn_op_new || !sim_fn_pl_add || !sim_fn_prm_num) return;
    void *obj = sim_fn_op_new(0x14u);
    if (!obj) return;
    sim_fn_prm_num(obj, val);
    (void)sim_fn_pl_add(pl, (unsigned long)key, obj);
}

static void sim_pl_add_bool(void *pl, uint32_t key, uint8_t val)
{
    if (!pl || !sim_fn_op_new || !sim_fn_pl_add || !sim_fn_prm_bool) return;
    void *obj = sim_fn_op_new(0x14u);
    if (!obj) return;
    sim_fn_prm_bool(obj, val ? 1u : 0u);
    (void)sim_fn_pl_add(pl, (unsigned long)key, obj);
}

static void sim_pl_add_bin(void *pl, uint32_t key, const void *buf, size_t len)
{
    if (!pl || !buf || !sim_fn_op_new || !sim_fn_pl_add || !sim_fn_prm_bin) return;
    void *obj = sim_fn_op_new(0x18u);
    if (!obj) return;
    sim_fn_prm_bin(obj, buf, len);
    (void)sim_fn_pl_add(pl, (unsigned long)key, obj);
}

static void sim_pl_add_point(void *pl, uint32_t key, int32_t x, int32_t y)
{
    if (!pl || !sim_fn_op_new || !sim_fn_pl_add || !sim_fn_prm_pt) return;
    void *obj = sim_fn_op_new(0x18u);
    if (!obj) return;
    sim_fn_prm_pt(obj, x, y);
    (void)sim_fn_pl_add(pl, (unsigned long)key, obj);
}

SIM_MAYBE_UNUSED static void sim_pl_add_str(void *pl, uint32_t key, const char *s)
{
    if (!pl || !s || !sim_fn_op_new || !sim_fn_pl_add || !sim_fn_prm_str) return;
    void *obj = sim_fn_op_new(0x14u);
    if (!obj) return;
    sim_fn_prm_str(obj, s);
    (void)sim_fn_pl_add(pl, (unsigned long)key, obj);
}

static void sim_pl_add_numlist(void *pl, uint32_t key, const uint32_t *vals, int n)
{
    if (!pl || !sim_fn_op_new || !sim_fn_pl_add || !sim_fn_prm_nl_ctor) return;
    void *obj = sim_fn_op_new(0x1cu);
    if (!obj) return;
    sim_fn_prm_nl_ctor(obj);
    if (vals && n > 0 && sim_fn_prm_nl_add) {
        for (int i = 0; i < n; ++i) {
            sim_fn_prm_nl_add(obj, vals[i]);
        }
    }
    (void)sim_fn_pl_add(pl, (unsigned long)key, obj);
}

SIM_MAYBE_UNUSED static void sim_pl_add_cntinfolist(void *pl, uint32_t key,
                                                    uint32_t group, uint32_t item)
{
    if (!pl || !sim_fn_op_new || !sim_fn_pl_add || !sim_fn_prm_cnt_ctor) return;
    void *obj = sim_fn_op_new(0x60u);
    if (!obj) return;
    sim_fn_prm_cnt_ctor(obj, group, item);
    (void)sim_fn_pl_add(pl, (unsigned long)key, obj);
}

static int sim_pl_get_num(const void *pl, uint32_t key, int32_t *out)
{
    if (!pl || !out || !sim_fn_pl_get) return 0;
    void *p = sim_fn_pl_get(pl, (unsigned long)key, 1u);
    if (!p) return 0;
    memcpy(out, (const unsigned char *)p + 0x10, 4u);
    return 1;
}

SIM_MAYBE_UNUSED static int sim_pl_get_bool(const void *pl, uint32_t key, uint8_t *out)
{
    if (!pl || !out || !sim_fn_pl_get) return 0;
    void *p = sim_fn_pl_get(pl, (unsigned long)key, 5u);
    if (!p) return 0;
    *out = *((const uint8_t *)p + 0x10);
    return 1;
}

SIM_MAYBE_UNUSED static int sim_pl_get_point(const void *pl, uint32_t key, int32_t *x, int32_t *y)
{
    if (!pl || !sim_fn_pl_get) return 0;
    void *p = sim_fn_pl_get(pl, (unsigned long)key, 3u);
    if (!p) return 0;
    if (x) memcpy(x, (const unsigned char *)p + 0x10, 4u);
    if (y) memcpy(y, (const unsigned char *)p + 0x14, 4u);
    return 1;
}

/* ---- DataService Runtime Sync & Read Hook ---- */
typedef int  (*sim_ds_read_fn_t)(int dm_id, void *out);
typedef int  (*sim_ds_write_fn_t)(int dm_id, const void *in);
typedef void (*sim_set_bool_fn_t)(int val);
typedef void (*sim_ev_ctor_fn_t)(void *ev, unsigned long id, uint8_t dest, uint8_t flag);
typedef void (*sim_ev_add_param_fn_t)(void *ev, unsigned long key, void *prm);

static sim_ds_read_fn_t      sim_orig_ds_read      = NULL;
static sim_ds_write_fn_t     sim_fn_ds_write       = NULL;
static sim_set_bool_fn_t     sim_fn_set_af_status  = NULL;
static sim_set_bool_fn_t     sim_fn_set_mov_run    = NULL;
static sim_ev_ctor_fn_t      sim_fn_ev_ctor        = NULL;
static sim_ev_add_param_fn_t sim_fn_ev_add_param   = NULL;
static volatile uint32_t     sim_ds_dirty_mask     = 0u;

static int sim_hook_ds_read(int dm_id, void *out)
{
    int rc = sim_orig_ds_read ? sim_orig_ds_read(dm_id, out) : 0;
    if (out && (dm_id == 0 || dm_id == 1 || dm_id == 2 || dm_id == 4 || dm_id == 5)) {
        sim_cam_state_t st;
        sim_cam_snapshot(&st);
        size_t cap = (dm_id == 4) ? 64u : 32u;
        (void)sim_ds_fill_buf(dm_id, (unsigned char *)out, cap, &st);
    }
    return rc;
}

static void sim_model_bridge_on_cam_notify(uint32_t mask)
{
    __sync_or_and_fetch(&sim_ds_dirty_mask, mask);
    sim_wake_ui_repaint();
}

#if SIM_BRIDGE_IS_ZVE10
/* Mirror libObj.so:0x12e8f0..0x12e94c: DataService::write alone only memcpys;
 * broadcast Event(0x18000000 | dm_id, 4, 0) to DataService singleton so live HUD updates immediately. */
static void sim_broadcast_ds_event(int dm_id, int af_evt_kind)
{
    if (!object_base || !sim_fn_op_new || !sim_fn_ev_ctor) return;
    typedef void *(*fn_ds_inst_t)(void);
    typedef void  (*fn_ds_push_t)(void *, void *);
    void *ds = ((fn_ds_inst_t)(object_base + 0x12e735u))();
    if (!ds) return;
    fn_ds_push_t push_ev = (fn_ds_push_t)(object_base + 0x8a15adu);
    if (dm_id == 4 && af_evt_kind != 0 && sim_fn_ev_add_param && sim_fn_prm_num) {
        void *af_ev = sim_fn_op_new(0x10u);
        if (af_ev) {
            sim_fn_ev_ctor(af_ev, af_evt_kind > 0 ? 0x18000007ul : 0x18000006ul, 4u, 0u);
            void *prm = sim_fn_op_new(0x14u);
            if (prm) {
                sim_fn_prm_num(prm, 0);
                sim_fn_ev_add_param(af_ev, 0ul, prm);
            }
            push_ev(ds, af_ev);
        }
    }
    void *ev = sim_fn_op_new(0x10u);
    if (!ev) return;
    sim_fn_ev_ctor(ev, 0x18000000ul | (unsigned long)(dm_id & 0xFF), 4u, 0u);
    push_ev(ds, ev);
}

/* Standard GCC ARM32 libstdc++ std::set<uint32_t> (_Rb_tree) ABI layout,
 * verified against libObj.so:0x11329a & 0x6e76be (PrmSet::PrmSet deep-copies via _Rb_tree::operator=). */
typedef struct sim_rb_node_base {
    int color; /* 0 = red, 1 = black */
    struct sim_rb_node_base *parent;
    struct sim_rb_node_base *left;
    struct sim_rb_node_base *right;
} sim_rb_node_base_t;

typedef struct {
    sim_rb_node_base_t base;
    uint32_t value;
} sim_rb_node_u32_t;

typedef struct {
    uint32_t cmp_pad;
    sim_rb_node_base_t hdr;
    uint32_t count;
} sim_std_set_u32_t;

static void sim_push_model_info_set(uintptr_t mgr, int model_id, const sim_std_set_u32_t *s)
{
    void *ev = sim_fn_op_new(0x10u);
    if (!ev) return;
    unsigned long ev_id = 0x12000000ul | (((unsigned long)model_id & 0xFFFul) << 12) | 1ul;
    sim_fn_ev_ctor(ev, ev_id, 4u, 0u); /* dest=4 matches ModelBase::notifyInfoChanged (libObj.so:0x14ccae) */

    if (sim_fn_prm_num) {
        void *p_mid = sim_fn_op_new(0x14u);
        if (p_mid) {
            sim_fn_prm_num(p_mid, model_id);
            sim_fn_ev_add_param(ev, 0x07ul, p_mid);
        }
    }
    void *ps = sim_fn_op_new(0x28u);
    if (ps) {
        sim_fn_prm_set(ps, s);
        sim_fn_ev_add_param(ev, 0x19ul, ps);
    }
    typedef void (*fn_vm_push_t)(void *, void *);
    ((fn_vm_push_t)(object_base + 0x8a3b6du))((void *)mgr, ev);
}

/* Broadcast native Sony Model InfoChanged Event(0x12000000 | (model_id << 12) | 1, 2, 0)
 * with key 0x07 = PrmNumber(model_id) and key 0x19 = PrmSet (m_type = 7) to ViewManager::pushEvent
 * (libObj.so:0x158b44..0x158b78 WidgetSystem AttachInfoEvent dispatcher). */
static void sim_broadcast_model_info_event(int model_id, const uint32_t *info_ids, int n_ids)
{
    if (!object_base || !info_ids || n_ids <= 0) return;
    if (!sim_fn_op_new || !sim_fn_ev_ctor || !sim_fn_ev_add_param || !sim_fn_prm_set) return;
    uintptr_t mgr = *(uint32_t *)(object_base + SIM_GEN1_P_VIEW_MANAGER);
    if (!mgr || *(uint32_t *)mgr != 43u) return;

    if (sim_fn_rb_rebal && n_ids <= 32) {
        sim_std_set_u32_t s;
        sim_rb_node_u32_t nodes[32];
        int used = 0;
        s.cmp_pad = 0u;
        s.hdr.color = 0;
        s.hdr.parent = NULL;
        s.hdr.left = &s.hdr;
        s.hdr.right = &s.hdr;
        s.count = 0u;

        for (int i = 0; i < n_ids; ++i) {
            uint32_t v = info_ids[i];
            sim_rb_node_base_t *p = &s.hdr;
            sim_rb_node_base_t *x = s.hdr.parent;
            int insert_left = 1;
            int dup = 0;
            while (x) {
                p = x;
                uint32_t xv = ((const sim_rb_node_u32_t *)x)->value;
                if (v < xv) {
                    insert_left = 1;
                    x = x->left;
                } else if (v > xv) {
                    insert_left = 0;
                    x = x->right;
                } else {
                    dup = 1;
                    break;
                }
            }
            if (dup) continue;
            sim_rb_node_u32_t *n = &nodes[used++];
            memset(n, 0, sizeof *n);
            n->value = v;
            sim_fn_rb_rebal(insert_left, &n->base, p, &s.hdr);
            s.count++;
        }
        if (s.count > 0u) {
            sim_push_model_info_set(mgr, model_id, &s);
        }
        return;
    }

    /* Fallback if libstdc++ rebalance helper wasn't resolved: 1-node black root per info_id */
    for (int i = 0; i < n_ids; ++i) {
        sim_std_set_u32_t s;
        sim_rb_node_u32_t node;
        memset(&node, 0, sizeof node);
        node.base.color = 1; /* black */
        node.base.parent = &s.hdr;
        node.value = info_ids[i];
        s.cmp_pad = 0u;
        s.hdr.color = 0;
        s.hdr.parent = &node.base;
        s.hdr.left = &node.base;
        s.hdr.right = &node.base;
        s.count = 1u;
        sim_push_model_info_set(mgr, model_id, &s);
    }
}
#endif

static void sim_sync_expmode_backup_on_ui(int exp_mode, int shoot_mode)
{
    static int last_bk_exp = -1;
    uint8_t bval = sim_shoot_exp_to_bkup_val(shoot_mode, exp_mode);
    if ((int)bval == last_bk_exp) return;
    typedef int (*fn_bk_write_t)(int, const void *);
    static fn_bk_write_t fn_bk = NULL;
    static int bk_checked = 0;
    if (!bk_checked && (object_base || views_base)) {
        fn_bk = (fn_bk_write_t)sim_resolve_sym("_ZN21CmnViewModelIfWrapper11backupWriteEiPKv");
        if (!fn_bk) fn_bk = (fn_bk_write_t)sim_resolve_sym("_ZN13BackupManager10Bkup_WriteEiPKv");
        bk_checked = 1;
    }
    if (fn_bk) {
        uint8_t buf[4] = { bval, 0u, 0u, 0u };
        (void)fn_bk(0x010708bf, buf);
        int prev_exp = last_bk_exp;
        last_bk_exp = (int)bval;
#if SIM_BRIDGE_IS_ZVE10
        if (prev_exp < 0) {
            /* Mark firmware update notice dismissed (BackupManager key 0x01071d55 = 1,
             * viewUnified2.so:0x422524) so ViewRootSelector does not block boot with view 0xd1. */
            uint8_t dismiss_upd[4] = { 1u, 0u, 0u, 0u };
            (void)fn_bk(0x01071d55, dismiss_upd);
            /* Initialize subsystem-0x0002 movie-ready Backup keys (0x0002000b, 0x0002000c)
             * via libbackup.so Backup_write directly because BackupManager::Bkup_Write uses
             * caller_subsys=0x107 which backup.ko rejects for subsystem 0x0002. */
            typedef int (*fn_bk_subsys_write_t)(int, int, const void *);
            fn_bk_subsys_write_t fn_bk_raw = (fn_bk_subsys_write_t)sim_resolve_sym("Backup_write");
            if (!fn_bk_raw) {
                void *h_bk = dlopen("/usr/lib/libbackup.so", RTLD_NOLOAD | RTLD_LAZY);
                if (!h_bk) h_bk = dlopen("libbackup.so", RTLD_NOLOAD | RTLD_LAZY);
                if (h_bk) fn_bk_raw = (fn_bk_subsys_write_t)dlsym(h_bk, "Backup_write");
            }
            if (fn_bk_raw) {
                uint8_t one = 1u;
                int rb = fn_bk_raw(0x0002, 0x0002000b, &one);
                int rc = fn_bk_raw(0x0002, 0x0002000c, &one);
                sim_tline("SIM_BK_MOVIE_READY b=%d c=%d\n", rb, rc);
            } else {
                sim_tline("SIM_BK_MOVIE_READY missing=1\n");
            }
        }
        /* ViewStlrec caches its recView mode from ViewBase::getViewBootElement() at [stlrec+0x354].
         * When exposure mode changes after initial boot while Still view is open (and previous mode
         * was also Still), re-open ViewStlrec via native ViewBase::openView(0xc3, rv, 0)
         * so the HUD & dial map switch cleanly without hiding the OSD layout. */
        if (prev_exp >= 0 && prev_exp <= 0x05 && shoot_mode == SIM_CAM_SHOOT_STILL &&
            object_base && views_base) {
            uintptr_t mgr = *(const uint32_t *)(object_base + SIM_GEN1_P_VIEW_MANAGER);
            uintptr_t stlrec = 0;
            if (mgr && *(const uint32_t *)mgr == 43u) {
                const uint32_t *slots = (const uint32_t *)(uintptr_t)*(const uint32_t *)(mgr + 32u);
                for (unsigned i = 0; slots && i < 43u; ++i) {
                    if (slots[i * 4u + 1u] && slots[i * 4u + 2u] == SIM_GEN1_VIEW_SHOOT_ID) {
                        stlrec = slots[i * 4u + 1u];
                        break;
                    }
                }
            }
            if (stlrec && *(const uint32_t *)(stlrec + 4u) == 0u) {
                typedef void (*fn_vb_openview_t)(void *, int, int, int);
                static fn_vb_openview_t fn_vb_ov = NULL;
                static int vb_ov_checked = 0;
                if (!vb_ov_checked) {
                    fn_vb_ov = (fn_vb_openview_t)sim_resolve_sym("_ZN8ViewBase8openViewEiib");
                    vb_ov_checked = 1;
                }
                if (fn_vb_ov) {
                    uint32_t rv = sim_exp_mode_to_rec_view(exp_mode);
                    /* ViewStlrec UserGetReloadInfo (0x2963b8..0x296402): plain rv (no 0x20000000/0x40000000)
                     * selects full shooting HUD layout 0x0b (0x20000000=0x0e blank, 0x40000000=0x0d). */
                    fn_vb_ov((void *)stlrec, (int)SIM_GEN1_VIEW_SHOOT_ID, (int)rv, 0);
                    sim_wake_ui_repaint();
                }
            }
        }
#else
        (void)prev_exp; (void)shoot_mode;
#endif
    }
}

static volatile int sim_pb_info_dirty = 0;
static volatile int sim_pb_need_rescan = 0;
static volatile int sim_pb_just_closed = 0;
static volatile int sim_pb_paused_for_op = 0;
static volatile int sim_last_movie_mid = 0;
static volatile int sim_cleaning_active = 0;
static volatile int sim_cleaning_state = 1; /* 1=READY, 2=IN_EXEC, 3=COMP_OK */
static volatile uint64_t sim_cleaning_start_ms = 0ull;
static volatile int sim_format_prep_state = -1;  /* -1=NOT_DONE, 0=READY_OK */
static volatile int sim_format_state = -1;       /* -1=NOT_DONE, 0=COMP_OK, 1/2=ERR */
static volatile int sim_create_folder_prep = -1; /* -1=NOT_DONE, 0=READY_OK */
static volatile int sim_create_folder_state = -1;/* -1=NOT_DONE, 0=COMP_OK */
static volatile int sim_repair_state = 0;   /* 0=idle/OK */
static volatile int sim_active_folder_num = 100;

#define SIM_MODEL_BRIDGE_WATCHDOG_DEFINED 1

SIM_MAYBE_UNUSED static int sim_model_bridge_needs_watchdog(void)
{
#if SIM_BRIDGE_IS_ZVE10
    if (object_base && *(const volatile uint32_t *)(object_base + 0x1459758u) > 0u) return 1;
#endif
    if (__sync_fetch_and_add(&sim_pb_just_closed, 0) != 0) return 1;
    if (__sync_fetch_and_add(&sim_cleaning_active, 0) != 0) return 1;
    return 0;
}

static int sim_model_bridge_has_pending(void)
{
    if (__sync_fetch_and_add(&sim_ds_dirty_mask, 0u) != 0u) return 1;
    if (__sync_fetch_and_add(&sim_pb_info_dirty, 0) != 0) return 1;
    if (__sync_fetch_and_add(&sim_pb_need_rescan, 0) != 0) return 1;
    return 0;
}

#if SIM_BRIDGE_IS_ZVE10
/* Standalone stubbed models keep [self+0x81]==0, so ModelBase::setPrepared(1)
 * returns early before setting m_isPrepared ([self+0x64]) or posting
 * Event(0x11012007). Mark ready and re-run setPrepared(1) after notifyStartComp. */
static void sim_model_notify_start_prepared(void *obj)
{
    if (!obj || !object_base) return;
    ((void (*)(void *, int))(object_base + 0x14c855u))(obj, 1); /* notifyStartComp */
    if (((const unsigned char *)obj)[0x64u] == 0u) {
        ((unsigned char *)obj)[0x81u] = 1u;
        ((void (*)(void *, int))(object_base + 0x14c6a9u))(obj, 1); /* setPrepared(1) */
    }
}

/* Generic ModelManager tree-transition watchdog:
 * While ViewBase::requestModel() has pending tree completion ([object_base + 0x1459758] > 0),
 * unstall ALL ModelBase instances stuck in STARTING (0x30000) or STOPPING (0x70000) for >= 80ms
 * in ONE pass (no early break, no RT busy-spin wake loops). Driven by sim_transport_main poll(). */
static void sim_model_unstall_tick_on_ui(void)
{
    if (!object_base) return;
    static uint64_t stall_since[0x180];
    static uint32_t stall_st[0x180];
    static int any_tracked = 0;

    uint32_t ptree = *(const volatile uint32_t *)(object_base + 0x1459758u);
    if (ptree == 0u) {
        if (any_tracked) {
            memset(stall_st, 0, sizeof stall_st);
            any_tracked = 0;
        }
        return;
    }
    uintptr_t mgr = *(const uint32_t *)(object_base + SIM_GEN1_P_VIEW_MANAGER);
    if (!mgr || *(const uint32_t *)mgr != 43u) return;
    void *mm = *(void **)(mgr + 0x18u);
    if (!mm) return;

    typedef void *(*fn_find_m_t)(void *, int);
    fn_find_m_t fn_find = (fn_find_m_t)(object_base + 0x8a8793u);
    uint64_t now = sim_mono_ms();
    int unstalled = 0;
    int tracked_now = 0;

    for (int mid = 0; mid < 0x180; ++mid) {
        uint32_t *ent = (uint32_t *)fn_find(mm, mid);
        uint32_t mst = ent ? ent[2] : 0u;
        uintptr_t obj = ent ? ent[7] : 0u;
        if ((mst == 0x30000u || mst == 0x70000u) && obj >= 0x10000u) {
            tracked_now = 1;
            if (stall_st[mid] != mst) {
                stall_st[mid] = mst;
                stall_since[mid] = now;
            } else if (now >= stall_since[mid] && (now - stall_since[mid]) >= 80ull) {
                if (mst == 0x30000u) {
                    sim_model_notify_start_prepared((void *)obj);
                } else {
                    ((void (*)(void *))(object_base + 0x14c399u))((void *)obj);         /* notifyStopComp */
                }
                sim_tline("SIM_MODEL_UNSTALL mid=0x%x st=0x%x\n", mid, mst);
                stall_st[mid] = 0u;
                stall_since[mid] = 0ull;
                unstalled++;
            }
        } else if (stall_st[mid] != 0u) {
            stall_st[mid] = 0u;
            stall_since[mid] = 0ull;
        }
    }
    any_tracked = tracked_now;
    if (unstalled > 0) {
        sim_wake_ui_repaint();
    }
}
#endif

static void sim_model_bridge_tick_on_ui(void)
{
    if (__sync_lock_test_and_set(&sim_pb_need_rescan, 0)) {
        (void)sim_pb_rescan(&sim_pb_state, "/mnt/sd");
        __sync_lock_test_and_set(&sim_pb_info_dirty, 1);
    }
#if SIM_BRIDGE_IS_ZVE10
    sim_model_unstall_tick_on_ui();
    if (__sync_fetch_and_add(&sim_cleaning_active, 0) != 0) {
        uint64_t now_cl = sim_mono_ms();
        uint64_t t0_cl = sim_cleaning_start_ms;
        if (now_cl >= t0_cl && (now_cl - t0_cl) >= 1000ull) {
            __sync_lock_test_and_set(&sim_cleaning_active, 0);
            __sync_lock_test_and_set(&sim_cleaning_state, 3); /* COMP_OK */
            sim_cam_state_t snap;
            pthread_mutex_lock(&sim_cam_mtx);
            sim_cam_state.cleaning_state = 3;
            snap = sim_cam_state;
            pthread_mutex_unlock(&sim_cam_mtx);
            sim_tline(SIM_WIRE_FMT_CAM_EV_CLEANING, "done");
            sim_cam_emit_state_snapshot(&snap);
            static const uint32_t cl_infos[] = { 0x01u };
            sim_broadcast_model_info_event(0xcc, cl_infos, 1);
            sim_wake_ui_repaint();
        }
    }
    if (__sync_lock_test_and_set(&sim_pb_info_dirty, 0)) {
        static const uint32_t pb_scroll_infos[] = {
            0xd01u, 0xd02u, 0xd03u, 0xd04u, 0xd06u, 0xd07u, 0xd09u, 0xd0cu,
            0xd11u, 0xd1bu, 0xd20u, 0xd22u, 0xd2bu, 0xd2cu, 0xd2fu, 0xd30u, 0xd31u
        };
        static const uint32_t pb_browser_infos[] = { 0x01u, 0x02u, 0x03u, 0x04u, 0x06u };
        sim_broadcast_model_info_event(0xe9, pb_scroll_infos, (int)(sizeof pb_scroll_infos / sizeof pb_scroll_infos[0]));
        sim_broadcast_model_info_event(0x10, pb_browser_infos, (int)(sizeof pb_browser_infos / sizeof pb_browser_infos[0]));
    }
    static int prev_has_pb = 0;
    static uint32_t prev_ptree_pb = 0u;
    static uint64_t pb_close_wait_ms = 0ull;
    static const uint32_t still_lv_infos[] = { 0x5cu };
    if (object_base && views_base) {
        uint32_t ptree_pb = *(const volatile uint32_t *)(object_base + 0x1459758u);
        int pb_closing = __sync_fetch_and_add(&sim_pb_just_closed, 0);
        int pb_active = sim_pb_state.active;
        /* Gate the 43-slot ViewManager scan on active PB / ptree / PB-close transition. */
        if (ptree_pb != 0u || prev_ptree_pb != 0u || pb_closing != 0 || prev_has_pb != 0 || pb_active != 0) {
            uintptr_t mgr = *(const uint32_t *)(object_base + SIM_GEN1_P_VIEW_MANAGER);
            uintptr_t stlrec = 0;
            uintptr_t movrec = 0;
            int cur_has_pb = 0;
            if (mgr && *(const uint32_t *)mgr == 43u) {
                const uint32_t *slots = (const uint32_t *)(uintptr_t)*(const uint32_t *)(mgr + 32u);
                for (unsigned i = 0; slots && i < 43u; ++i) {
                    if (!slots[i * 4u + 1u]) continue;
                    uint32_t vid = slots[i * 4u + 2u];
                    if (vid == SIM_GEN1_VIEW_SHOOT_ID) stlrec = slots[i * 4u + 1u];
                    if (vid == SIM_GEN1_VIEW_MOVIE_ID) movrec = slots[i * 4u + 1u];
                    if (vid == 0xbdu) cur_has_pb = 1;
                }
            }
            int lv_ready_sent = 0;
            if (prev_has_pb && !cur_has_pb) {
                __sync_lock_test_and_set(&sim_pb_just_closed, 1);
                pb_closing = 1;
            }
            if (pb_closing) {
                uint64_t now_pb = sim_mono_ms();
                if (pb_close_wait_ms == 0ull) pb_close_wait_ms = now_pb;
                if (!cur_has_pb) {
                    if (stlrec && *(const uint32_t *)(stlrec + 4u) == 0u && ptree_pb == 0u) {
                        __sync_lock_test_and_set(&sim_pb_just_closed, 0);
                        pb_close_wait_ms = 0ull;
                        typedef void (*fn_osd_disp_t)(void);
                        static fn_osd_disp_t fn_osd = NULL;
                        if (!fn_osd) {
                            fn_osd = (fn_osd_disp_t)sim_resolve_sym("_ZN29CmnViewModelWrpDisplayOsdArea14osdAreaDisplayEv");
                            if (!fn_osd) fn_osd = (fn_osd_disp_t)(views_base + 0x47ec09u);
                        }
                        if (fn_osd) fn_osd();
                        sim_broadcast_model_info_event(0x0f, still_lv_infos, 1);
                        lv_ready_sent = 1;
                        __sync_or_and_fetch(&sim_ds_dirty_mask, SIM_CAM_NOTIFY_ALL);
                        sim_wake_ui_repaint();
                    } else if (movrec && *(const uint32_t *)(movrec + 4u) == 4u && ptree_pb == 0u) {
                        __sync_lock_test_and_set(&sim_pb_just_closed, 0);
                        pb_close_wait_ms = 0ull;
                        typedef void (*fn_osd_disp_t)(void);
                        static fn_osd_disp_t fn_osd = NULL;
                        if (!fn_osd) {
                            fn_osd = (fn_osd_disp_t)sim_resolve_sym("_ZN29CmnViewModelWrpDisplayOsdArea14osdAreaDisplayEv");
                            if (!fn_osd) fn_osd = (fn_osd_disp_t)(views_base + 0x47ec09u);
                        }
                        if (fn_osd) fn_osd();
                        __sync_or_and_fetch(&sim_ds_dirty_mask, SIM_CAM_NOTIFY_ALL);
                        sim_wake_ui_repaint();
                    } else if (now_pb > pb_close_wait_ms && (now_pb - pb_close_wait_ms) >= 3000ull) {
                        __sync_lock_test_and_set(&sim_pb_just_closed, 0);
                        pb_close_wait_ms = 0ull;
                    }
                } else if (now_pb > pb_close_wait_ms && (now_pb - pb_close_wait_ms) >= 3000ull) {
                    __sync_lock_test_and_set(&sim_pb_just_closed, 0);
                    pb_close_wait_ms = 0ull;
                }
            }
            /* Restore ViewStlrec [stlrec+0x265]=1 on any ModelTree completion (e.g. Movie/S&Q -> Still). */
            if (!lv_ready_sent && prev_ptree_pb != 0u && ptree_pb == 0u &&
                stlrec && *(const uint32_t *)(stlrec + 4u) == 0u) {
                sim_broadcast_model_info_event(0x0f, still_lv_infos, 1);
                sim_wake_ui_repaint();
            }
            prev_has_pb = cur_has_pb;
            prev_ptree_pb = ptree_pb;
        }
    }
#endif
    uint32_t mask = __sync_lock_test_and_set(&sim_ds_dirty_mask, 0u);
    if (!mask) return;
    sim_cam_state_t st;
    sim_cam_snapshot(&st);

    if (mask & SIM_CAM_NOTIFY_EXPOSURE) {
        sim_sync_expmode_backup_on_ui(st.exp_mode, st.shoot_mode);
    }

    if (sim_fn_ds_write) {
        unsigned char buf[64];
        if (mask & SIM_CAM_NOTIFY_EXPOSURE) {
            if (sim_ds_fill_buf(0, buf, sizeof buf, &st) > 0) {
                (void)sim_fn_ds_write(0, buf);
#if SIM_BRIDGE_IS_ZVE10
                sim_broadcast_ds_event(0, 0);
#endif
            }
            if (sim_ds_fill_buf(1, buf, sizeof buf, &st) > 0) {
                (void)sim_fn_ds_write(1, buf);
#if SIM_BRIDGE_IS_ZVE10
                sim_broadcast_ds_event(1, 0);
#endif
            }
            if (sim_ds_fill_buf(2, buf, sizeof buf, &st) > 0) {
                (void)sim_fn_ds_write(2, buf);
#if SIM_BRIDGE_IS_ZVE10
                sim_broadcast_ds_event(2, 0);
#endif
            }
            if (sim_ds_fill_buf(5, buf, sizeof buf, &st) > 0) {
                (void)sim_fn_ds_write(5, buf);
#if SIM_BRIDGE_IS_ZVE10
                sim_broadcast_ds_event(5, 0);
#endif
            }
        }
        if (mask & (SIM_CAM_NOTIFY_AF | SIM_CAM_NOTIFY_ZOOM)) {
            if (sim_ds_fill_buf(4, buf, sizeof buf, &st) > 0) {
                (void)sim_fn_ds_write(4, buf);
#if SIM_BRIDGE_IS_ZVE10
                int af_ev = (mask & SIM_CAM_NOTIFY_AF) ? (st.af_locked ? 1 : -1) : 0;
                sim_broadcast_ds_event(4, af_ev);
#endif
            }
        }
    }
    if ((mask & SIM_CAM_NOTIFY_AF) && sim_fn_set_af_status) {
        sim_fn_set_af_status(st.af_locked ? 1 : 0);
    }
    if ((mask & SIM_CAM_NOTIFY_MOVIE_REC) && sim_fn_set_mov_run) {
        sim_fn_set_mov_run(sim_movie_rec ? 1 : 0);
    }

#if SIM_BRIDGE_IS_ZVE10
    if ((mask & SIM_CAM_NOTIFY_MOVIE_REC) && mask != SIM_CAM_NOTIFY_ALL) {
        static const uint32_t mov_infos[] = { 0x01u, 0x04u, 0x2bu };
        static const uint32_t inh_infos[] = { 0x01u, 0x02u };
        sim_broadcast_model_info_event(0xd4, mov_infos, (int)(sizeof mov_infos / sizeof mov_infos[0]));
        int lmid = __sync_fetch_and_add(&sim_last_movie_mid, 0);
        if (lmid && lmid != 0xd4) {
            sim_broadcast_model_info_event(lmid, mov_infos, (int)(sizeof mov_infos / sizeof mov_infos[0]));
        }
        sim_broadcast_model_info_event(0x96, inh_infos, (int)(sizeof inh_infos / sizeof inh_infos[0]));
    }
    if (mask & SIM_CAM_NOTIFY_EXPOSURE) {
        static const uint32_t exp_infos[] = {
            0x0fu, 0x34u, 0x35u, 0x33u, 0x48u, 0x13u,
            0x28u, 0x2au, 0x4au, 0x2bu, 0x53u, 0x106u, 0x71u
        };
        static const uint32_t stl_exp_infos[] = { 0x53u };
        sim_broadcast_model_info_event(0x0b, exp_infos, (int)(sizeof exp_infos / sizeof exp_infos[0]));
        sim_broadcast_model_info_event(0x0f, stl_exp_infos, 1);
    }
    if (mask & SIM_CAM_NOTIFY_AF) {
        static const uint32_t af_infos[] = { 0x0eu, 0x18u, 0x79u, 0xdau };
        sim_broadcast_model_info_event(0x0b, af_infos, (int)(sizeof af_infos / sizeof af_infos[0]));
    }
    if (mask & SIM_CAM_NOTIFY_ZOOM) {
        static const uint32_t zoom_infos[] = { 0x07u, 0x8fu, 0x94u, 0x6au };
        sim_broadcast_model_info_event(0x0b, zoom_infos, (int)(sizeof zoom_infos / sizeof zoom_infos[0]));
    }
    if (mask == SIM_CAM_NOTIFY_ALL) {
        static const uint32_t pwr_infos[] = { 0x01u, 0x02u, 0x05u, 0x06u, 0x07u };
        sim_broadcast_model_info_event(0x01, pwr_infos, (int)(sizeof pwr_infos / sizeof pwr_infos[0]));
    }
    if (mask & SIM_CAM_NOTIFY_MOVIE_REC) {
        static const uint32_t rec_infos[] = { 0x01u };
        sim_broadcast_model_info_event(0xd4, rec_infos, 1);
    }
#endif
}

static int sim_model_bridge_sd_rescan(void)
{
    int cnt = sim_pb_rescan(&sim_pb_state, "/mnt/sd");
    sim_wake_ui_repaint();
    return cnt;
}

/* ---- Declarative ModelManager Get Handlers ---- */
typedef int (*sim_model_get_fn_t)(int model_id, int info_id, void *out_pl, const void *in_pl);
typedef int (*sim_model_exec_fn_t)(int model_id, uint32_t exec_id, const void *params_pl);

typedef struct {
    int model_id;
    int info_id; /* -1 = wildcard for model_id */
    sim_model_get_fn_t fn;
} sim_model_get_entry_t;

typedef struct {
    int model_id;
    uint32_t exec_id;
    sim_model_exec_fn_t fn;
} sim_model_exec_entry_t;

#endif /* SIM_MODEL_RUNTIME_H */
