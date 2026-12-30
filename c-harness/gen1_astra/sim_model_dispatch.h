/* Gen1 Astra ModelManager dispatch tables, hooks, vtable stubs, and bridge installer. */
#ifndef SIM_MODEL_DISPATCH_H
#define SIM_MODEL_DISPATCH_H

static const sim_model_get_entry_t sim_model_get_table[] = {
    { 0x01,  -1, sim_get_model_power },
    { 0x05,  -1, sim_get_model_beep },
    { 0x06,  -1, sim_get_model_app },
    { 0x0a,  -1, sim_get_model_media },
    { 0x0b,  -1, sim_get_model_camera },
    { 0x0c,  -1, sim_get_model_mic },
    { 0x0e,  -1, sim_get_model_movierec },
    { 0x0f,  -1, sim_get_model_stillrec },
    { 0x10,  -1, sim_get_model_browser },
    { 0x14,  -1, sim_get_model_rotate },
    { 0x15,  -1, sim_get_model_index_pb },
    { 0x16,  -1, sim_get_model_delete },
    { 0x17,  -1, sim_get_model_format },
    { 0x19,  -1, sim_get_model_salvage },
    { 0x1b,  -1, sim_get_model_create_folder },
    { 0x1d,  -1, sim_get_model_select_folder },
    { 0x1f,  -1, sim_get_model_single_pb },
    { 0x21,  -1, sim_get_model_pb_aux },
    { 0x2b,  -1, sim_get_model_pb_aux },
    { 0x2f,  -1, sim_get_model_pb_aux },
    { 0x30,  -1, sim_get_model_pb_cap },
    { 0x37,  -1, sim_get_model_protect },
    { 0x48,  -1, sim_get_model_geo },
    { 0x59,  -1, sim_get_model_pb_zoom },
    { 0x5b,  -1, sim_get_model_histogram },
    { 0x5e,  -1, sim_get_model_repair },
    { 0x5f,  -1, sim_get_model_delete },
    { 0x60,  -1, sim_get_model_index_pb },
    { 0x62,  -1, sim_get_model_protect },
    { 0x63,  -1, sim_get_model_index_pb },
    { 0x6d,  -1, sim_get_model_delete },
    { 0x6f,  -1, sim_get_model_protect },
    { 0x79,  -1, sim_get_model_delete },
    { 0x7f,  -1, sim_get_model_rec_remain },
    { 0x8a,  -1, sim_get_model_dpof },
    { 0x8f,  -1, sim_get_model_dpof },
    { 0x90,  -1, sim_get_model_index_pb },
    { 0x96,  -1, sim_get_model_inh },
    { 0x97,  -1, sim_get_model_protect },
    { 0x9a,  -1, sim_get_model_audio_meter },
    { 0xb7,  -1, sim_get_model_slideshow },
    { 0xcc,  -1, sim_get_model_cleaning },
    { 0xd2,  -1, sim_get_model_lens_ver },
    { 0xd4,  -1, sim_get_model_movierec },
    { 0xd5,  -1, sim_get_model_pb_aux },
    { 0xd6,  -1, sim_get_model_indiv_recog },
    { 0xd8,  -1, sim_get_model_indiv_recog },
    { 0xd9,  -1, sim_get_model_touch_panel },
    { 0xdb,  -1, sim_get_model_dpof },
    { 0xdf,  -1, sim_get_model_wifi_setting },
    { 0xe0,  -1, sim_get_model_wifi_setting },
    { 0xe7,  -1, sim_get_model_airplane },
    { 0xe9,  -1, sim_get_model_scroll_pb },
    { 0xf5,  -1, sim_get_model_remote },
    { 0x126, -1, sim_get_model_remote_async },
    { 0x12c, -1, sim_get_model_ftp_setting },
    { 0x132, -1, sim_get_model_pb_aux },
    { 0x13b, -1, sim_get_model_wifi_setting },
    { 0x13c, -1, sim_get_model_wifi_setting },
    { 0x140, -1, sim_get_model_net_info },
    { 0x141, -1, sim_get_model_net_setting },
    { 0x144, -1, sim_get_model_voicetag },
    { 0x145, -1, sim_get_model_voicetag },
    { 0x147, -1, sim_get_model_send_content },
    { 0x148, -1, sim_get_model_body_ver },
};

#define SIM_EXEC_WILDCARD 0xFFFFFFFFu

