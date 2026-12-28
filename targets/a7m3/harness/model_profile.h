/* Gen1 Astra hardware & firmware offset profile for Sony A7M3 (ILCE-7M3). */
#ifndef SIM_MODEL_PROFILE_A7M3_H
#define SIM_MODEL_PROFILE_A7M3_H

#include "../../../c-harness/gen1_astra/gen1_profile_schema.h"

#define SIM_A7M3_SYS_GET_INSTANCE       0x5e5dc0u
#define SIM_A7M3_DRAW                   0x5e8490u
#define SIM_A7M3_UI_LOOP_TICK           0u
#define SIM_A7M3_INIT                   0x799790u
#define SIM_A7M3_EXIT                   0x7997b0u
#define SIM_A7M3_FILL                   0x7997d0u
#define SIM_A7M3_BLIT                   0x799860u
#define SIM_A7M3_PRESENT                0x73a100u
#define SIM_A7M3_ENGINE_WAIT            0x73a330u
#define SIM_A7M3_HEADLESS_UPDATE        0x6bf350u
#define SIM_A7M3_LZ_DECODE              0x60ec64u
#define SIM_A7M3_GEMINI_SOLID           0x80ad58u
#define SIM_A7M3_GEMINI_RECT            0x80aa40u
#define SIM_A7M3_GEMINI_QUAD            0x80a758u
#define SIM_A7M3_GEMINI_LINE            0x80aedcu
#define SIM_A7M3_SLOW_CLEAR             0u
#define SIM_A7M3_RM_EXECUTE             0x73a470u

#define SIM_A7M3_P_VIEW_MANAGER         0x13289f4u
#define SIM_A7M3_UI_WAKE_FD             0u
#define SIM_A7M3_VIEW_ROOT_SELECTOR     0x2839a4u
#define SIM_A7M3_ROOT_VPTR              0x87d738u
#define SIM_A7M3_ROOT_PAGE_VPTR         0x87ba90u
#define SIM_A7M3_SHOOT_PAGE_VPTR        0x878328u
#define SIM_A7M3_OWNER_OFF              0x124u
#define SIM_A7M3_OWNER_VPTR             0x87d930u
#define SIM_A7M3_OPEN_MENU_FN           0x2bcfe1u
#define SIM_A7M3_MENU_ENABLE_FN         0u
#define SIM_A7M3_MENU_IS_OPEN_FN        0u
#define SIM_A7M3_CLOSE_VIEW_FN          0u
#define SIM_A7M3_OPEN_VIEW_FN           0u
#define SIM_A7M3_EXPMODE_GET_OFF        0u
#define SIM_A7M3_EXPMODE_SET_OFF        0u
#define SIM_A7M3_PANEL_HINGE_OFF        0u

#define SIM_A7M3_VIEW_ROOT_STR          "view/ROOT"
#define SIM_A7M3_VIEW_SHOOT_STR         "view/STLREC"
#define SIM_A7M3_VIEW_CLOSE_STR_0       "@V0BA"
#define SIM_A7M3_VIEW_CLOSE_STR_1       "@V011"

#define SIM_A7M3_SURFACE_PHYS_START     0x20000000u
#define SIM_A7M3_SURFACE_PHYS_END       0x40000000u

#define SIM_A7M3_KEY_MENU               0x15010110u
#define SIM_A7M3_KEY_ENTER              0x15010060u
#define SIM_A7M3_KEY_DISP               0x150101a0u

