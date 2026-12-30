/* Gen1 Astra Setup (Tab 5) and Network (Tab 3) ModelManager get and execute handlers. */
#ifndef SIM_MODEL_SETUP_NET_H
#define SIM_MODEL_SETUP_NET_H

static int sim_get_model_power(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    /* Model 0x01 (ModelPower/System) boot readiness info queried by ViewRootSelector checkers
     * (viewUnified2.so: 0x421048, 0x419f6a, 0x417548, 0x426bd0, 0x41da14). */
    switch (info_id) {
    case 0x00:
        /* CmnViewPbContGroup::getDisplayTypeOfSinglePb (0x6e2132): key 0x103 == 0 selects
         * standard Still Photo single-image display (not continuous/movie group). */
        sim_pl_add_num(out, 0x103u, 0);
        return 1;
    case 0x01: sim_pl_add_num(out, 0x102u, 2); return 1; /* USBAndClockReady: ready */
    case 0x02: sim_pl_add_num(out, 0x100u, 1); return 1; /* PowerOnWithPB: normal shooting boot */
    case 0x05: sim_pl_add_num(out, 0x103u, 2); return 1; /* NeedSalvage: no salvage needed */
    case 0x06: sim_pl_add_num(out, 0x104u, 1); return 1; /* BootState: ready */
    case 0x07: sim_pl_add_num(out, 0x10bu, 1); return 1; /* BootType: normal boot */
    default: return 0;
    }
}

static int sim_get_model_app(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id == 0x06) {
        /* Model 0x06 info 0x06: ViewRootSelector playback gate checks key 0x12006007 (viewUnified2.so:0x41be18). */
        sim_pl_add_num(out, 0x12006007u, 0);
        return 1;
    }
    if (info_id == 0x0a || info_id == 0x0b || info_id == 0x1f) {
        sim_cam_state_t st;
        sim_cam_snapshot(&st);
        sim_pl_add_num(out, 0x12006009u, st.monitor_brightness);
        sim_pl_add_num(out, 0x1200600au, st.monitor_brightness);
        sim_pl_add_num(out, 0x1200600bu, 0);
        return 1;
    }
    return 0;
}

/* ---- Tab 5 Setup / Tab 2 / Tab 3 Network / Tab 4 Playback Get Handlers ---- */

static int sim_get_model_cleaning(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id == 0x7fffffff) {
        sim_pl_add_bool(out, 0u, 1u);
        return 1;
    }
    if (info_id == 0x01) {
        int cst = __sync_fetch_and_add(&sim_cleaning_state, 0);
        sim_pl_add_num(out, 0x101u, cst);
        return 1;
    }
    return 0;
}

static int sim_get_model_format(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    switch (info_id) {
    case 0x7fffffff: sim_pl_add_bool(out, 0u, 1u); return 1;
    case 0x00: sim_pl_add_num(out, 0x100u, __sync_fetch_and_add(&sim_format_prep_state, 0)); return 1;
    case 0x01: sim_pl_add_num(out, 0x101u, __sync_fetch_and_add(&sim_format_state, 0)); return 1;
    case 0x02: sim_pl_add_num(out, 0x104u, 0); return 1;
    case 0x03:
        sim_pl_add_num(out, 0x105u, 0);
        sim_pl_add_num(out, 0x106u, 0);
        sim_pl_add_num(out, 0x107u, 0);
        return 1;
    default: return 0;
    }
}

static int sim_get_model_repair(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    switch (info_id) {
    case 0x01: sim_pl_add_num(out, 0x103u, 1); return 1;
    case 0x02: sim_pl_add_num(out, 0x104u, __sync_fetch_and_add(&sim_repair_state, 0)); return 1;
    case 0x03:
        sim_pl_add_num(out, 0x105u, 0);
        sim_pl_add_num(out, 0x106u, 0);
        return 1;
    case 0x04: sim_pl_add_num(out, 0x107u, 1); return 1;
    default: return 0;
    }
}