static const sim_model_exec_entry_t sim_model_exec_table[] = {
    /* ModelRoot (0x01) */
    { 0x01, 0x02u,  sim_exec_root_reboot },
    /* ModelBeep (0x05), ModelDisplay (0x06), ModelMedia (0x0a) */
    { 0x05, 0x04u,  sim_exec_beep },
    { 0x06, 0x11u,  sim_exec_display },
    { 0x06, 0x12u,  sim_exec_display },
    { 0x06, 0x2cu,  sim_exec_display },
    { 0x0a, 0x04u,  sim_exec_noop_wake },
    /* ModelCamera (0x0b) */
    { 0x0b, 0x07u,  sim_exec_cam_zoom },
    { 0x0b, 0x09u,  sim_exec_cam_zoom_setting },
    { 0x0b, 0x0eu,  sim_exec_cam_focus },
    { 0x0b, 0x10u,  sim_exec_cam_expmode },
    { 0x0b, 0x12u,  sim_exec_cam_wb },
    { 0x0b, 0x16u,  sim_exec_cam_af_area },
    { 0x0b, 0x26u,  sim_exec_cam_creative_style },
    { 0x0b, 0x27u,  sim_exec_cam_metering },
    { 0x0b, 0x2cu,  sim_exec_cam_shutter },
    { 0x0b, 0x2du,  sim_exec_cam_aperture },
    { 0x0b, 0x2eu,  sim_exec_cam_ev },
    { 0x0b, 0x38u,  sim_exec_cam_misc },
    { 0x0b, 0x3bu,  sim_exec_cam_misc },
    { 0x0b, 0x3fu,  sim_exec_cam_iso },
    { 0x0b, 0x40u,  sim_exec_cam_pp },
    { 0x0b, 0x49u,  sim_exec_cam_misc },
    { 0x0b, 0x52u,  sim_exec_cam_dial_step },
    { 0x0b, 0x53u,  sim_exec_cam_misc },
    { 0x0b, 0x59u,  sim_exec_cam_misc },
    { 0x0b, 0x5au,  sim_exec_cam_misc },
    { 0x0b, 0x5bu,  sim_exec_cam_misc },
    { 0x0b, 0x5du,  sim_exec_cam_misc },
    { 0x0b, 0x5eu,  sim_exec_cam_misc },
    { 0x0b, 0x5fu,  sim_exec_cam_misc },
    { 0x0b, 0x60u,  sim_exec_cam_misc },
    { 0x0b, 0x62u,  sim_exec_cam_zoom_setting },
    { 0x0b, 0x65u,  sim_exec_cam_nolens },
    { 0x0b, 0x6au,  sim_exec_cam_misc },
    { 0x0b, 0x6bu,  sim_exec_cam_touch_af },
    { 0x0b, 0x87u,  sim_exec_cam_misc },
    { 0x0b, 0x97u,  sim_exec_cam_misc },
    { 0x0b, 0x9au,  sim_exec_cam_misc },
    { 0x0b, 0xa7u,  sim_exec_cam_misc },
    { 0x0b, 0xadu,  sim_exec_cam_misc },
    { 0x0b, 0xb3u,  sim_exec_cam_ss_high },
    { 0x0b, 0xbeu,  sim_exec_cam_misc },
    { 0x0b, 0xc7u,  sim_exec_cam_misc },
    { 0x0b, 0xcau,  sim_exec_cam_misc },
    { 0x0b, 0xcbu,  sim_exec_cam_misc },
    { 0x0b, 0xccu,  sim_exec_cam_misc },
    { 0x0b, 0xcdu,  sim_exec_cam_misc },
    { 0x0b, 0xceu,  sim_exec_cam_misc },
    { 0x0b, 0xd0u,  sim_exec_cam_misc },
    { 0x0b, 0xd2u,  sim_exec_cam_misc },
    { 0x0b, 0xd6u,  sim_exec_cam_misc },
    { 0x0b, 0xdcu,  sim_exec_cam_misc },
    { 0x0b, 0xe6u,  sim_exec_cam_misc },
    { 0x0b, 0xe7u,  sim_exec_cam_misc },
    { 0x0b, 0xe8u,  sim_exec_cam_bg_defocus },
    /* ModelMic (0x0c) */
    { 0x0c, 0x08u,  sim_exec_mic_level },
    { 0x0c, 0x11u,  sim_exec_mic_level },
    { 0x0c, 0x12u,  sim_exec_mic_level },
    /* ModelStillRec (0x0f) */
    { 0x0f, 0x0eu,  sim_exec_still_misc },
    { 0x0f, 0x0fu,  sim_exec_still_format },
    { 0x0f, 0x12u,  sim_exec_still_misc },
    { 0x0f, 0x13u,  sim_exec_still_misc },
    { 0x0f, 0x15u,  sim_exec_still_drive },
    { 0x0f, 0x16u,  sim_exec_still_drive },
    { 0x0f, 0x1bu,  sim_exec_still_misc },
    { 0x0f, 0x1cu,  sim_exec_still_ss },
    { 0x0f, 0x1du,  sim_exec_still_misc },
    { 0x0f, 0x1eu,  sim_exec_still_misc },
    { 0x0f, 0x21u,  sim_exec_still_misc },
    { 0x0f, 0x23u,  sim_exec_still_flash_mode },
    { 0x0f, 0x24u,  sim_exec_still_flash_comp },
    { 0x0f, 0x27u,  sim_exec_still_misc },
    { 0x0f, 0x28u,  sim_exec_still_misc },
    { 0x0f, 0x2eu,  sim_exec_still_drive },
    { 0x0f, 0x2fu,  sim_exec_still_drive },
    { 0x0f, 0x3bu,  sim_exec_still_drive },
    { 0x0f, 0x3cu,  sim_exec_still_drive },
    { 0x0f, 0x45u,  sim_exec_still_drive },
    { 0x0f, 0x47u,  sim_exec_still_misc },
    { 0x0f, 0x4du,  sim_exec_still_misc },
    { 0x0f, 0x50u,  sim_exec_still_flash_test },
    { 0x0f, 0x53u,  sim_exec_still_misc },
    { 0x0f, 0x58u,  sim_exec_still_flash_mode },
    { 0x0f, 0x5au,  sim_exec_still_misc },
    { 0x0f, 0x65u,  sim_exec_still_misc },
    { 0x0f, 0x68u,  sim_exec_still_drive },
    { 0x0f, 0x89u,  sim_exec_still_misc },
    /* ModelMovieRec (0xd4 / 0x0e) */
    { 0xd4, 0x03u,  sim_exec_movie_rec },
    { 0xd4, 0x06u,  sim_exec_movie_rec },
    { 0xd4, 0x0eu,  sim_exec_movie_rec },
    { 0xd4, 0x1fu,  sim_exec_movie_rec },
    { 0xd4, 0x20u,  sim_exec_movie_rec },
    { 0xd4, 0x21u,  sim_exec_movie_rec },
    { 0xd4, 0x24u,  sim_exec_movie_rec },
    { 0xd4, 0x25u,  sim_exec_movie_rec },
    { 0xd4, 0x27u,  sim_exec_movie_rec },
    { 0xd4, 0x28u,  sim_exec_movie_rec },
    { 0xd4, 0x29u,  sim_exec_movie_rec },
    { 0xd4, 0x2au,  sim_exec_movie_rec },
    { 0xd4, 0x2bu,  sim_exec_movie_rec },
    { 0xd4, 0x34u,  sim_exec_movie_rec },
    { 0xd4, 0x35u,  sim_exec_movie_rec },
    { 0xd4, 0x39u,  sim_exec_movie_rec },
    { 0xd4, 0x3au,  sim_exec_movie_rec },
    { 0xd4, 0x3bu,  sim_exec_movie_rec },
    { 0xd4, 0x3cu,  sim_exec_movie_rec },
    { 0xd4, 0x3eu,  sim_exec_movie_rec },
    { 0xd4, 0x3fu,  sim_exec_movie_rec },
    { 0x0e, 0x03u,  sim_exec_movie_rec },
    { 0x0e, 0x06u,  sim_exec_movie_rec },
    { 0x0e, 0x0eu,  sim_exec_movie_rec },
    { 0x0e, 0x1fu,  sim_exec_movie_rec },
    { 0x0e, 0x20u,  sim_exec_movie_rec },
    { 0x0e, 0x21u,  sim_exec_movie_rec },
    { 0x0e, 0x24u,  sim_exec_movie_rec },
    { 0x0e, 0x25u,  sim_exec_movie_rec },
    { 0x0e, 0x27u,  sim_exec_movie_rec },
    { 0x0e, 0x28u,  sim_exec_movie_rec },
    { 0x0e, 0x29u,  sim_exec_movie_rec },
    { 0x0e, 0x2au,  sim_exec_movie_rec },
    { 0x0e, 0x2bu,  sim_exec_movie_rec },
    { 0x0e, 0x34u,  sim_exec_movie_rec },
    { 0x0e, 0x35u,  sim_exec_movie_rec },
    { 0x0e, 0x39u,  sim_exec_movie_rec },
    { 0x0e, 0x3au,  sim_exec_movie_rec },
    { 0x0e, 0x3bu,  sim_exec_movie_rec },
    { 0x0e, 0x3cu,  sim_exec_movie_rec },
    { 0x0e, 0x3eu,  sim_exec_movie_rec },
    { 0x0e, 0x3fu,  sim_exec_movie_rec },
    /* Tab 5 Setup: Cleaning, Format, Repair, Salvage, Folders, Remain, Clock, TouchPanel */
    { 0xcc, 0x02u,  sim_exec_cleaning },
    { 0x17, 0x02u,  sim_exec_format_prep },
    { 0x17, 0x03u,  sim_exec_format },
    { 0x5e, 0x03u,  sim_exec_repair },
    { 0x5e, 0x04u,  sim_exec_repair },
    { 0x19, 0xf01u, sim_exec_noop_wake },
    { 0x1b, 0x02u,  sim_exec_create_folder_prep },
    { 0x1b, 0x03u,  sim_exec_create_folder },
    { 0x1d, SIM_EXEC_WILDCARD, sim_exec_select_folder },
    { 0x7f, SIM_EXEC_WILDCARD, sim_exec_rec_remain },
    { 0xd9, 0x02u,  sim_exec_touch_panel },
    /* Tab 2 Audio Level Meter & AF sub-model */
    { 0x9a, 0x02u,  sim_exec_audio_meter },
    { 0x125, 0x02u, sim_exec_noop_wake },
    /* Tab 3 Network */
    { 0xe7, SIM_EXEC_WILDCARD, sim_exec_airplane },
    { 0xf5, SIM_EXEC_WILDCARD, sim_exec_noop_wake },
    { 0x126, SIM_EXEC_WILDCARD, sim_exec_remote_async },
    { 0x141, SIM_EXEC_WILDCARD, sim_exec_net_setting },
    { 0x147, SIM_EXEC_WILDCARD, sim_exec_noop_wake },
    { 0x48,  SIM_EXEC_WILDCARD, sim_exec_noop_wake },
    /* Tab 4 Playback */
    { 0x10, 0x03u,  sim_exec_pb_rating },
    { 0x10, 0xf01u, sim_exec_pb_cmd },
    { 0xe9, 0xf01u, sim_exec_pb_cmd },
    { 0xe9, 0xd01u, sim_exec_pb_cmd },
    { 0xe9, 0xd02u, sim_exec_pb_cmd },
    { 0xe9, 0xd03u, sim_exec_pb_cmd },
    { 0xe9, 0xd04u, sim_exec_pb_cmd },
    { 0xe9, 0xd05u, sim_exec_pb_cmd },
    { 0xe9, 0xd0au, sim_exec_pb_cmd },
    { 0xe9, 0xd0bu, sim_exec_pb_cmd },
    { 0xe9, 0xd0du, sim_exec_pb_cmd },
    { 0xe9, 0xd12u, sim_exec_pb_rating },
    { 0x14, 0x02u,  sim_exec_pb_rotate },
    { 0x14, 0x03u,  sim_exec_pb_rotate },
    { 0x15, SIM_EXEC_WILDCARD, sim_exec_noop_wake },
    { 0x60, SIM_EXEC_WILDCARD, sim_exec_noop_wake },
    { 0x63, SIM_EXEC_WILDCARD, sim_exec_noop_wake },
    { 0x90, SIM_EXEC_WILDCARD, sim_exec_noop_wake },
    { 0x16, SIM_EXEC_WILDCARD, sim_exec_pb_delete },
    { 0x5f, SIM_EXEC_WILDCARD, sim_exec_pb_delete },
    { 0x6d, SIM_EXEC_WILDCARD, sim_exec_pb_delete },
    { 0x79, SIM_EXEC_WILDCARD, sim_exec_pb_delete },
    { 0x37, SIM_EXEC_WILDCARD, sim_exec_pb_protect },
    { 0x62, SIM_EXEC_WILDCARD, sim_exec_pb_protect },
    { 0x6f, SIM_EXEC_WILDCARD, sim_exec_pb_protect },
    { 0x97, SIM_EXEC_WILDCARD, sim_exec_pb_protect },
    { 0x59, SIM_EXEC_WILDCARD, sim_exec_noop_wake },
    { 0x5b, 0x08u,  sim_exec_noop_wake },
    { 0x8a, SIM_EXEC_WILDCARD, sim_exec_pb_dpof },
    { 0x8f, SIM_EXEC_WILDCARD, sim_exec_pb_dpof },
    { 0xdb, SIM_EXEC_WILDCARD, sim_exec_pb_dpof },
    { 0xb7, 0xd04u, sim_exec_pb_cmd },
    { 0xb7, 0xd05u, sim_exec_pb_cmd },
    { 0xb7, SIM_EXEC_WILDCARD, sim_exec_noop_wake },
    { 0x21, SIM_EXEC_WILDCARD, sim_exec_noop_wake },
};

