/* Gen1 Astra hardware & firmware offset profile for Sony ZV-E10 (FW 2.03). */
#ifndef SIM_MODEL_PROFILE_ZVE10_H
#define SIM_MODEL_PROFILE_ZVE10_H

#include "../../../c-harness/gen1_astra/gen1_profile_schema.h"

#define SIM_ZVE10_SYS_GET_INSTANCE       0x616fe4u
#define SIM_ZVE10_DRAW                   0x6196b8u
#define SIM_ZVE10_UI_LOOP_TICK           0x8a6dbcu
#define SIM_ZVE10_INIT                   0x7d5bb0u
#define SIM_ZVE10_EXIT                   0x7d5bd0u
#define SIM_ZVE10_FILL                   0x7d5bf0u
#define SIM_ZVE10_BLIT                   0x7d5c80u
#define SIM_ZVE10_PRESENT                0x774ef0u
#define SIM_ZVE10_ENGINE_WAIT            0x775120u
#define SIM_ZVE10_HEADLESS_UPDATE        0x6fb28cu
#define SIM_ZVE10_LZ_DECODE              0x63e170u
#define SIM_ZVE10_GEMINI_SOLID           0x848478u
#define SIM_ZVE10_GEMINI_RECT            0x848160u
#define SIM_ZVE10_GEMINI_QUAD            0x847e78u
#define SIM_ZVE10_GEMINI_LINE            0x8485fcu
#define SIM_ZVE10_SLOW_CLEAR             0x7c9ba0u
#define SIM_ZVE10_RM_EXECUTE             0x775260u

#define SIM_ZVE10_P_VIEW_MANAGER         0x149221cu
#define SIM_ZVE10_UI_WAKE_FD             0x1492208u
#define SIM_ZVE10_VIEW_ROOT_SELECTOR     0x41b6a8u
#define SIM_ZVE10_ROOT_VPTR              0xbacc50u
#define SIM_ZVE10_ROOT_PAGE_VPTR         0u
#define SIM_ZVE10_SHOOT_PAGE_VPTR        0u
#define SIM_ZVE10_OWNER_OFF              0x154u
#define SIM_ZVE10_OWNER_VPTR             0xbace80u
#define SIM_ZVE10_OPEN_MENU_FN           0x47de27u
#define SIM_ZVE10_MENU_ENABLE_FN         0x590f35u
#define SIM_ZVE10_MENU_IS_OPEN_FN        0x5910b5u
#define SIM_ZVE10_CLOSE_VIEW_FN          0x41a7d9u
#define SIM_ZVE10_OPEN_VIEW_FN           0x41a7b1u
#define SIM_ZVE10_EXPMODE_GET_OFF        0x44121cu
#define SIM_ZVE10_EXPMODE_SET_OFF        0x4412b0u
#define SIM_ZVE10_PANEL_HINGE_OFF        0x5d3e98u

#define SIM_ZVE10_VIEW_ROOT_ID           0xa3u
#define SIM_ZVE10_VIEW_SHOOT_ID          0xc3u
#define SIM_ZVE10_VIEW_MOVIE_ID          0x7bu
#define SIM_ZVE10_VIEW_CLOSE_ID_0        0xa4u
#define SIM_ZVE10_VIEW_CLOSE_ID_1        0x34u
#define SIM_ZVE10_VIEW_MENU_ID_0         0x11u
#define SIM_ZVE10_VIEW_MENU_ID_1         0x5au
#define SIM_ZVE10_VIEW_MENU_ID_2         0xbau

#define SIM_ZVE10_SURFACE_PHYS_START     0x20000000u
#define SIM_ZVE10_SURFACE_PHYS_END       0x28000000u

#define SIM_ZVE10_KEY_MENU               0x150100f0u
#define SIM_ZVE10_KEY_ENTER              0x15010040u
#define SIM_ZVE10_KEY_DISP               0x15010050u

/* Internal libObj.so helpers for Gemini CPU backend, headless commit gate, and slow clear */
#define SIM_ZVE10_GEMINI_THREAD_FN       0x7bbb31u
#define SIM_ZVE10_GEMINI_CTX_FN          0x7bbbe1u
#define SIM_ZVE10_GEMINI_SURF_FN         0x7bbc21u
#define SIM_ZVE10_GEMINI_TEX_VPTR        0x13bf150u
#define SIM_ZVE10_GEMINI_BMP_VPTR        0x13ba5a0u
#define SIM_ZVE10_GEMINI_STATE_VPTR      0x13bf2e0u
#define SIM_ZVE10_GEMINI_FINISH_FN       0x7c0d31u
#define SIM_ZVE10_GEMINI_LOCK_FN         0x69b901u
#define SIM_ZVE10_GEMINI_UNLOCK_FN       0x69b29du

