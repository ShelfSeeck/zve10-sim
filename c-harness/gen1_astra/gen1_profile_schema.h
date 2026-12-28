/* Shared Gen1 Astra (ARMv7 Cortex-A9) model profile schema.
 * Each targets/<id>/harness/model_profile.h instantiates a sim_gen1_model_profile
 * and optionally exports active SIM_GEN1_* macros when SIM_GEN1_SELECT_ACTIVE_PROFILE
 * is defined by ui-observe-gen1.c.
 */
#ifndef SIM_GEN1_PROFILE_SCHEMA_H
#define SIM_GEN1_PROFILE_SCHEMA_H

#include <stddef.h>
#include <stdint.h>

enum sim_gen1_view_id_kind {
    SIM_GEN1_VIEW_ID_NUMERIC = 0,
    SIM_GEN1_VIEW_ID_STRING  = 1,
};

struct sim_gen1_hook_spec {
    uint32_t offset;           /* 0 means hook is not present on this model */
    uint8_t  prologue[8];
    uint8_t  prologue_mask[8]; /* 0xFF = exact byte match, 0x00 = wildcard */
};

struct sim_gen1_rm_hook_spec {
    uint32_t offset;
    uint8_t  prologue[12];
    uint8_t  prologue_mask[12];
};

struct sim_gen1_model_profile {
    const char *model_id;
    uint32_t sys_get_instance;
    struct sim_gen1_hook_spec draw;
    struct sim_gen1_hook_spec ui_loop_tick;
    struct sim_gen1_hook_spec init;
    struct sim_gen1_hook_spec exit_fn;
    struct sim_gen1_hook_spec fill;
    struct sim_gen1_hook_spec blit;
    struct sim_gen1_hook_spec present;
    struct sim_gen1_hook_spec engine_wait;
    struct sim_gen1_hook_spec headless_update;
    struct sim_gen1_hook_spec lz_decode;
    struct sim_gen1_hook_spec gemini_solid;
    struct sim_gen1_hook_spec gemini_rect;
    struct sim_gen1_hook_spec gemini_quad;
    struct sim_gen1_hook_spec gemini_line;
    struct sim_gen1_hook_spec slow_clear;
    struct sim_gen1_rm_hook_spec rm_execute;

    /* libObj.so & viewUnified2.so metadata */
    uint32_t p_view_manager;
    uint32_t ui_wake_fd;
    uint32_t view_root_selector_to_instance;
    uint32_t root_vptr;
    uint32_t root_page_vptr;
    uint32_t shoot_page_vptr;
    uint32_t owner_off;
    uint32_t owner_vptr;
    uint32_t open_menu_fn;
    uint32_t menu_enable_fn;
    uint32_t menu_is_open_fn;
    uint32_t close_view_fn;
    uint32_t open_view_fn;
    uint32_t expmode_get_off;
    uint32_t expmode_set_off;
    uint32_t panel_hinge_off;

    /* View IDs (numeric or string) */
    uint32_t view_id_kind;
    uint32_t view_root_id;
    uint32_t view_shoot_id;
    uint32_t view_movie_id;
    uint32_t view_close_ids[2];
    uint32_t view_menu_ids[3];
    const char *view_root_str;
    const char *view_shoot_str;
    const char *view_close_strs[2];

    /* Physical surface bounds */
    uint32_t surface_phys_start;
    uint32_t surface_phys_end;

    /* Verified hardware keycodes */
    uint32_t key_menu;
    uint32_t key_enter;
    uint32_t key_disp;
};

static inline int sim_gen1_prologue_matches(const uint8_t *actual,
                                            const uint8_t *expected,
                                            const uint8_t *mask,
                                            size_t len)
{
    if (!actual || !expected || !mask) return 0;
    for (size_t i = 0; i < len; ++i) {
        if (((actual[i] ^ expected[i]) & mask[i]) != 0u) return 0;
    }
    return 1;
}

#endif