/* ---- Hook Entrypoints ---- */
typedef int   (*sim_mm_get_info_fn_t)(void *mm, int model_id, int info_id, void *out, const void *in);
typedef void *(*sim_create_exec_fn_t)(void *mgr, int model_id, unsigned long encoded_id, void *params);

static sim_mm_get_info_fn_t sim_orig_mm_get_info   = NULL;
static sim_create_exec_fn_t sim_orig_create_exec   = NULL;

static int sim_is_movie_rec_model(int model_id)
{
    /* CmnModelAndTreeId::getCurrentMovieModelId (0xd4/0x0e) and
     * getCurrentMovieMedia2Id()+0x270 (0xc5/0xc6/0x127/0x128/0x12f/0x130/0x134..0x137) */
    switch (model_id) {
    case 0x0d: case 0x0e: case 0xd4: case 0xc5: case 0xc6:
    case 0x10a: case 0x127: case 0x128: case 0x129: case 0x12f:
    case 0x130: case 0x134: case 0x135: case 0x136: case 0x137:
    case 0x138: case 0x139:
        return 1;
    default:
        return 0;
    }
}

static int sim_is_movie_rec_exec(uint32_t exec_id)
{
    switch (exec_id) {
    case 0x03u: case 0x06u: case 0x0eu: case 0x1fu: case 0x20u: case 0x21u:
    case 0x24u: case 0x25u: case 0x27u: case 0x28u: case 0x29u: case 0x2au:
    case 0x2bu: case 0x34u: case 0x35u:
    case 0x39u: case 0x3au: case 0x3bu: case 0x3cu: case 0x3eu: case 0x3fu:
        return 1;
    default:
        return 0;
    }
}