#define SIM_ZVE10_HEADLESS_MGR_OFF       0x145d0f0u
#define SIM_ZVE10_HEADLESS_GATE_CB_OFF   0x145dbc0u
#define SIM_ZVE10_HEADLESS_GATE_FN_OFF   0x6f6cf7u
#define SIM_ZVE10_HEADLESS_MGR_PTR_OFF   0x145dbb8u
#define SIM_ZVE10_HEADLESS_SEM_OFF       0x145dbc4u
#define SIM_ZVE10_HEADLESS_RETIRE_FN_OFF 0x6fafb9u

#define SIM_ZVE10_SLOW_CLEAR_GL_FN       0x7bbb41u
#define SIM_ZVE10_SLOW_CLEAR_OUTER_OFF   0x145cbc8u
#define SIM_ZVE10_SLOW_CLEAR_OUTER_VPTR  0x13bf558u
#define SIM_ZVE10_SLOW_CLEAR_POST_FN     0x791e91u

static const struct sim_gen1_model_profile sim_profile_zve10 = {
    .model_id = "zve10",
    .sys_get_instance = SIM_ZVE10_SYS_GET_INSTANCE,
    .draw            = {SIM_ZVE10_DRAW,            {0xb0,0xb5,0x04,0x46,0x82,0xb0,0x00,0xaf}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .ui_loop_tick    = {SIM_ZVE10_UI_LOOP_TICK,    {0x98,0xb5,0x04,0x46,0x00,0xaf,0x80,0x68}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .init            = {SIM_ZVE10_INIT,            {0x03,0x48,0x80,0xb4,0x78,0x44,0x00,0xaf}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .exit_fn         = {SIM_ZVE10_EXIT,            {0x03,0x48,0x80,0xb4,0x78,0x44,0x00,0xaf}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .fill            = {SIM_ZVE10_FILL,            {0x02,0x29,0x0b,0x46,0xf0,0xb5,0x85,0xb0}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .blit            = {SIM_ZVE10_BLIT,            {0x02,0x29,0x0b,0x46,0xf0,0xb5,0x85,0xb0}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .present         = {SIM_ZVE10_PRESENT,         {0x2d,0xe9,0xf0,0x41,0x84,0xb0,0x05,0x46}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .engine_wait     = {SIM_ZVE10_ENGINE_WAIT,     {0xf0,0xb5,0x83,0xb0,0x44,0x1e,0x00,0xaf}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .headless_update = {SIM_ZVE10_HEADLESS_UPDATE, {0xb0,0xb5,0x0c,0x46,0x86,0xb0,0x1c,0x49}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .lz_decode       = {SIM_ZVE10_LZ_DECODE,       {0x2d,0xe9,0xf0,0x4f,0x8d,0xb0,0x00,0xaf}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .gemini_solid    = {SIM_ZVE10_GEMINI_SOLID,    {0x2d,0xe9,0xf0,0x47,0x2d,0xed,0x04,0x8b}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .gemini_rect     = {SIM_ZVE10_GEMINI_RECT,     {0x2d,0xe9,0xf0,0x4f,0x2d,0xed,0x06,0x8b}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .gemini_quad     = {SIM_ZVE10_GEMINI_QUAD,     {0x2d,0xe9,0xf0,0x4f,0x2d,0xed,0x06,0x8b}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .gemini_line     = {SIM_ZVE10_GEMINI_LINE,     {0x2d,0xe9,0xf0,0x4f,0x83,0xb0,0x02,0xaf}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .slow_clear      = {SIM_ZVE10_SLOW_CLEAR,      {0x2d,0xe9,0xf0,0x4f,0x2d,0xed,0x02,0x8b}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .rm_execute      = {SIM_ZVE10_RM_EXECUTE,      {0x2d,0xe9,0xf0,0x4f,0x87,0xb0,0xc6,0x4d,0x04,0xaf,0x04,0x46},
                                                   {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .p_view_manager = SIM_ZVE10_P_VIEW_MANAGER,
    .ui_wake_fd = SIM_ZVE10_UI_WAKE_FD,
    .view_root_selector_to_instance = SIM_ZVE10_VIEW_ROOT_SELECTOR,
    .root_vptr = SIM_ZVE10_ROOT_VPTR,
    .root_page_vptr = SIM_ZVE10_ROOT_PAGE_VPTR,
    .shoot_page_vptr = SIM_ZVE10_SHOOT_PAGE_VPTR,
    .owner_off = SIM_ZVE10_OWNER_OFF,
    .owner_vptr = SIM_ZVE10_OWNER_VPTR,
    .open_menu_fn = SIM_ZVE10_OPEN_MENU_FN,
    .menu_enable_fn = SIM_ZVE10_MENU_ENABLE_FN,
    .menu_is_open_fn = SIM_ZVE10_MENU_IS_OPEN_FN,
    .close_view_fn = SIM_ZVE10_CLOSE_VIEW_FN,
    .open_view_fn = SIM_ZVE10_OPEN_VIEW_FN,
    .expmode_get_off = SIM_ZVE10_EXPMODE_GET_OFF,
    .expmode_set_off = SIM_ZVE10_EXPMODE_SET_OFF,
    .panel_hinge_off = SIM_ZVE10_PANEL_HINGE_OFF,
    .view_id_kind = SIM_GEN1_VIEW_ID_NUMERIC,
    .view_root_id = SIM_ZVE10_VIEW_ROOT_ID,
    .view_shoot_id = SIM_ZVE10_VIEW_SHOOT_ID,
    .view_movie_id = SIM_ZVE10_VIEW_MOVIE_ID,
    .view_close_ids = {SIM_ZVE10_VIEW_CLOSE_ID_0, SIM_ZVE10_VIEW_CLOSE_ID_1},
    .view_menu_ids = {SIM_ZVE10_VIEW_MENU_ID_0, SIM_ZVE10_VIEW_MENU_ID_1, SIM_ZVE10_VIEW_MENU_ID_2},
    .view_root_str = NULL,
    .view_shoot_str = NULL,
    .view_close_strs = {NULL, NULL},
    .surface_phys_start = SIM_ZVE10_SURFACE_PHYS_START,
    .surface_phys_end = SIM_ZVE10_SURFACE_PHYS_END,
    .key_menu = SIM_ZVE10_KEY_MENU,
    .key_enter = SIM_ZVE10_KEY_ENTER,
    .key_disp = SIM_ZVE10_KEY_DISP,
};

#ifdef SIM_GEN1_SELECT_ACTIVE_PROFILE
#define SIM_GEN1_ACTIVE_PROFILE           sim_profile_zve10
#define SIM_GEN1_MODEL_ID                 "zve10"
#define SIM_GEN1_SYS_GET_INSTANCE         SIM_ZVE10_SYS_GET_INSTANCE
#define SIM_GEN1_UI_LOOP_TICK             SIM_ZVE10_UI_LOOP_TICK
#define SIM_GEN1_SLOW_CLEAR               SIM_ZVE10_SLOW_CLEAR
#define SIM_GEN1_P_VIEW_MANAGER           SIM_ZVE10_P_VIEW_MANAGER
#define SIM_GEN1_UI_WAKE_FD               SIM_ZVE10_UI_WAKE_FD
#define SIM_GEN1_VIEW_ROOT_SELECTOR       SIM_ZVE10_VIEW_ROOT_SELECTOR
#define SIM_GEN1_ROOT_VPTR                SIM_ZVE10_ROOT_VPTR
#define SIM_GEN1_ROOT_PAGE_VPTR           SIM_ZVE10_ROOT_PAGE_VPTR
#define SIM_GEN1_SHOOT_PAGE_VPTR          SIM_ZVE10_SHOOT_PAGE_VPTR
#define SIM_GEN1_OWNER_OFF                SIM_ZVE10_OWNER_OFF
#define SIM_GEN1_OWNER_VPTR               SIM_ZVE10_OWNER_VPTR
#define SIM_GEN1_OPEN_MENU_FN             SIM_ZVE10_OPEN_MENU_FN
#define SIM_GEN1_MENU_ENABLE_FN           SIM_ZVE10_MENU_ENABLE_FN
#define SIM_GEN1_MENU_IS_OPEN_FN          SIM_ZVE10_MENU_IS_OPEN_FN
#define SIM_GEN1_CLOSE_VIEW_FN            SIM_ZVE10_CLOSE_VIEW_FN
#define SIM_GEN1_OPEN_VIEW_FN             SIM_ZVE10_OPEN_VIEW_FN
#define SIM_GEN1_EXPMODE_GET_OFF          SIM_ZVE10_EXPMODE_GET_OFF
#define SIM_GEN1_EXPMODE_SET_OFF          SIM_ZVE10_EXPMODE_SET_OFF
#define SIM_GEN1_PANEL_HINGE_OFF          SIM_ZVE10_PANEL_HINGE_OFF
#define SIM_GEN1_VIEW_IS_STRING           0
#define SIM_GEN1_VIEW_ROOT_ID             SIM_ZVE10_VIEW_ROOT_ID
#define SIM_GEN1_VIEW_SHOOT_ID            SIM_ZVE10_VIEW_SHOOT_ID
#define SIM_GEN1_VIEW_MOVIE_ID            SIM_ZVE10_VIEW_MOVIE_ID
#define SIM_GEN1_VIEW_CLOSE_ID_0          SIM_ZVE10_VIEW_CLOSE_ID_0
#define SIM_GEN1_VIEW_CLOSE_ID_1          SIM_ZVE10_VIEW_CLOSE_ID_1
#define SIM_GEN1_VIEW_MENU_ID_0           SIM_ZVE10_VIEW_MENU_ID_0
#define SIM_GEN1_VIEW_MENU_ID_1           SIM_ZVE10_VIEW_MENU_ID_1
#define SIM_GEN1_VIEW_MENU_ID_2           SIM_ZVE10_VIEW_MENU_ID_2
#define SIM_GEN1_SURFACE_PHYS_START       SIM_ZVE10_SURFACE_PHYS_START
#define SIM_GEN1_SURFACE_PHYS_END         SIM_ZVE10_SURFACE_PHYS_END
#define SIM_GEN1_GEMINI_THREAD_FN         SIM_ZVE10_GEMINI_THREAD_FN
#define SIM_GEN1_GEMINI_CTX_FN            SIM_ZVE10_GEMINI_CTX_FN
#define SIM_GEN1_GEMINI_SURF_FN           SIM_ZVE10_GEMINI_SURF_FN
#define SIM_GEN1_GEMINI_TEX_VPTR          SIM_ZVE10_GEMINI_TEX_VPTR
#define SIM_GEN1_GEMINI_BMP_VPTR          SIM_ZVE10_GEMINI_BMP_VPTR
#define SIM_GEN1_GEMINI_STATE_VPTR        SIM_ZVE10_GEMINI_STATE_VPTR
#define SIM_GEN1_GEMINI_FINISH_FN         SIM_ZVE10_GEMINI_FINISH_FN
#define SIM_GEN1_GEMINI_LOCK_FN           SIM_ZVE10_GEMINI_LOCK_FN
#define SIM_GEN1_GEMINI_UNLOCK_FN         SIM_ZVE10_GEMINI_UNLOCK_FN
#define SIM_GEN1_HEADLESS_MGR_OFF         SIM_ZVE10_HEADLESS_MGR_OFF
#define SIM_GEN1_HEADLESS_GATE_CB_OFF     SIM_ZVE10_HEADLESS_GATE_CB_OFF
#define SIM_GEN1_HEADLESS_GATE_FN_OFF     SIM_ZVE10_HEADLESS_GATE_FN_OFF
#define SIM_GEN1_HEADLESS_MGR_PTR_OFF     SIM_ZVE10_HEADLESS_MGR_PTR_OFF
#define SIM_GEN1_HEADLESS_SEM_OFF         SIM_ZVE10_HEADLESS_SEM_OFF
#define SIM_GEN1_HEADLESS_RETIRE_FN_OFF   SIM_ZVE10_HEADLESS_RETIRE_FN_OFF
#define SIM_GEN1_SLOW_CLEAR_GL_FN         SIM_ZVE10_SLOW_CLEAR_GL_FN
#define SIM_GEN1_SLOW_CLEAR_OUTER_OFF     SIM_ZVE10_SLOW_CLEAR_OUTER_OFF
#define SIM_GEN1_SLOW_CLEAR_OUTER_VPTR    SIM_ZVE10_SLOW_CLEAR_OUTER_VPTR
#define SIM_GEN1_SLOW_CLEAR_POST_FN       SIM_ZVE10_SLOW_CLEAR_POST_FN
#endif

#endif
