/* Gen1 Astra Playback / Browser / Delete / Protect / Rotate / Zoom ModelManager handlers. */
#ifndef SIM_MODEL_PLAYBACK_H
#define SIM_MODEL_PLAYBACK_H

static void sim_pb_ensure_scanned(void)
{
    pthread_mutex_lock(&sim_pb_mtx);
    int need = !sim_pb_state.scanned;
    pthread_mutex_unlock(&sim_pb_mtx);
    if (need) {
        pthread_mutex_lock(&sim_pb_mtx);
        if (!sim_pb_state.scanned) (void)sim_pb_scan_dir(&sim_pb_state, "/mnt/sd");
        pthread_mutex_unlock(&sim_pb_mtx);
    }
}

static int sim_get_model_browser(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    sim_pb_ensure_scanned();
    pthread_mutex_lock(&sim_pb_mtx);
    int cnt = sim_pb_state.count;
    int idx = sim_pb_state.index;
    pthread_mutex_unlock(&sim_pb_mtx);

    switch (info_id) {
    case 0x00:
        /* CmnViewPbContGroup::getDisplayTypeOfSinglePb (0x6e2132): key 0x103 == 0 selects
         * standard Still Photo single-image display (not continuous/movie group). */
        sim_pl_add_num(out, 0x103u, 0);
        return 1;
    case 0x01:
        /* ViewSinglePb 0x24d542: key 0x400 must be 1 or 2 (ModelBrowser initialized/ready). */
        sim_pl_add_num(out, 0x100u, 0);
        sim_pl_add_num(out, 0x101u, cnt);
        sim_pl_add_num(out, 0x102u, idx);
        sim_pl_add_num(out, 0x103u, 1);
        sim_pl_add_num(out, 0x400u, 1);
        sim_pl_add_num(out, 0x12000001u, 1);
        return 1;
    case 0x02:
        /* ViewSinglePb 0x24d542: key 0x401 must be 0 (ModelBrowser idle / not busy). */
        sim_pl_add_num(out, 0x401u, 0);
        sim_pl_add_num(out, 0x12000001u, 1);
        return 1;
    case 0x06:
    case 0x07:
        /* ViewSinglePb 0x24c458 / 0x24d7ca: key 0x403 == 0 (has images) vs 1 (empty/no image). */
        sim_pl_add_num(out, 0x100u, 0);
        sim_pl_add_num(out, 0x101u, cnt);
        sim_pl_add_num(out, 0x102u, idx);
        sim_pl_add_num(out, 0x103u, 1);
        sim_pl_add_num(out, 0x402u, cnt > 0 ? 1 : 0);
        sim_pl_add_num(out, 0x403u, cnt > 0 ? 0 : 1);
        sim_pl_add_num(out, 0x12000001u, 1);
        return 1;
    case 0x03:
        sim_pl_add_num(out, 0x402u, cnt > 0 ? 1 : 0);
        return 1;
    case 0x04:
        sim_pl_add_num(out, 0x401u, cnt > 0 ? 1 : 0);
        return 1;
    case 0x05:
        sim_pl_add_num(out, 0x100u, 0);
        sim_pl_add_num(out, 0x12000001u, 1);
        return 1;
    case 0x08:
        sim_pl_add_num(out, 0x10cu, 0);
        return 1;
    case 0x09:
        sim_pl_add_num(out, 0x405u, cnt);
        return 1;
    default:
        return 0;
    }
}