static int sim_hook_viewmgr_get_model_info(void *vm, int model_id, int info_id,
                                           void *out, const void *in)
{
    if (out) {
        if (sim_is_movie_rec_model(model_id) && sim_get_model_movierec(model_id, info_id, out, in)) {
            return 1;
        }
        for (size_t i = 0; i < sizeof sim_model_get_table / sizeof sim_model_get_table[0]; ++i) {
            const sim_model_get_entry_t *e = &sim_model_get_table[i];
            if (e->model_id == model_id && (e->info_id == -1 || e->info_id == info_id)) {
                if (e->fn(model_id, info_id, out, in)) return 1;
            }
        }
    }
    if (!vm || !sim_orig_mm_get_info) return 0;
    void *mm = *(void **)((unsigned char *)vm + 0x18u);
    if (!mm) return 0;
    return sim_orig_mm_get_info(mm, model_id, info_id, out, in);
}

static void *sim_hook_create_req_model_exec(void *mgr, int model_id,
                                            unsigned long encoded_id, void *params)
{
    uint32_t exec_id = ((encoded_id >> 24) == 0x12ul)
        ? (uint32_t)(encoded_id & 0xFFFu)
        : (uint32_t)encoded_id;
    int matched = 0;
    for (size_t i = 0; i < sizeof sim_model_exec_table / sizeof sim_model_exec_table[0]; ++i) {
        const sim_model_exec_entry_t *e = &sim_model_exec_table[i];
        if (e->model_id == model_id &&
            (e->exec_id == exec_id || e->exec_id == SIM_EXEC_WILDCARD)) {
            (void)e->fn(model_id, exec_id, params);
            matched = 1;
            break;
        }
    }
    if (!matched && sim_is_movie_rec_model(model_id) && sim_is_movie_rec_exec(exec_id)) {
        (void)sim_exec_movie_rec(model_id, exec_id, params);
    }
    if (sim_orig_create_exec) {
        return sim_orig_create_exec(mgr, model_id, encoded_id, params);
    }
    return NULL;
}

#if SIM_BRIDGE_IS_ZVE10
typedef void (*sim_pb_term_fn_t)(void *self);
static sim_pb_term_fn_t sim_orig_pb_terminate = NULL;

static void sim_hook_pb_terminate(void *self)
{
    if (sim_orig_pb_terminate) sim_orig_pb_terminate(self);
    sim_pb_close(&sim_pb_state);
    __sync_lock_test_and_set(&sim_pb_paused_for_op, 0);
    __sync_lock_test_and_set(&sim_pb_just_closed, 1);
    sim_wake_ui_repaint();
}

/* ModelBase virtual method stubs mirroring ModelRecPbMix (libObj.so:0x6a8290).
 * Leave vptr+0x30 (UserInitialize) intact so ModelBase sets its name, EventFilter, and [self+0x60];
 * patch only vptr+0x40 (UserMain) and vptr+0x44 (UserAction):
 *   +0x40 UserMain(ModelBase *self, int *next_state, int *out_action) ->
 *         0x11004005 (START) -> action 0, 0x11004007 (STOP) -> action 1, 0x12xxxxxx (EXEC) -> action 2
 *   +0x44 UserAction(ModelBase *self, int action_id) ->
 *         0: notifyStartComp(self, 1) [0x14c855], 1: notifyStopComp(self) [0x14c399],
 *         2: notifyComp(self, 1u) [0x14c8b1] (completes ViewSinglePb WaitForComp 5/6) */