static const struct sim_gen1_model_profile sim_profile_a7m3 = {
    .model_id = "a7m3",
    .sys_get_instance = SIM_A7M3_SYS_GET_INSTANCE,
    .draw            = {SIM_A7M3_DRAW,            {0xb0,0xb5,0x04,0x46,0x82,0xb0,0x00,0xaf}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .ui_loop_tick    = {SIM_A7M3_UI_LOOP_TICK,    {0}, {0}},
    .init            = {SIM_A7M3_INIT,            {0x03,0x48,0x80,0xb4,0x78,0x44,0x00,0xaf}, {0x00,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .exit_fn         = {SIM_A7M3_EXIT,            {0x03,0x48,0x80,0xb4,0x78,0x44,0x00,0xaf}, {0x00,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .fill            = {SIM_A7M3_FILL,            {0x02,0x29,0x0b,0x46,0xf0,0xb5,0x85,0xb0}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .blit            = {SIM_A7M3_BLIT,            {0x02,0x29,0x0b,0x46,0xf0,0xb5,0x85,0xb0}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .present         = {SIM_A7M3_PRESENT,         {0x2d,0xe9,0xf0,0x41,0x84,0xb0,0x05,0x46}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .engine_wait     = {SIM_A7M3_ENGINE_WAIT,     {0xf0,0xb5,0x83,0xb0,0x44,0x1e,0x00,0xaf}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .headless_update = {SIM_A7M3_HEADLESS_UPDATE, {0xb0,0xb5,0x0c,0x46,0x86,0xb0,0x00,0x49}, {0xff,0xff,0xff,0xff,0xff,0xff,0x00,0xff}},
    .lz_decode       = {SIM_A7M3_LZ_DECODE,       {0x2d,0xe9,0xf0,0x4f,0x8d,0xb0,0x00,0xaf}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .gemini_solid    = {SIM_A7M3_GEMINI_SOLID,    {0x2d,0xe9,0xf0,0x47,0x2d,0xed,0x04,0x8b}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .gemini_rect     = {SIM_A7M3_GEMINI_RECT,     {0x2d,0xe9,0xf0,0x4f,0x2d,0xed,0x06,0x8b}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .gemini_quad     = {SIM_A7M3_GEMINI_QUAD,     {0x2d,0xe9,0xf0,0x4f,0x2d,0xed,0x06,0x8b}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .gemini_line     = {SIM_A7M3_GEMINI_LINE,     {0x2d,0xe9,0xf0,0x4f,0x83,0xb0,0x02,0xaf}, {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
    .slow_clear      = {SIM_A7M3_SLOW_CLEAR,      {0}, {0}},
    .rm_execute      = {SIM_A7M3_RM_EXECUTE,      {0x2d,0xe9,0xf0,0x4f,0x87,0xb0,0x00,0x4d,0x04,0xaf,0x04,0x46},
                                                  {0xff,0xff,0xff,0xff,0xff,0xff,0x00,0xf8,0xff,0xff,0xff,0xff}},
    .p_view_manager = SIM_A7M3_P_VIEW_MANAGER,
    .ui_wake_fd = SIM_A7M3_UI_WAKE_FD,
    .view_root_selector_to_instance = SIM_A7M3_VIEW_ROOT_SELECTOR,
    .root_vptr = SIM_A7M3_ROOT_VPTR,
    .root_page_vptr = SIM_A7M3_ROOT_PAGE_VPTR,
    .shoot_page_vptr = SIM_A7M3_SHOOT_PAGE_VPTR,
    .owner_off = SIM_A7M3_OWNER_OFF,
    .owner_vptr = SIM_A7M3_OWNER_VPTR,
    .open_menu_fn = SIM_A7M3_OPEN_MENU_FN,
    .menu_enable_fn = SIM_A7M3_MENU_ENABLE_FN,
    .menu_is_open_fn = SIM_A7M3_MENU_IS_OPEN_FN,
    .close_view_fn = SIM_A7M3_CLOSE_VIEW_FN,
    .open_view_fn = SIM_A7M3_OPEN_VIEW_FN,
    .expmode_get_off = SIM_A7M3_EXPMODE_GET_OFF,
    .expmode_set_off = SIM_A7M3_EXPMODE_SET_OFF,
    .panel_hinge_off = SIM_A7M3_PANEL_HINGE_OFF,
    .view_id_kind = SIM_GEN1_VIEW_ID_STRING,
    .view_root_id = 0u,
    .view_shoot_id = 0u,
    .view_movie_id = 0u,
    .view_close_ids = {0u, 0u},
    .view_menu_ids = {0u, 0u, 0u},
    .view_root_str = SIM_A7M3_VIEW_ROOT_STR,
    .view_shoot_str = SIM_A7M3_VIEW_SHOOT_STR,
    .view_close_strs = {SIM_A7M3_VIEW_CLOSE_STR_0, SIM_A7M3_VIEW_CLOSE_STR_1},
    .surface_phys_start = SIM_A7M3_SURFACE_PHYS_START,
    .surface_phys_end = SIM_A7M3_SURFACE_PHYS_END,
    .key_menu = SIM_A7M3_KEY_MENU,
    .key_enter = SIM_A7M3_KEY_ENTER,
    .key_disp = SIM_A7M3_KEY_DISP,
};

#ifdef SIM_GEN1_SELECT_ACTIVE_PROFILE
#define SIM_GEN1_ACTIVE_PROFILE           sim_profile_a7m3
#define SIM_GEN1_MODEL_ID                 "a7m3"
#define SIM_GEN1_SYS_GET_INSTANCE         SIM_A7M3_SYS_GET_INSTANCE
#define SIM_GEN1_UI_LOOP_TICK             SIM_A7M3_UI_LOOP_TICK
#define SIM_GEN1_SLOW_CLEAR               SIM_A7M3_SLOW_CLEAR
#define SIM_GEN1_P_VIEW_MANAGER           SIM_A7M3_P_VIEW_MANAGER
#define SIM_GEN1_UI_WAKE_FD               SIM_A7M3_UI_WAKE_FD
#define SIM_GEN1_VIEW_ROOT_SELECTOR       SIM_A7M3_VIEW_ROOT_SELECTOR
#define SIM_GEN1_ROOT_VPTR                SIM_A7M3_ROOT_VPTR
#define SIM_GEN1_ROOT_PAGE_VPTR           SIM_A7M3_ROOT_PAGE_VPTR
#define SIM_GEN1_SHOOT_PAGE_VPTR          SIM_A7M3_SHOOT_PAGE_VPTR
#define SIM_GEN1_OWNER_OFF                SIM_A7M3_OWNER_OFF
#define SIM_GEN1_OWNER_VPTR               SIM_A7M3_OWNER_VPTR
#define SIM_GEN1_OPEN_MENU_FN             SIM_A7M3_OPEN_MENU_FN
#define SIM_GEN1_MENU_ENABLE_FN           SIM_A7M3_MENU_ENABLE_FN
#define SIM_GEN1_MENU_IS_OPEN_FN          SIM_A7M3_MENU_IS_OPEN_FN
#define SIM_GEN1_CLOSE_VIEW_FN            SIM_A7M3_CLOSE_VIEW_FN
#define SIM_GEN1_OPEN_VIEW_FN             SIM_A7M3_OPEN_VIEW_FN
#define SIM_GEN1_EXPMODE_GET_OFF          SIM_A7M3_EXPMODE_GET_OFF
#define SIM_GEN1_EXPMODE_SET_OFF          SIM_A7M3_EXPMODE_SET_OFF
#define SIM_GEN1_PANEL_HINGE_OFF          SIM_A7M3_PANEL_HINGE_OFF
#define SIM_GEN1_VIEW_IS_STRING           1
#define SIM_GEN1_VIEW_ROOT_STR            SIM_A7M3_VIEW_ROOT_STR
#define SIM_GEN1_VIEW_SHOOT_STR           SIM_A7M3_VIEW_SHOOT_STR
#define SIM_GEN1_VIEW_CLOSE_STR_0         SIM_A7M3_VIEW_CLOSE_STR_0
#define SIM_GEN1_VIEW_CLOSE_STR_1         SIM_A7M3_VIEW_CLOSE_STR_1
#define SIM_GEN1_SURFACE_PHYS_START       SIM_A7M3_SURFACE_PHYS_START
#define SIM_GEN1_SURFACE_PHYS_END         SIM_A7M3_SURFACE_PHYS_END
#define SIM_GEN1_GEMINI_THREAD_FN         0u
#define SIM_GEN1_GEMINI_CTX_FN            0u
#define SIM_GEN1_GEMINI_SURF_FN           0u
#define SIM_GEN1_GEMINI_TEX_VPTR          0u
#define SIM_GEN1_GEMINI_BMP_VPTR          0u
#define SIM_GEN1_GEMINI_STATE_VPTR        0u
#define SIM_GEN1_GEMINI_FINISH_FN         0u
#define SIM_GEN1_GEMINI_LOCK_FN           0u
#define SIM_GEN1_GEMINI_UNLOCK_FN         0u
#define SIM_GEN1_HEADLESS_MGR_OFF         0u
#define SIM_GEN1_HEADLESS_GATE_CB_OFF     0u
#define SIM_GEN1_HEADLESS_GATE_FN_OFF     0u
#define SIM_GEN1_HEADLESS_MGR_PTR_OFF     0u
#define SIM_GEN1_HEADLESS_SEM_OFF         0u
#define SIM_GEN1_HEADLESS_RETIRE_FN_OFF   0u
#define SIM_GEN1_SLOW_CLEAR_GL_FN         0u
#define SIM_GEN1_SLOW_CLEAR_OUTER_OFF     0u
#define SIM_GEN1_SLOW_CLEAR_OUTER_VPTR    0u
#define SIM_GEN1_SLOW_CLEAR_POST_FN       0u
#endif

#endif