static int sim_get_model_scroll_pb(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    sim_pb_ensure_scanned();
    pthread_mutex_lock(&sim_pb_mtx);
    int cnt = sim_pb_state.count;
    int idx = sim_pb_state.index;
    uint16_t fnum = (cnt > 0 && idx < cnt) ? sim_pb_state.photos[idx].folder_num : 100u;
    uint16_t pnum = (cnt > 0 && idx < cnt) ? sim_pb_state.photos[idx].file_num : 1u;
    uint32_t mtime = (cnt > 0 && idx < cnt) ? sim_pb_state.photos[idx].mtime : 0u;
    uint8_t prot = (cnt > 0 && idx < cnt) ? sim_pb_state.photos[idx].protected_flag : 0u;
    uint8_t rating = (cnt > 0 && idx < cnt) ? sim_pb_state.photos[idx].rating : 0u;
    uint8_t orient = (cnt > 0 && idx < cnt) ? sim_pb_state.photos[idx].orientation : 0u;
    uint8_t dpof = (cnt > 0 && idx < cnt) ? sim_pb_state.photos[idx].dpof_copies : 0u;
    pthread_mutex_unlock(&sim_pb_mtx);

    switch (info_id) {
    case 0xd01:
        /* ViewSinglePb 0x24e022 / 0x2502f0 tables (t1@0x8ddb5a, t2@0x8ddb6e, play@0x8ddb82):
         * 0..4 & 0x12..0x13 = Movie (AVCHD/MP4/XAVC); 5..15 = Still Photo (5=JPEG); 16 = no image. */
        sim_pl_add_num(out, 0x11fffe25u, cnt > 0 ? 5 : 16);
        sim_pl_add_num(out, 0xd01u, cnt > 0 ? 1 : 0);
        return 1;
    case 0xd02: {
        char ff[24];
        snprintf(ff, sizeof ff, "%03u-%04u", (unsigned)fnum, (unsigned)pnum);
        sim_pl_add_str(out, 0x11fffe26u, cnt > 0 ? ff : "");
        return 1;
    }
    case 0xd03: {
        char fn[24];
        snprintf(fn, sizeof fn, "DSC%04u", (unsigned)pnum);
        sim_pl_add_str(out, 0x11fffe27u, cnt > 0 ? fn : "");
        return 1;
    }
    case 0xd04: {
        time_t mt = mtime ? (time_t)mtime : (time_t)1767052800;
        struct tm tmv;
        memset(&tmv, 0, sizeof tmv);
        localtime_r(&mt, &tmv);
        sim_pl_add_bool(out, 0x11fffe57u, cnt > 0 ? 1u : 0u);
        sim_pl_add_num(out, 0x11fffe28u, tmv.tm_year + 1900);
        sim_pl_add_num(out, 0x11fffe29u, tmv.tm_mon + 1);
        sim_pl_add_num(out, 0x11fffe2au, tmv.tm_mday);
        sim_pl_add_num(out, 0x11fffe2bu, tmv.tm_hour);
        sim_pl_add_num(out, 0x11fffe2cu, tmv.tm_min);
        sim_pl_add_num(out, 0x11fffe2du, tmv.tm_sec);
        return 1;
    }
    case 0xd06: /* Rating & capability */
        sim_pl_add_num(out, 0x11fffe2eu, (int32_t)rating);
        sim_pl_add_num(out, 0x11fffe2fu, cnt > 0 ? 1 : 0);
        return 1;
    case 0xd07: /* Protect flag */
        sim_pl_add_num(out, 0x11fffe30u, (int32_t)prot);
        return 1;
    case 0xd09: /* DPOF copies */
        sim_pl_add_num(out, 0x11fffe32u, (int32_t)dpof);
        return 1;
    case 0xd0c: /* Orientation (0..3) */
        sim_pl_add_num(out, 0x11fffe3au, (int32_t)orient);
        return 1;
    case 0xd13: /* Zoomable */
        sim_pl_add_num(out, 0x11fffe3bu, cnt > 0 ? 1 : 0);
        return 1;
    case 0xd1d: /* Media type for PhotoCapture (0 = JPEG still, not 4K movie) */
        sim_pl_add_num(out, 0x11fffe48u, 0);
        return 1;
    case 0xd2b: /* Active content PrmCntInfoList (queried by Delete/Protect/Rotate/DPOF/Send) */
        if (cnt > 0) {
            sim_pl_add_cntinfolist(out, 0x11ffff03u, 0u, (uint32_t)idx);
        }
        return 1;
    case 0xd2c: /* Active content valid (2 = paused for delete/op, viewUnified5.so:0x86a3c) */
        sim_pl_add_num(out, 0x11fffe45u,
                       __sync_fetch_and_add(&sim_pb_paused_for_op, 0) ? 2 : (cnt > 0 ? 1 : 0));
        return 1;
    case 0xd31: /* Rating (ViewSinglePb/ViewContPbGroup/ViewRating: 0x11fffe5c is PrmBool) */
        sim_pl_add_bool(out, 0x11fffe5cu, 0u);
        sim_pl_add_num(out, 0x101u, cnt > 0 ? 1 : 0);
        return 1;
    case 0xd39: /* Extra playback status (0 = normal still) */
        sim_pl_add_num(out, 0x11fffe72u, 0);
        return 1;
    case 0xd11:
    case 0xd1b:
    case 0xd20:
    case 0xd21:
    case 0xd22:
    case 0xd2f:
    case 0xd30:
        sim_pl_add_num(out, 0x100u, 0);
        sim_pl_add_num(out, 0x101u, cnt > 0 ? 1 : 0);
        sim_pl_add_num(out, 0x102u, 0);
        sim_pl_add_num(out, 0x103u, cnt);
        sim_pl_add_num(out, 0x104u, idx);
        sim_pl_add_num(out, 0x105u, (int32_t)fnum);
        sim_pl_add_num(out, 0x106u, (int32_t)pnum);
        sim_pl_add_num(out, 0xd01u, cnt > 0 ? 1 : 0);
        sim_pl_add_bool(out, 0x107u, cnt > 0 ? 1u : 0u);
        if (info_id == 0xd1b) {
            /* ViewSinglePb 0x2539dc: still photo counter ("1/2", folder/file) */
            sim_pl_add_num(out, 0x11fffe2bu, cnt > 0 ? (idx + 1) : 0);
            sim_pl_add_num(out, 0x11fffe2cu, cnt);
            sim_pl_add_num(out, 0x11fffe2du, (int32_t)pnum);
            sim_pl_add_num(out, 0x11fffe47u, (int32_t)fnum);
        }
        if (info_id == 0xd11) {
            /* ViewSinglePb 0x24dddc: PrmNumber(0x11fffe4b) != -2 (still photo, not movie). */
            sim_pl_add_num(out, 0x11fffe4bu, 0);
        }
        if (info_id == 0xd20 || info_id == 0xd21) {
            /* ViewSinglePb 0x24ada8 / 0x24de3c: PrmBool(0x11fffe4a) == 0 (not busy / not movie). */
            sim_pl_add_bool(out, 0x11fffe4au, 0u);
        }
        if (info_id == 0xd22) {
            /* ViewSinglePb 0x24bab0: PrmBool(0x11fffe4c) == 0 (no decode/media error). */
            sim_pl_add_bool(out, 0x11fffe4cu, 0u);
        }
        if (info_id == 0xd2f) {
            /* ViewSinglePb WaitForComp callback 0x24586c: PrmNumber(0x11fffe5a) == 0 (scroll init done). */
            sim_pl_add_num(out, 0x11fffe5au, 0);
        }
        if (info_id == 0xd30) {
            /* ViewSinglePb WaitForComp callback 0x24586c: PrmNumber(0x11fffe5b) == 0 (scroll ready). */
            sim_pl_add_num(out, 0x11fffe5bu, 0);
        }
        return 1;
    default:
        return 0;
    }
}