static int sim_model_stub_main(void *self, int *next_state, int *out_action)
{
    (void)next_state;
    if (!self || !object_base) return 0;
    typedef uint32_t (*fn_get_ev_t)(void *);
    uint32_t ev = ((fn_get_ev_t)(object_base + 0x14c653u))(self);
    if (out_action) {
        if (ev == 0x11004005u)            *out_action = 0; /* MODEL_START_REQ */
        else if (ev == 0x11004007u)       *out_action = 1; /* MODEL_STOP_REQ */
        else if ((ev >> 24) == 0x12u)     *out_action = 2; /* MODEL_EXECUTE_REQ */
    }
    return 0;
}

static void sim_model_stub_action(void *self, int action_id)
{
    if (!self || !object_base) return;
    if (action_id == 0 || action_id == 1) {
        uint32_t vptr = *(const uint32_t *)self;
        /* Reset ModelCleaning (0xcc) and ModelFormat (0x17) states cleanly on START/STOP re-entry. */
        if (vptr == (uint32_t)(object_base + 0x13b0e10u)) {
            if (!__sync_fetch_and_add(&sim_cleaning_active, 0)) {
                __sync_lock_test_and_set(&sim_cleaning_state, 1); /* READY */
                pthread_mutex_lock(&sim_cam_mtx);
                sim_cam_state.cleaning_state = 1;
                pthread_mutex_unlock(&sim_cam_mtx);
            }
        } else if (vptr == (uint32_t)(object_base + 0x13b30e0u)) {
            __sync_lock_test_and_set(&sim_format_prep_state, -1); /* NOT_DONE */
            __sync_lock_test_and_set(&sim_format_state, -1);      /* NOT_DONE */
        } else if (vptr == (uint32_t)(object_base + 0x13b1710u)) {
            __sync_lock_test_and_set(&sim_create_folder_prep, -1);  /* NOT_DONE */
            __sync_lock_test_and_set(&sim_create_folder_state, -1); /* NOT_DONE */
        }
    }
    if (action_id == 0) {
        sim_model_notify_start_prepared(self);
    } else if (action_id == 1) {
        ((unsigned char *)self)[0x64u] = 0u; /* clear m_prepared so re-START re-fires setPrepared(1) */
        ((void (*)(void *))(object_base + 0x14c399u))(self);         /* notifyStopComp */
    } else if (action_id == 2) {
        ((void (*)(void *, uint32_t))(object_base + 0x14c8b1u))(self, 1u); /* notifyComp(1) */
    }
}

static int sim_patch_vtable_slot_verified(uintptr_t slot_off, uintptr_t expected_fn_off,
                                          uintptr_t replacement)
{
    if (!object_base || !slot_off || !expected_fn_off || !replacement) return 0;
    uintptr_t slot_addr = object_base + slot_off;
    uint32_t cur = *(const uint32_t *)slot_addr;
    uint32_t exp = (uint32_t)(object_base + expected_fn_off);
    if (cur != exp) return 0;
    uintptr_t page = slot_addr & ~(uintptr_t)4095u;
    if (mprotect((void *)page, 4096u, PROT_READ | PROT_WRITE) != 0) return 0;
    *(uint32_t *)slot_addr = (uint32_t)replacement;
    __builtin___clear_cache((char *)slot_addr, (char *)(slot_addr + 4u));
    return 1;
}

typedef struct {
    uintptr_t main_slot_off;
    uintptr_t main_exp_off;
    uintptr_t act_slot_off;
    uintptr_t act_exp_off;
} sim_model_vtable_spec_t;

static int sim_patch_model_lifecycle(const sim_model_vtable_spec_t *sp)
{
    /* Verify both expected original pointers before modifying any vtable slot. */
    if (!sp || !object_base) return 0;
    if (*(const uint32_t *)(object_base + sp->main_slot_off) != (uint32_t)(object_base + sp->main_exp_off) ||
        *(const uint32_t *)(object_base + sp->act_slot_off)  != (uint32_t)(object_base + sp->act_exp_off)) {
        return 0;
    }
    int ok = 0;
    ok += sim_patch_vtable_slot_verified(sp->main_slot_off, sp->main_exp_off, (uintptr_t)sim_model_stub_main);
    ok += sim_patch_vtable_slot_verified(sp->act_slot_off,  sp->act_exp_off,  (uintptr_t)sim_model_stub_action);
    return (ok == 2) ? 1 : 0;
}
#endif /* SIM_BRIDGE_IS_ZVE10 */

static void sim_model_bridge_on_sd_changed(int is_format)
{
    (void)is_format;
    __sync_lock_test_and_set(&sim_pb_need_rescan, 1);
    sim_wake_ui_repaint();
}