static int sim_get_model_salvage(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id >= 1 && info_id <= 3) {
        sim_pl_add_num(out, 0x105u, 0);
        sim_pl_add_num(out, 0x106u, 0);
        sim_pl_add_num(out, 0x107u, 0);
        sim_pl_add_num(out, 0x108u, 0);
        sim_pl_add_num(out, 0x109u, 0);
        return 1;
    }
    return 0;
}

static int sim_get_model_create_folder(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    int cur = __sync_fetch_and_add(&sim_active_folder_num, 0);
    char fname[24];
    snprintf(fname, sizeof fname, "%03dMSDCF", cur);
    switch (info_id) {
    case 0x7fffffff: sim_pl_add_bool(out, 0u, 1u); return 1;
    case 0x00: sim_pl_add_num(out, 0x100u, __sync_fetch_and_add(&sim_create_folder_prep, 0)); return 1;
    case 0x01:
        sim_pl_add_num(out, 0x101u, __sync_fetch_and_add(&sim_create_folder_state, 0));
        sim_pl_add_str(out, 0x103u, fname);
        sim_pl_add_num(out, 0x104u, cur);
        sim_pl_add_str(out, 0x105u, fname);
        sim_pl_add_num(out, 0x106u, 0);
        return 1;
    case 0x02:
        sim_pl_add_num(out, 0x102u, 0);
        return 1;
    default: return 0;
    }
}

static int sim_get_model_select_folder(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    int n_folders = 0;
    DIR *dd = opendir("/mnt/sd/DCIM");
    if (dd) {
        struct dirent *de;
        while ((de = readdir(dd)) != NULL && n_folders < 32) {
            if (de->d_name[0] < '0' || de->d_name[0] > '9') continue;
            uint16_t fn = sim_pb_parse_leading_u16(de->d_name);
            if (fn >= 100u && fn <= 999u) n_folders++;
        }
        closedir(dd);
    }
    if (n_folders == 0) n_folders = 1;
    int cur = __sync_fetch_and_add(&sim_active_folder_num, 0);
    char fname[24];
    snprintf(fname, sizeof fname, "%03dMSDCF", cur);
    switch (info_id) {
    case 0x00: sim_pl_add_num(out, 0x100u, 1); return 1;
    case 0x01: sim_pl_add_num(out, 0x101u, n_folders); return 1;
    case 0x02: sim_pl_add_num(out, 0x103u, 0); return 1;
    case 0x03:
    case 0x04:
        sim_pl_add_num(out, 0x104u, 0);
        sim_pl_add_num(out, 0x105u, 0);
        sim_pl_add_str(out, 0x106u, fname);
        for (uint32_t k = 0x107u; k <= 0x10du; ++k) sim_pl_add_num(out, k, 0);
        sim_pl_add_num(out, 0x10eu, cur);
        sim_pl_add_num(out, 0x10fu, 0);
        sim_pl_add_num(out, 0x110u, 0);
        return 1;
    default: return 0;
    }
}

static int sim_get_model_rec_remain(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id == 0x7fffffff) {
        sim_pl_add_bool(out, 0u, 1u);
        return 1;
    }
    uint32_t total_cl = 1048576u, free_cl = 983040u, spc = 64u, bps = 512u;
    sim_fsys_compute_sd_stats(&total_cl, &free_cl, &spc, &bps);
    uint64_t free_mb = ((uint64_t)free_cl * (uint64_t)spc * (uint64_t)bps) / (1024ull * 1024ull);
    if (info_id == 0x00) {
        /* ViewMediaFileMgmt 0x25c46: 0x00/0x103 = movie remaining seconds (XAVC S ~50 Mbps ~375 MB/min). */
        int32_t secs = (int32_t)((free_mb * 60ull) / 375ull);
        if (secs < 60) secs = 60;
        if (secs > 35999) secs = 35999;
        sim_pl_add_num(out, 0x103u, secs);
        return 1;
    }
    if (info_id == 0x01) {
        /* ViewMediaFileMgmt 0x2713e: 0x01/0x10d = still remaining shots (24M JPEG ~6 MB/shot, clamped 1..9999). */
        int32_t shots = (int32_t)(free_mb / 6ull);
        if (shots < 1) shots = 1;
        if (shots > 9999) shots = 9999;
        sim_pl_add_num(out, 0x10du, shots);
        return 1;
    }
    return 0;
}