static int sim_get_model_single_pb(int model_id, int info_id, void *out, const void *in)
{
    if (info_id >= 0xd00) return sim_get_model_scroll_pb(model_id, info_id, out, in);
    if (info_id < 0x03 || info_id > 0x05) return 0;
    sim_pb_ensure_scanned();
    pthread_mutex_lock(&sim_pb_mtx);
    int cnt = sim_pb_state.count;
    int idx = sim_pb_state.index;
    pthread_mutex_unlock(&sim_pb_mtx);
    sim_pl_add_num(out, 0x103u, cnt);
    sim_pl_add_num(out, 0x104u, idx);
    sim_pl_add_num(out, 0x106u, 0);
    sim_pl_add_num(out, 0x107u, cnt > 0 ? 1 : 0);
    return 1;
}

static int sim_get_model_voicetag(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id != 1 && info_id != 2) return 0;
    sim_pl_add_num(out, 0x100u, 0);
    sim_pl_add_num(out, 0x101u, 0);
    return 1;
}

static int sim_get_model_histogram(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id != 0x03) return 0;
    sim_pl_add_num(out, 0x100u, 1);
    sim_pl_add_num(out, 0x101u, 1);
    return 1;
}

/* ---- Tab 4 Playback Get Handlers ---- */

static int sim_get_model_delete(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    sim_pb_ensure_scanned();
    pthread_mutex_lock(&sim_pb_mtx);
    int cnt = sim_pb_state.count;
    pthread_mutex_unlock(&sim_pb_mtx);
    switch (info_id) {
    case 0x7fffffff: sim_pl_add_bool(out, 0u, 1u); return 1;
    case 0x02:
        sim_pl_add_num(out, 0x12016009u, cnt);
        sim_pl_add_num(out, 0x1201600au, 0);
        return 1;
    case 0x03:
        sim_pl_add_num(out, 0x1201600bu, 0);
        return 1;
    case 0x05:
        sim_pl_add_bool(out, 0x1201600eu, cnt > 0 ? 1u : 0u);
        sim_pl_add_num(out, 0x12016014u, cnt);
        return 1;
    case 0x06:
        /* ViewDeleteThis4Single Cond 4 (viewUnified5.so:0x86a6c): 1 = target list ready. */
        sim_pl_add_bool(out, 0x1201600fu, 1u);
        return 1;
    case 0x07:
        sim_pl_add_bool(out, 0x12016010u, 0u);
        return 1;
    default: return 0;
    }
}