static void sim_install_model_bridge(void)
{
    static int obj_bridge_done = 0;
    static int vw_bridge_done = 0;

    if (!obj_bridge_done && object_base) {
        void *h_obj = dlopen("/usr/lib/libObj.so", RTLD_NOW | RTLD_NOLOAD);
        if (!h_obj) h_obj = dlopen("libObj.so", RTLD_NOW | RTLD_NOLOAD);
        if (h_obj) {
            int hooked = 0, onstart_patched = 0;
            sim_fn_op_new       = (sim_op_new_fn_t)dlsym(RTLD_DEFAULT, "_Znwj");
            sim_fn_pl_add       = (sim_pl_add_fn_t)dlsym(h_obj, "_ZN9ParamList3addEmP9ParamBase");
            sim_fn_pl_get       = (sim_pl_get_fn_t)dlsym(h_obj, "_ZNK9ParamList3getEmm");
            sim_fn_prm_nl_ctor  = (sim_prm_nl_ctor_t)dlsym(h_obj, "_ZN13PrmNumberListC1Ev");
            sim_fn_prm_nl_add   = (sim_prm_nl_add_t)dlsym(h_obj, "_ZN13PrmNumberList9addNumberEm");
            if (!sim_fn_prm_nl_add) sim_fn_prm_nl_add = (sim_prm_nl_add_t)dlsym(h_obj, "_ZN13PrmNumberList9addNumberEj");
            sim_fn_prm_cnt_ctor = (sim_prm_cnt_ctor_t)dlsym(h_obj, "_ZN14PrmCntInfoListC1Ejj");
            sim_fn_prm_cnt_add  = (sim_prm_cnt_add_t)dlsym(h_obj, "_ZN14PrmCntInfoList3addEjj");
            sim_fn_ds_write     = (sim_ds_write_fn_t)dlsym(h_obj, "_ZN11DataService5writeE9DM_DATAIDPKv");
            sim_fn_ev_ctor      = (sim_ev_ctor_fn_t)dlsym(h_obj, "_ZN5EventC1Emhh");
            sim_fn_ev_add_param = (sim_ev_add_param_fn_t)dlsym(h_obj, "_ZN5Event12addParameterEmP9ParamBase");
            sim_fn_prm_set      = (sim_prm_set_ctor_t)dlsym(h_obj, "_ZN6PrmSetC1ERKSt3setIjSt4lessIjESaIjEE");
            sim_fn_rb_rebal     = (sim_rb_rebalance_fn_t)dlsym(RTLD_DEFAULT, "_ZSt29_Rb_tree_insert_and_rebalancebPSt18_Rb_tree_node_baseS0_RS_");
            sim_orig_mm_get_info = (sim_mm_get_info_fn_t)dlsym(h_obj, "_ZN12ModelManager12getModelInfoEiiP9ParamListPKS0_");

#if SIM_BRIDGE_IS_ZVE10
            if (!sim_fn_pl_add)       sim_fn_pl_add       = (sim_pl_add_fn_t)(object_base + 0x8a140fu);
            if (!sim_fn_pl_get)       sim_fn_pl_get       = (sim_pl_get_fn_t)(object_base + 0x8a10a1u);
            if (!sim_fn_prm_num)      sim_fn_prm_num      = (sim_prm_num_ctor_t)(object_base + 0x111119u);
            if (!sim_fn_prm_str)      sim_fn_prm_str      = (sim_prm_str_ctor_t)(object_base + 0x112d75u);
            if (!sim_fn_prm_pt)       sim_fn_prm_pt       = (sim_prm_pt_ctor_t)(object_base + 0x112de9u);
            if (!sim_fn_prm_bool)     sim_fn_prm_bool     = (sim_prm_bool_ctor_t)(object_base + 0x112e89u);
            if (!sim_fn_prm_bin)      sim_fn_prm_bin      = (sim_prm_bin_ctor_t)(object_base + 0x112ec9u);
            if (!sim_fn_prm_nl_ctor)  sim_fn_prm_nl_ctor  = (sim_prm_nl_ctor_t)(object_base + 0x16ef35u);
            if (!sim_fn_prm_nl_add)   sim_fn_prm_nl_add   = (sim_prm_nl_add_t)(object_base + 0x16f037u);
            if (!sim_fn_prm_cnt_ctor) sim_fn_prm_cnt_ctor = (sim_prm_cnt_ctor_t)(object_base + 0x1551b5u);
            if (!sim_fn_prm_cnt_add)  sim_fn_prm_cnt_add  = (sim_prm_cnt_add_t)(object_base + 0x15518bu);
            if (!sim_fn_prm_set)      sim_fn_prm_set      = (sim_prm_set_ctor_t)(object_base + 0x8a14ddu);
            if (!sim_fn_ds_write)     sim_fn_ds_write     = (sim_ds_write_fn_t)(object_base + 0x12e839u);
            if (!sim_fn_ev_ctor)      sim_fn_ev_ctor      = (sim_ev_ctor_fn_t)(object_base + 0x8a01e9u);
            if (!sim_fn_ev_add_param) sim_fn_ev_add_param = (sim_ev_add_param_fn_t)(object_base + 0x112d65u);
            if (!sim_orig_mm_get_info) sim_orig_mm_get_info = (sim_mm_get_info_fn_t)(object_base + 0x8a8ce5u);
#endif

            /* 1. DataService::read hook (always verifies prologue before trampoline) */
            void *p_ds_read = dlsym(h_obj, "_ZN11DataService4readE9DM_DATAIDPv");
#if SIM_BRIDGE_IS_ZVE10
            if (!p_ds_read) p_ds_read = (void *)(object_base + 0x12e7e1u);
#endif
            if (p_ds_read &&
                sim_thumb_install_trampoline((uintptr_t)p_ds_read, (uintptr_t)sim_hook_ds_read,
                                             (void **)&sim_orig_ds_read) == 0) {
                hooked++;
            }

            /* 2. ViewManager::getModelInfo (direct patch + clean ModelManager::getModelInfo tail) */
            void *p_vm_get = dlsym(h_obj, "_ZN11ViewManager12getModelInfoEiiP9ParamListPKS0_");
#if SIM_BRIDGE_IS_ZVE10
            if (!p_vm_get) p_vm_get = (void *)(object_base + 0x8a3c71u);
#endif
            if (p_vm_get && sim_orig_mm_get_info && sim_fn_pl_add && sim_fn_prm_num && sim_fn_prm_bool) {
                sim_thumb_patch_addr((uintptr_t)p_vm_get, (uintptr_t)sim_hook_viewmgr_get_model_info);
                hooked++;
            }

            /* 3. AbstractUtilityManager::createRequestModelExecuteEvent (trampoline) */
            void *p_req_exec = dlsym(h_obj, "_ZN22AbstractUtilityManager30createRequestModelExecuteEventEimP9ParamList");
#if SIM_BRIDGE_IS_ZVE10
            if (!p_req_exec) p_req_exec = (void *)(object_base + 0x8a22a9u);
#endif
            if (p_req_exec && sim_fn_pl_get &&
                sim_thumb_install_trampoline((uintptr_t)p_req_exec, (uintptr_t)sim_hook_create_req_model_exec,
                                             (void **)&sim_orig_create_exec) == 0) {
                hooked++;
            }

#if SIM_BRIDGE_IS_ZVE10
            /* 4. Unblock stalled trunk, network, playback, setup, and streaming ModelBase vtables
             * (+0x40 UserMain, +0x44 UserAction); every entry is byte-verified in libObj.so. */
            static const sim_model_vtable_spec_t model_specs[] = {
                /* Core Shooting / Movie / Trunk */
                { 0x13bad70u, 0x6b403du, 0x13bad74u, 0x6bc399u }, /* ModelRemote (0xf5) */
                { 0x13aefc0u, 0x45d8fdu, 0x13aefc4u, 0x45dc9bu }, /* ModelBrowser (0x10) */
                { 0x13bb768u, 0x6f476fu, 0x13bb76cu, 0x6f4747u }, /* ModelScrollSinglePb (0xe9) */
                { 0x13bdac8u, 0x77bf45u, 0x13bdaccu, 0x77bf59u }, /* ModelVoiceTagRec (0x144) */
                { 0x13bd9e8u, 0x779e3du, 0x13bd9ecu, 0x779e29u }, /* ModelVoiceTagPb (0x145) */
                { 0x13b3188u, 0x5b45b9u, 0x13b318cu, 0x5b60b1u }, /* ModelFtpConnect (0x143) */
                { 0x13b9b58u, 0x669491u, 0x13b9b5cu, 0x6764d9u }, /* ModelMovieRec (0xd4/0x0e/0x10a/0x139) */
                { 0x13b9be8u, 0x67714du, 0x13b9becu, 0x6778b5u }, /* ModelMovieRecManualSub (0xd3) */
                { 0x13b2fc0u, 0x5ae0a5u, 0x13b2fc4u, 0x5ae913u }, /* ModelFocusDisplayHs (0x106) */
                { 0x13bd640u, 0x76fc05u, 0x13bd644u, 0x76fe59u }, /* ModelUsbLiveView (0xff) */
                /* Tab 2 Audio / Streaming */
                { 0x13ad760u, 0x4341e9u, 0x13ad764u, 0x4341d5u }, /* ModelAudioLevelMeter (0x9a) */
                { 0x13bd160u, 0x766ba5u, 0x13bd164u, 0x7672adu }, /* ModelStreaming (0x146) */
                { 0x13b2a28u, 0x584e29u, 0x13b2a2cu, 0x5850a1u }, /* ModelEeStreaming */
                /* Tab 3 Network / BT / WiFi / USB */
                { 0x13ad4d8u, 0x432955u, 0x13ad4dcu, 0x432f89u }, /* ModelAirplane (0xe7) */
                { 0x13bade8u, 0x6bd9e9u, 0x13badecu, 0x6bfe11u }, /* ModelRemoteAsync (0x126) */
                { 0x13ba160u, 0x689945u, 0x13ba164u, 0x689d61u }, /* ModelNetInfo (0x140) */
                { 0x13ba1d8u, 0x68d2e9u, 0x13ba1dcu, 0x690f6du }, /* ModelNetSetting (0x141) */
                { 0x13bc698u, 0x7051ddu, 0x13bc69cu, 0x7075b1u }, /* ModelSendContent (0x147) */
                { 0x13b3280u, 0x5b7fa1u, 0x13b3284u, 0x5b969du }, /* ModelFtpSetting (0x12c) */
                { 0x13bdd78u, 0x781ea1u, 0x13bdd7cu, 0x783209u }, /* ModelWifiSetting (0xe0/0x13b/0x13c) */
                { 0x13bdd10u, 0x77f2ddu, 0x13bdd14u, 0x77f1bdu }, /* ModelWifiInfo (0xdf) */
                { 0x13bdc90u, 0x77cb3du, 0x13bdc94u, 0x77e599u }, /* ModelWifiBackup (0xe2) */
                { 0x13b3450u, 0x5dc3d5u, 0x13b3454u, 0x5de6f9u }, /* ModelGeo (0x48) */
                { 0x13b3908u, 0x5e10c9u, 0x13b390cu, 0x5e16b5u }, /* ModelHandover (0xfd) */
                { 0x13bd7a0u, 0x773859u, 0x13bd7a4u, 0x773ff1u }, /* ModelUsbPower (0x84) */
                { 0x13bd728u, 0x771c95u, 0x13bd72cu, 0x7735d9u }, /* ModelUsbMtp (0x87) */
                { 0x13bd560u, 0x76d6adu, 0x13bd564u, 0x76f0b5u }, /* ModelUsbAuto (0x88) */
                { 0x13bd6c0u, 0x77018du, 0x13bd6c4u, 0x7719a1u }, /* ModelUsbMass (0x24) */
                /* Tab 4 Playback */
                { 0x13b1830u, 0x55ab85u, 0x13b1834u, 0x55dc9du }, /* ModelDelete (0x16/0x5f/0x6d/0x79) */
                { 0x13bab28u, 0x6a59a5u, 0x13bab2cu, 0x6a7c29u }, /* ModelProtect (0x37/0x62/0x6f/0x97) */
                { 0x13b4938u, 0x5f7cb9u, 0x13b493cu, 0x5f7c91u }, /* ModelIndexPb (0x15/0x60/0x63/0x90) */
                { 0x13bb410u, 0x6ea0d5u, 0x13bb414u, 0x6eb79du }, /* ModelRotate (0x14) */
                { 0x13ba848u, 0x69f5d5u, 0x13ba84cu, 0x6a13c5u }, /* ModelPbZoom (0x59) */
                { 0x13bce4cu, 0x70adbbu, 0x13bce50u, 0x70ada7u }, /* ModelSlideshow (0xb7) */
                { 0x13bb318u, 0x6e352du, 0x13bb31cu, 0x6e57b9u }, /* ModelRichSlideShow (0x21) */
                { 0x13b29c0u, 0x581e6du, 0x13b29c4u, 0x584779u }, /* ModelDpofPrint (0x8a/0x8f/0xdb) */
                { 0x13ba7d0u, 0x69e2b5u, 0x13ba7d4u, 0x69f071u }, /* ModelPbCap (0x30) */
                { 0x13b3894u, 0x5e0dd3u, 0x13b3898u, 0x5e0dbfu }, /* ModelGroupingBrowse (0x132) */
                { 0x13b118cu, 0x54961fu, 0x13b1190u, 0x5495f7u }, /* ModelContShotsPb (0x2f) */
                { 0x13bc840u, 0x70969fu, 0x13bc844u, 0x70968bu }, /* ModelSinglePb (0x1f) */
                { 0x13b30a0u, 0x5b05e5u, 0x13b30a4u, 0x5b1763u }, /* ModelFolder (0x2b) */
                { 0x13af350u, 0x460425u, 0x13af354u, 0x460411u }, /* ModelCalendar (0xd5) */
                { 0x13b46d8u, 0x5f1a09u, 0x13b46dcu, 0x5f312du }, /* ModelHistogram (0x5b) */
                /* Tab 5 Setup */
                { 0x13b0e50u, 0x53abc5u, 0x13b0e54u, 0x53b0e1u }, /* ModelCleaning (0xcc) */
                { 0x13b3120u, 0x5b1b45u, 0x13b3124u, 0x5b28e3u }, /* ModelFormat (0x17) */
                { 0x13bb238u, 0x6dc219u, 0x13bb23cu, 0x6defd9u }, /* ModelRepair (0x5e) */
                { 0x13bb488u, 0x6edbf5u, 0x13bb48cu, 0x6effddu }, /* ModelSalvage (0x19) */
                { 0x13b1750u, 0x5598a5u, 0x13b1754u, 0x55a3a9u }, /* ModelCreateFolder (0x1b) */
                { 0x13bc620u, 0x703611u, 0x13bc624u, 0x704a41u }, /* ModelSelectFolder (0x1d) */
                { 0x13bac90u, 0x6a9fc5u, 0x13bac94u, 0x6ac1e1u }, /* ModelRecRemainInfo (0x7f) */
                /* ModelClock (0x18) left native: checks NULL getObject(0x05) & persists via Bkup_SaveAll */
                { 0x13bd380u, 0x769761u, 0x13bd384u, 0x769b69u }, /* ModelTouchPanel (0xd9) */
                { 0x13adad0u, 0x43e7f1u, 0x13adad4u, 0x43f375u }, /* ModelBeep (0x05) */
                { 0x13b4c00u, 0x5fd70du, 0x13b4c04u, 0x5fe7a1u }, /* ModelIndivRecognitionEdit (0xd8) */
                { 0x13ba428u, 0x696bf1u, 0x13ba42cu, 0x696c91u }, /* ModelNeutral (0x6a) */
                { 0x13b1928u, 0x560329u, 0x13b192cu, 0x560b25u }, /* ModelDemoMoviePb (0xc1) */
                { 0x13b19a0u, 0x560ed9u, 0x13b19a4u, 0x561ad5u }, /* ModelDemoPb (0x80) */
                { 0x13bd4e0u, 0x76ced9u, 0x13bd4e4u, 0x76d469u }, /* ModelUpdateBodyVersion (0x148) */
                { 0x13b8058u, 0x62d195u, 0x13b805cu, 0x62d2f1u }, /* ModelLensVersion (0xd2) */
            };
            for (size_t i = 0; i < sizeof model_specs / sizeof model_specs[0]; ++i) {
                onstart_patched += sim_patch_model_lifecycle(&model_specs[i]);
            }
#endif

            sim_cam_notify_hook = sim_model_bridge_on_cam_notify;
            sim_fsys_sd_changed_hook = sim_model_bridge_on_sd_changed;
            __sync_or_and_fetch(&sim_ds_dirty_mask, SIM_CAM_NOTIFY_ALL);
            obj_bridge_done = 1;
            sim_tline("SIM_MODEL_BRIDGE hooked=%d onstart=%d\n", hooked, onstart_patched);
        }
    }

    if (!vw_bridge_done && views_base) {
        void *h_vw = dlopen("/usr/lib/viewUnified2.so", RTLD_LAZY | RTLD_NOLOAD);
        if (!h_vw) h_vw = dlopen("libviewUnified2.so", RTLD_LAZY | RTLD_NOLOAD);
        if (h_vw) {
            int vw_hooked = 0;
            sim_fn_set_af_status = (sim_set_bool_fn_t)dlsym(h_vw, "_ZN27CmnForUseMultipleViewStatus11setAFstatusEb");
            sim_fn_set_mov_run   = (sim_set_bool_fn_t)dlsym(h_vw, "_ZN27CmnForUseMultipleViewStatus21setMovieRunningStatusEb");
#if SIM_BRIDGE_IS_ZVE10
            if (!sim_fn_set_af_status) sim_fn_set_af_status = (sim_set_bool_fn_t)(views_base + 0x5923d5u);
            if (!sim_fn_set_mov_run)   sim_fn_set_mov_run   = (sim_set_bool_fn_t)(views_base + 0x591e35u);
            /* Hook ViewSinglePb::UserTerminate (views_base + 0x2505c5u; verified clean prologue
             * b5b0 b082 2201 4605 af00) to emit SIM_PB_EVENT close reliably on Playback exit. */
            const uint8_t *pb_term_raw = (const uint8_t *)(views_base + 0x2505c4u);
            if (pb_term_raw[0] == 0xb0u && pb_term_raw[1] == 0xb5u &&
                pb_term_raw[2] == 0x82u && pb_term_raw[3] == 0xb0u &&
                sim_thumb_install_trampoline(views_base + 0x2505c5u, (uintptr_t)sim_hook_pb_terminate,
                                             (void **)&sim_orig_pb_terminate) == 0) {
                vw_hooked++;
            }
#endif
            vw_bridge_done = 1;
            sim_tline("SIM_MODEL_BRIDGE_VW hooked=%d\n", vw_hooked);
        }
    }
}

#endif /* SIM_MODEL_DISPATCH_H */