static int sim_get_model_body_ver(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id == 0x01) {
        /* ViewVersionNumber (viewUnified6.so:0x41404..0x41444): 0x101/0x102 Num, 0x103 PrmString. */
        sim_pl_add_num(out, 0x101u, 2);
        sim_pl_add_num(out, 0x102u, 0);
        sim_pl_add_str(out, 0x103u, "2.00");
        return 1;
    }
    return 0;
}

static int sim_get_model_lens_ver(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id == 0x01) {
        /* ViewVersionNumber (viewUnified6.so:0x41520): 0x101 PrmNumber. */
        sim_pl_add_num(out, 0x101u, 2);
        return 1;
    }
    return 0;
}

static int sim_get_model_beep(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id == 0x00) {
        sim_cam_state_t st;
        sim_cam_snapshot(&st);
        sim_pl_add_num(out, 0x103u, st.audio_signals);
        return 1;
    }
    return 0;
}

static int sim_get_model_touch_panel(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id == 0x01) {
        sim_cam_state_t st;
        sim_cam_snapshot(&st);
        sim_pl_add_num(out, 0x101u, st.touch_op);
        sim_pl_add_num(out, 0x103u, st.touch_op);
        return 1;
    }
    return 0;
}

static int sim_get_model_audio_meter(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id == 0x01) {
        sim_cam_state_t st;
        sim_cam_snapshot(&st);
        sim_pl_add_num(out, 0x101u, st.audio_level_disp);
        return 1;
    }
    return 0;
}

static int sim_get_model_indiv_recog(int model_id, int info_id, void *out, const void *in)
{
    (void)in;
    if (model_id == 0xd6 && info_id == 0x01) {
        sim_pl_add_num(out, 0x101u, 0);
        return 1;
    }
    if (model_id == 0xd8 && (info_id == 0x01 || info_id == 0x02 || info_id == 0x03)) {
        sim_pl_add_num(out, 0x102u, 0);
        if (info_id == 0x03) sim_pl_add_num(out, 0x103u, 0);
        return 1;
    }
    return 0;
}

/* ---- Tab 3 Network Get Handlers ---- */

static int sim_get_model_airplane(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id == 0x01) {
        sim_cam_state_t st;
        sim_cam_snapshot(&st);
        sim_pl_add_num(out, 0x101u, st.airplane_mode);
        return 1;
    }
    return 0;
}

static int sim_get_model_remote(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    switch (info_id) {
    case 0x01: sim_pl_add_num(out, 0x101u, 0); return 1;
    case 0x02: sim_pl_add_num(out, 0x102u, 0); return 1;
    case 0x03:
        sim_pl_add_numlist(out, 0x104u, NULL, 0);
        sim_pl_add_numlist(out, 0x105u, NULL, 0);
        return 1;
    case 0x04:
        sim_pl_add_num(out, 0x106u, 0);
        sim_pl_add_num(out, 0x141u, 0);
        return 1;
    case 0x05: sim_pl_add_num(out, 0x107u, 0); return 1;
    case 0x06: sim_pl_add_num(out, 0x108u, 0); return 1;
    case 0x07: case 0x08: case 0x09: sim_pl_add_bool(out, 0x10au, 0u); return 1;
    case 0x25: sim_pl_add_num(out, 0x135u, 0); return 1;
    case 0x26: sim_pl_add_num(out, 0x137u, 0); return 1;
    case 0x27:
        sim_pl_add_num(out, 0x13du, 0);
        sim_pl_add_str(out, 0x13eu, "");
        return 1;
    default: return 0;
    }
}