static int sim_get_model_protect(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    sim_pb_ensure_scanned();
    pthread_mutex_lock(&sim_pb_mtx);
    int cnt = sim_pb_state.count;
    pthread_mutex_unlock(&sim_pb_mtx);
    switch (info_id) {
    case 0x02:
        sim_pl_add_num(out, 0x12037009u, cnt);
        sim_pl_add_num(out, 0x1203700au, 0);
        return 1;
    case 0x05:
        sim_pl_add_bool(out, 0x1203700eu, cnt > 0 ? 1u : 0u);
        sim_pl_add_num(out, 0x12037015u, cnt);
        return 1;
    case 0x07:
        sim_pl_add_bool(out, 0x12037012u, 0u);
        return 1;
    default: return 0;
    }
}

static int sim_get_model_index_pb(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    sim_pb_ensure_scanned();
    pthread_mutex_lock(&sim_pb_mtx);
    int cnt = sim_pb_state.count;
    int idx = sim_pb_state.index;
    pthread_mutex_unlock(&sim_pb_mtx);
    switch (info_id) {
    case 0x02: sim_pl_add_num(out, 0x10au, 0); return 1;
    case 0x05: sim_pl_add_num(out, 0x11fffd22u, cnt); return 1;
    case 0x06:
        if (cnt > 0) sim_pl_add_cntinfolist(out, 0x107u, 0u, (uint32_t)idx);
        return 1;
    case 0x0b: case 0x0e: case 0x12:
        sim_pl_add_num(out, 0x11fffd03u, idx);
        sim_pl_add_bool(out, 0x128u, 0u);
        return 1;
    case 0x11: sim_pl_add_num(out, 0x11fffd06u, cnt); return 1;
    default: return 0;
    }
}

static int sim_get_model_rotate(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    sim_pb_ensure_scanned();
    pthread_mutex_lock(&sim_pb_mtx);
    int cnt = sim_pb_state.count;
    int idx = sim_pb_state.index;
    uint8_t rot = (cnt > 0 && idx < cnt) ? sim_pb_state.photos[idx].orientation : 0u;
    pthread_mutex_unlock(&sim_pb_mtx);
    if (info_id == 0x04 || info_id == 0x05) {
        sim_pl_add_num(out, 0x10bu, (int32_t)rot);
        return 1;
    }
    if (info_id == 0x06) {
        sim_pl_add_num(out, 0x10du, 0);
        return 1;
    }
    return 0;
}