static int sim_get_model_remote_async(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    sim_cam_state_t st;
    sim_cam_snapshot(&st);
    switch (info_id) {
    case 0x01: sim_pl_add_num(out, 0x108u, st.bt_on); return 1;
    case 0x02: sim_pl_add_num(out, 0x109u, 0); return 1;
    case 0x03:
        sim_pl_add_num(out, 0x10au, 0);
        sim_pl_add_num(out, 0x102u, 0);
        return 1;
    case 0x04: sim_pl_add_num(out, 0x102u, 0); return 1;
    case 0x05:
        sim_pl_add_numlist(out, 0x10cu, NULL, 0);
        sim_pl_add_numlist(out, 0x10du, NULL, 0);
        return 1;
    case 0x06: sim_pl_add_num(out, 0x107u, 0); return 1;
    case 0x07:
        sim_pl_add_num(out, 0x107u, 0);
        sim_pl_add_num(out, 0x110u, 0);
        sim_pl_add_numlist(out, 0x111u, NULL, 0);
        return 1;
    case 0x08: sim_pl_add_str(out, 0x112u, "00:11:22:33:44:55"); return 1;
    case 0x09: sim_pl_add_num(out, 0x110u, 0); return 1;
    case 0x0a:
        sim_pl_add_num(out, 0x110u, 0);
        sim_pl_add_str(out, 0x113u, "ZV-E10");
        return 1;
    case 0x0b: return 1; /* Avoids IssueCommandSync inside UserGetInfo */
    case 0x0c: sim_pl_add_num(out, 0x115u, 0); return 1;
    case 0x0d:
        sim_pl_add_num(out, 0x115u, 0);
        sim_pl_add_num(out, 0x12bu, 0);
        return 1;
    case 0x0e:
        sim_pl_add_num(out, 0x12bu, 0);
        sim_pl_add_num(out, 0x12eu, 0);
        sim_pl_add_num(out, 0x12fu, 0);
        return 1;
    default: return 0;
    }
}

static int sim_get_model_net_info(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    switch (info_id) {
    case 0x7fffffff: sim_pl_add_bool(out, 0u, 1u); return 1;
    case 0x00:
        sim_pl_add_str(out, 0x100u, "ZV-E10");
        sim_pl_add_num(out, 0x108u, 0);
        return 1;
    case 0x01:
        sim_pl_add_str(out, 0x101u, "00:11:22:33:44:55");
        sim_pl_add_num(out, 0x108u, 0);
        return 1;
    case 0x02:
        sim_pl_add_num(out, 0x103u, 0);
        sim_pl_add_num(out, 0x104u, 0);
        sim_pl_add_num(out, 0x108u, 0);
        return 1;
    case 0x03: sim_pl_add_bool(out, 0x106u, 0u); return 1;
    case 0x05:
        sim_pl_add_bool(out, 0x10au, 0u);
        sim_pl_add_num(out, 0x109u, 0);
        return 1;
    case 0x06: sim_pl_add_str(out, 0x101u, "00:11:22:33:44:55"); return 1;
    case 0x07:
    case 0x0b:
        sim_pl_add_bool(out, 0x10bu, 0u);
        sim_pl_add_str(out, 0x10cu, "");
        sim_pl_add_str(out, 0x10du, "");
        sim_pl_add_str(out, 0x10eu, "");
        sim_pl_add_str(out, 0x10fu, "");
        sim_pl_add_str(out, 0x110u, "");
        sim_pl_add_str(out, 0x101u, "00:11:22:33:44:55");
        if (info_id == 0x0b) sim_pl_add_num(out, 0x117u, 0);
        return 1;
    case 0x09: sim_pl_add_num(out, 0x112u, 0); return 1; /* ViewIPSecurity:0x7b8ca */
    default: return 0;
    }
}

static int sim_get_model_net_setting(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    switch (info_id) {
    case 0x7fffffff: sim_pl_add_bool(out, 0u, 1u); return 1;
    case 0x00: sim_pl_add_num(out, 0x100u, 2); return 1; /* libObj.so:0x692004: 2 = READY */
    case 0x01:
        sim_pl_add_bool(out, 0x101u, 0u);
        sim_pl_add_bool(out, 0x102u, 0u);
        sim_pl_add_str(out, 0x103u, "");
        sim_pl_add_str(out, 0x104u, "");
        sim_pl_add_str(out, 0x105u, "");
        sim_pl_add_bool(out, 0x106u, 0u);
        sim_pl_add_str(out, 0x107u, "");
        sim_pl_add_str(out, 0x108u, "");
        return 1;
    case 0x02: sim_pl_add_bool(out, 0x101u, 1u); return 1; /* editable/ready */
    case 0x03:
        sim_pl_add_bool(out, 0x101u, 1u);
        sim_pl_add_num(out, 0x10bu, 1);   /* min_len */
        sim_pl_add_num(out, 0x10cu, 32);  /* max_len */
        return 1;
    case 0x04:
        sim_pl_add_str(out, 0x10du, "ZV-E10");
        sim_pl_add_num(out, 0x10eu, 0);
        return 1;
    case 0x05: sim_pl_add_num(out, 0x10fu, 0); return 1;
    case 0x07: sim_pl_add_num(out, 0x176u, 0); return 1;
    case 0x09: case 0x13: sim_pl_add_num(out, 0x178u, 0); return 1;
    case 0x0a: sim_pl_add_num(out, 0x17au, 0); return 1;
    case 0x0e: sim_pl_add_num(out, 0x17du, 0); return 1; /* libObj.so:0x691fec */
    case 0x0f: sim_pl_add_num(out, 0x18eu, 0); return 1;
    case 0x11: /* libObj.so:0x6922d0 (ViewIPSecurity:0x7a790) */
        sim_pl_add_num(out, 0x193u, 0);
        sim_pl_add_num(out, 0x190u, 0);
        sim_pl_add_str(out, 0x191u, "");
        sim_pl_add_str(out, 0x192u, "");
        sim_pl_add_num(out, 0x194u, 0);
        return 1;
    case 0x14:
        sim_pl_add_bool(out, 0x198u, 0u);
        sim_pl_add_bool(out, 0x199u, 0u);
        sim_pl_add_num(out, 0x19au, 0);
        sim_pl_add_str(out, 0x189u, "");
        return 1;
    case 0x15: /* libObj.so:0x692710 */
        sim_pl_add_bool(out, 0x19bu, 0u);
        sim_pl_add_str(out, 0x186u, "");
        sim_pl_add_str(out, 0x187u, "");
        sim_pl_add_str(out, 0x188u, "");
        sim_pl_add_bool(out, 0x19cu, 0u);
        sim_pl_add_str(out, 0x19du, "");
        sim_pl_add_str(out, 0x19eu, "");
        sim_pl_add_num(out, 0x19fu, 0);
        sim_pl_add_str(out, 0x1a0u, "");
        return 1;
    default: return 0;
    }
}

static int sim_get_model_send_content(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id == 0x04) { sim_pl_add_num(out, 0x106u, 0); return 1; }
    if (info_id == 0x07) {
        sim_pl_add_num(out, 0x10bu, 0);
        sim_pl_add_num(out, 0x10cu, 0);
        return 1;
    }
    return 0;
}

static int sim_get_model_ftp_setting(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id >= 0 && info_id <= 3) {
        sim_pl_add_bool(out, 0x102u, 0u);
        if (info_id == 0x02) {
            sim_pl_add_num(out, 0x10au, 0);
            sim_pl_add_num(out, 0x10bu, 0);
        }
        sim_pl_add_num(out, 0x10du, 0);
        return 1;
    }
    return 0;
}

static int sim_get_model_wifi_setting(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id == 0x07) { sim_pl_add_bool(out, 0x10cu, 0u); return 1; }
    if (info_id == 0x0a) { sim_pl_add_num(out, 0x179u, 0); return 1; }
    if (info_id == 0x0b) {
        sim_pl_add_bool(out, 0x184u, 0u);
        sim_pl_add_bool(out, 0x185u, 0u);
        sim_pl_add_bool(out, 0x172u, 0u);
        sim_pl_add_num(out, 0x186u, 0);
        sim_pl_add_num(out, 0x16cu, 0);
        sim_pl_add_num(out, 0x167u, 0);
        return 1;
    }
    sim_pl_add_num(out, 0x100u, 0);
    return 1;
}