static int sim_get_model_pb_zoom(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    switch (info_id) {
    case 0x01: sim_pl_add_num(out, 0x10au, 100); return 1;
    case 0x02: sim_pl_add_num(out, 0x103u, 100); return 1;
    case 0x03:
        sim_pl_add_num(out, 0x103u, 100);
        sim_pl_add_num(out, 0x10bu, 640);
        sim_pl_add_num(out, 0x10cu, 480);
        sim_pl_add_num(out, 0x10du, 0);
        sim_pl_add_num(out, 0x10eu, 0);
        sim_pl_add_num(out, 0x10fu, 640);
        sim_pl_add_num(out, 0x110u, 480);
        sim_pl_add_num(out, 0x111u, 0);
        return 1;
    case 0x04: sim_pl_add_num(out, 0x112u, 0); return 1;
    default: return 0;
    }
}

static int sim_get_model_dpof(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    sim_pb_ensure_scanned();
    pthread_mutex_lock(&sim_pb_mtx);
    int cnt = sim_pb_state.count;
    int idx = sim_pb_state.index;
    uint8_t dpof = (cnt > 0 && idx < cnt) ? sim_pb_state.photos[idx].dpof_copies : 0u;
    pthread_mutex_unlock(&sim_pb_mtx);
    switch (info_id) {
    case 0x01:
        sim_pl_add_bool(out, 0x10cu, cnt > 0 ? 1u : 0u);
        sim_pl_add_num(out, 0x112u, cnt);
        return 1;
    case 0x03: sim_pl_add_num(out, 0x108u, (int32_t)dpof); return 1;
    case 0x04: sim_pl_add_bool(out, 0x10fu, 0u); return 1;
    case 0x06: sim_pl_add_num(out, 0x10au, (int32_t)dpof); return 1;
    default: return 0;
    }
}

static int sim_get_model_pb_cap(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id == 0x02) {
        /* Photo Capture from 4K movie unavailable for still JPEG; avoids IssueCommandSync. */
        sim_pl_add_num(out, 0x101u, 0);
        sim_pl_add_bool(out, 0x102u, 0u);
        return 1;
    }
    return 0;
}

static int sim_get_model_slideshow(int model_id, int info_id, void *out, const void *in)
{
    if (info_id == 0x01) { sim_pl_add_num(out, 0x102u, 0); return 1; }
    if (info_id == 0x02) { sim_pl_add_bool(out, 0x103u, 0u); return 1; }
    if (info_id >= 0xd00) return sim_get_model_scroll_pb(model_id, info_id, out, in);
    return 0;
}

static int sim_get_model_pb_aux(int model_id, int info_id, void *out, const void *in)
{
    if (info_id >= 0xd00) return sim_get_model_scroll_pb(model_id, info_id, out, in);
    return 0;
}