static int sim_get_model_geo(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id == 0x0c) { sim_pl_add_num(out, 0x10du, 0); return 1; }
    return 0;
}

/* ---- Setup / Network / Playback Execute Handlers ---- */

static int sim_exec_cleaning(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id; (void)pl;
    __sync_lock_test_and_set(&sim_cleaning_state, 2); /* IN_EXEC */
    sim_cleaning_start_ms = sim_mono_ms();
    __sync_lock_test_and_set(&sim_cleaning_active, 1);
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    sim_cam_state.cleaning_state = 2;
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_tline(SIM_WIRE_FMT_CAM_EV_CLEANING, "start");
    sim_cam_emit_state_snapshot(&snap);
#if SIM_BRIDGE_IS_ZVE10
    static const uint32_t cl_infos[] = { 0x01u };
    sim_broadcast_model_info_event(0xcc, cl_infos, 1);
#endif
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_format_prep(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id; (void)pl;
    __sync_lock_test_and_set(&sim_format_prep_state, 0); /* ViewFormat 0x55aca: 0 = READY_OK */
    __sync_lock_test_and_set(&sim_format_state, -1);
#if SIM_BRIDGE_IS_ZVE10
    static const uint32_t fmt_prep_infos[] = { 0x00u };
    sim_broadcast_model_info_event(0x17, fmt_prep_infos, 1);
#endif
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_format(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id; (void)pl;
    __sync_lock_test_and_set(&sim_format_state, -1);
    (void)sim_fsys_format_sd_card();
    __sync_lock_test_and_set(&sim_format_state, 0); /* ViewFormat 0x5591e: 0 = COMP_OK */
    __sync_lock_test_and_set(&sim_pb_need_rescan, 1);
#if SIM_BRIDGE_IS_ZVE10
    static const uint32_t fmt_infos[] = { 0x00u, 0x01u, 0x03u };
    sim_broadcast_model_info_event(0x17, fmt_infos, 3);
#endif
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_repair(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id; (void)pl;
    __sync_lock_test_and_set(&sim_repair_state, 0);
    __sync_lock_test_and_set(&sim_pb_need_rescan, 1);
#if SIM_BRIDGE_IS_ZVE10
    static const uint32_t rep_infos[] = { 0x01u, 0x02u, 0x04u };
    sim_broadcast_model_info_event(0x5e, rep_infos, 3);
#endif
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_create_folder_prep(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id; (void)pl;
    __sync_lock_test_and_set(&sim_create_folder_prep, 0); /* ViewCreateFolder 0x4a28c: 0 = READY_OK */
    __sync_lock_test_and_set(&sim_create_folder_state, -1);
#if SIM_BRIDGE_IS_ZVE10
    static const uint32_t cf_prep_infos[] = { 0x00u };
    sim_broadcast_model_info_event(0x1b, cf_prep_infos, 1);
#endif
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_create_folder(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id; (void)pl;
    int max_num = 99;
    DIR *dd = opendir("/mnt/sd/DCIM");
    if (dd) {
        struct dirent *de;
        while ((de = readdir(dd)) != NULL) {
            uint16_t fn = sim_pb_parse_leading_u16(de->d_name);
            if ((int)fn > max_num && fn < 999u) max_num = (int)fn;
        }
        closedir(dd);
    }
    int next_num = (max_num < 100) ? 100 : (max_num + 1);
    if (next_num > 999) next_num = 999;
    char dirp[128];
    (void)mkdir("/mnt/sd/DCIM", 0755);
    snprintf(dirp, sizeof dirp, "/mnt/sd/DCIM/%03dMSDCF", next_num);
    (void)mkdir(dirp, 0755);
    __sync_lock_test_and_set(&sim_active_folder_num, next_num);
    __sync_lock_test_and_set(&sim_create_folder_state, 0); /* ViewCreateFolder 0x4a2f0: <=1 = COMP_OK */
#if SIM_BRIDGE_IS_ZVE10
    static const uint32_t cf_infos[] = { 0x01u, 0x02u };
    sim_broadcast_model_info_event(0x1b, cf_infos, 2);
#endif
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_select_folder(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t v = 100;
    if (sim_pl_get_num(pl, 0x105u, &v) && v >= 100 && v <= 999) {
        __sync_lock_test_and_set(&sim_active_folder_num, v);
    }
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_audio_meter(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t v = 1;
    if (sim_pl_get_num(pl, 0x101u, &v)) {
        pthread_mutex_lock(&sim_cam_mtx);
        sim_cam_state.audio_level_disp = v ? 1 : 0;
        pthread_mutex_unlock(&sim_cam_mtx);
    }
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_beep(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t v = 1;
    if (sim_pl_get_num(pl, 0x103u, &v)) {
        pthread_mutex_lock(&sim_cam_mtx);
        sim_cam_state.audio_signals = sim_cam_clamp_i32(v, 1, 4);
        pthread_mutex_unlock(&sim_cam_mtx);
    }
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_touch_panel(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t v = 1;
    if (sim_pl_get_num(pl, 0x101u, &v)) {
        pthread_mutex_lock(&sim_cam_mtx);
        sim_cam_state.touch_op = v ? 1 : 0;
        pthread_mutex_unlock(&sim_cam_mtx);
    }
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_display(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t v = 0;
    if (sim_pl_get_num(pl, 0x12006009u, &v) || sim_pl_get_num(pl, 0x101u, &v)) {
        pthread_mutex_lock(&sim_cam_mtx);
        sim_cam_state.monitor_brightness = sim_cam_clamp_i32(v, -2, 2);
        pthread_mutex_unlock(&sim_cam_mtx);
    }
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_airplane(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t v = 0;
    if (sim_pl_get_num(pl, 0x101u, &v)) {
        pthread_mutex_lock(&sim_cam_mtx);
        sim_cam_state.airplane_mode = v ? 1 : 0;
        pthread_mutex_unlock(&sim_cam_mtx);
    }
#if SIM_BRIDGE_IS_ZVE10
    static const uint32_t ap_infos[] = { 0x01u };
    sim_broadcast_model_info_event(0xe7, ap_infos, 1);
#endif
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_remote_async(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t v = 0;
    if (sim_pl_get_num(pl, 0x108u, &v) || sim_pl_get_num(pl, 0x107u, &v)) {
        pthread_mutex_lock(&sim_cam_mtx);
        sim_cam_state.bt_on = v ? 1 : 0;
        pthread_mutex_unlock(&sim_cam_mtx);
    }
#if SIM_BRIDGE_IS_ZVE10
    static const uint32_t bt_infos[] = { 0x01u, 0x06u };
    sim_broadcast_model_info_event(0x126, bt_infos, 2);
#endif
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_rec_remain(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id; (void)pl;
#if SIM_BRIDGE_IS_ZVE10
    static const uint32_t rem_infos[] = { 0x00u, 0x01u };
    sim_broadcast_model_info_event(0x7f, rem_infos, 2);
#endif
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_net_setting(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id; (void)pl;
#if SIM_BRIDGE_IS_ZVE10
    static const uint32_t ns_infos[] = { 0x00u, 0x04u, 0x11u, 0x15u };
    static const uint32_t ni_infos[] = { 0x00u };
    sim_broadcast_model_info_event(0x141, ns_infos, 4);
    sim_broadcast_model_info_event(0x140, ni_infos, 1);
#endif
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_noop_wake(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id; (void)pl;
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_root_reboot(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id; (void)pl;
    sim_tline("SIM_SYS_EVENT reboot_req\n");
    sim_wake_ui_repaint();
    return 1;
}

#endif /* SIM_MODEL_SETUP_NET_H */