static int sim_exec_pb_delete(int model_id, uint32_t exec_id, const void *pl)
{
    /* ViewDeleteThis4Single (viewUnified5.so:0x87d10): 0x02/0x03 setup target list,
     * 0x05 executes delete, 0x0e confirms when 0x12016017 != 0 (0 = cancel). */
    if (exec_id == 0x02u || exec_id == 0x03u) {
#if SIM_BRIDGE_IS_ZVE10
        static const uint32_t del_prep_infos[] = { 0x02u, 0x05u, 0x06u };
        sim_broadcast_model_info_event(model_id, del_prep_infos, 3);
#else
        (void)model_id;
#endif
        sim_wake_ui_repaint();
        return 1;
    }
    int32_t del_flag = 0;
    int do_unlink = (exec_id == 0x05u) ||
                    (exec_id == 0x0eu && sim_pl_get_num(pl, 0x12016017u, &del_flag) && del_flag != 0);
    if (!do_unlink) {
        __sync_lock_test_and_set(&sim_pb_paused_for_op, 0);
        sim_wake_ui_repaint();
        return 1;
    }
    char rel[96];
    rel[0] = '\0';
    int prot = 0;
    pthread_mutex_lock(&sim_pb_mtx);
    if (sim_pb_state.count > 0 && sim_pb_state.index >= 0 && sim_pb_state.index < sim_pb_state.count) {
        prot = sim_pb_state.photos[sim_pb_state.index].protected_flag;
        if (!prot) {
            snprintf(rel, sizeof rel, "%s", sim_pb_state.photos[sim_pb_state.index].rel_path);
        }
    }
    pthread_mutex_unlock(&sim_pb_mtx);
    int did_unlink = 0;
    if (rel[0]) {
        char full[256];
        snprintf(full, sizeof full, "/mnt/sd/%s", rel);
        (void)chmod(full, 0644);
        if (unlink(full) == 0) {
            sim_tline(SIM_WIRE_FMT_SD_EVENT, rel);
            (void)sim_pb_rescan(&sim_pb_state, "/mnt/sd");
            __sync_lock_test_and_set(&sim_pb_info_dirty, 1);
            did_unlink = 1;
        }
    }
    __sync_lock_test_and_set(&sim_pb_paused_for_op, 0);
#if SIM_BRIDGE_IS_ZVE10
    static const uint32_t del_infos[] = { 0x02u, 0x03u, 0x05u, 0x06u };
    sim_broadcast_model_info_event(model_id, del_infos, 4);
    if (did_unlink) {
        static const uint32_t pb_del_infos[] = { 0xd01u, 0xd1bu, 0xd2cu };
        sim_broadcast_model_info_event(0xe9, pb_del_infos, 3);
    }
#else
    (void)model_id;
    (void)did_unlink;
#endif
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_pb_protect(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)pl;
    /* Only toggle protect bit on explicit set/toggle execs (0x02/0x03/0x04); skip cleanup 0x0c. */
    if (exec_id != 0x02u && exec_id != 0x03u && exec_id != 0x04u) {
        sim_wake_ui_repaint();
        return 1;
    }
    char full[256];
    full[0] = '\0';
    uint8_t next_prot = 0u;
    pthread_mutex_lock(&sim_pb_mtx);
    if (sim_pb_state.count > 0 && sim_pb_state.index >= 0 && sim_pb_state.index < sim_pb_state.count) {
        sim_pb_photo_t *p = &sim_pb_state.photos[sim_pb_state.index];
        p->protected_flag = p->protected_flag ? 0u : 1u;
        next_prot = p->protected_flag;
        snprintf(full, sizeof full, "/mnt/sd/%s", p->rel_path);
    }
    pthread_mutex_unlock(&sim_pb_mtx);
    if (full[0]) {
        (void)chmod(full, next_prot ? 0444 : 0644);
    }
#if SIM_BRIDGE_IS_ZVE10
    static const uint32_t pr_infos[] = { 0xd07u };
    sim_broadcast_model_info_event(0xe9, pr_infos, 1);
#endif
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_pb_rotate(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id; (void)pl;
    pthread_mutex_lock(&sim_pb_mtx);
    if (sim_pb_state.count > 0 && sim_pb_state.index >= 0 && sim_pb_state.index < sim_pb_state.count) {
        sim_pb_photo_t *p = &sim_pb_state.photos[sim_pb_state.index];
        p->orientation = (uint8_t)((p->orientation + 1u) & 3u);
    }
    pthread_mutex_unlock(&sim_pb_mtx);
#if SIM_BRIDGE_IS_ZVE10
    static const uint32_t rot_infos[] = { 0xd0cu };
    static const uint32_t mrot_infos[] = { 0x04u, 0x05u };
    sim_broadcast_model_info_event(0xe9, rot_infos, 1);
    sim_broadcast_model_info_event(0x14, mrot_infos, 2);
#endif
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_pb_dpof(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id; (void)pl;
    pthread_mutex_lock(&sim_pb_mtx);
    if (sim_pb_state.count > 0 && sim_pb_state.index >= 0 && sim_pb_state.index < sim_pb_state.count) {
        sim_pb_photo_t *p = &sim_pb_state.photos[sim_pb_state.index];
        p->dpof_copies = p->dpof_copies ? 0u : 1u;
    }
    pthread_mutex_unlock(&sim_pb_mtx);
#if SIM_BRIDGE_IS_ZVE10
    static const uint32_t dp_infos[] = { 0xd09u };
    sim_broadcast_model_info_event(0xe9, dp_infos, 1);
#endif
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_pb_rating(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t r = 0;
    int has_r = (sim_pl_get_num(pl, 0x11fffe2eu, &r) || sim_pl_get_num(pl, 0x11fffe5cu, &r) ||
                 sim_pl_get_num(pl, 0x101u, &r));
    pthread_mutex_lock(&sim_pb_mtx);
    if (sim_pb_state.count > 0 && sim_pb_state.index >= 0 && sim_pb_state.index < sim_pb_state.count) {
        sim_pb_photo_t *p = &sim_pb_state.photos[sim_pb_state.index];
        p->rating = has_r ? (uint8_t)sim_cam_clamp_i32(r, 0, 5) : (uint8_t)((p->rating + 1u) % 6u);
    }
    pthread_mutex_unlock(&sim_pb_mtx);
#if SIM_BRIDGE_IS_ZVE10
    static const uint32_t rt_infos[] = { 0xd06u, 0xd31u };
    sim_broadcast_model_info_event(0xe9, rt_infos, 2);
#endif
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_pb_cmd(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id;
    if (exec_id == 0xf01u) {
        __sync_lock_test_and_set(&sim_pb_paused_for_op, 0);
        pthread_mutex_lock(&sim_pb_mtx);
        int already_active = sim_pb_state.active;
        pthread_mutex_unlock(&sim_pb_mtx);
        if (!already_active) {
            (void)sim_pb_open(&sim_pb_state, "/mnt/sd");
        }
        __sync_lock_test_and_set(&sim_pb_info_dirty, 1);
        sim_wake_ui_repaint();
        return 1;
    }
    if (exec_id == 0xd04u) {
        __sync_lock_test_and_set(&sim_pb_paused_for_op, 0);
        (void)sim_pb_step(&sim_pb_state, -1);
        __sync_lock_test_and_set(&sim_pb_info_dirty, 1);
        sim_wake_ui_repaint();
        return 1;
    }
    if (exec_id == 0xd05u) {
        __sync_lock_test_and_set(&sim_pb_paused_for_op, 0);
        (void)sim_pb_step(&sim_pb_state, +1);
        __sync_lock_test_and_set(&sim_pb_info_dirty, 1);
        sim_wake_ui_repaint();
        return 1;
    }
    if (exec_id == 0xd12u) {
        return sim_exec_pb_rating(model_id, exec_id, pl);
    }
    if (exec_id == 0xd0du) {
        __sync_lock_test_and_set(&sim_pb_paused_for_op, 1);
        pthread_mutex_lock(&sim_pb_mtx);
        int active = sim_pb_state.active;
        pthread_mutex_unlock(&sim_pb_mtx);
        if (!active) (void)sim_pb_open(&sim_pb_state, "/mnt/sd");
#if SIM_BRIDGE_IS_ZVE10
        static const uint32_t pause_infos[] = { 0xd22u, 0xd2cu };
        sim_broadcast_model_info_event(0xe9, pause_infos, 2);
#endif
        sim_wake_ui_repaint();
        return 1;
    }
    if (exec_id == 0xd0au || exec_id == 0xd02u || exec_id == 0xd01u ||
        exec_id == 0xd03u || exec_id == 0xd0bu) {
        if (exec_id != 0xd0bu) __sync_lock_test_and_set(&sim_pb_paused_for_op, 0);
        pthread_mutex_lock(&sim_pb_mtx);
        int active = sim_pb_state.active;
        pthread_mutex_unlock(&sim_pb_mtx);
        if (!active) (void)sim_pb_open(&sim_pb_state, "/mnt/sd");
        __sync_lock_test_and_set(&sim_pb_info_dirty, 1);
        sim_wake_ui_repaint();
        return 1;
    }
    return 0;
}

#endif /* SIM_MODEL_PLAYBACK_H */
