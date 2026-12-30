/* Host ASan + UBSan unit test suite for c-harness (common, Gen1 profiles, Gen2, Gen3). */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

/* 1. Common layer: frame_dec.c, sim_b64.h, sim_shd.c */
#include "../common/frame_dec.c"
#include "../common/sim_b64.h"
#define SIM_SHD_HOST_TEST 1
#include "../common/sim_shd.c"

/* 2. Gen1 Astra profiles, virtual camera stack & pure raster/present helpers */
#include "../common/sim_wire.h"
#include "../gen1_astra/sim_cam_stack.h"
#define SIM_CAM_SIM_HOST_TEST 1
#include "../gen1_astra/cam_sim.h"
#define SIM_INPUT_HOST_TEST 1
#include "../gen1_astra/sim_input.h"
#define SIM_MODEL_BRIDGE_HOST_TEST 1
#include "../gen1_astra/sim_model_bridge.h"
#include "../../targets/zve10/harness/model_profile.h"
#include "../../targets/a7m3/harness/model_profile.h"
#include "../../targets/a7c/harness/model_profile.h"
#include "../gen1_astra/ui-raster.h"
#include "../gen1_astra/ui-gemini-raster.h"
#include "../gen1_astra/ui-present.h"

/* 3. Gen2 BIONZ XR bridge, agent, and preload */
#define SIM_GEN2_HOST_TEST 1
#include "../gen2_bionz_xr/sim_gen2_agent.c"
#define SIM_GEN2_PRELOAD_HOST_TEST 1
#include "../gen2_bionz_xr/sim_gen2_preload.c"

/* 4. Gen3 BIONZ XR2 bridge & agent */
#define SIM_GEN3_HOST_TEST 1
#include "../gen3_bionz_xr2/sim_gen3_agent.c"

static void read_pipe_all(int rfd, char *buf, size_t cap)
{
    size_t total = 0;
    int flags = fcntl(rfd, F_GETFL, 0);
    (void)fcntl(rfd, F_SETFL, flags | O_NONBLOCK);
    while (total + 1u < cap) {
        ssize_t r = read(rfd, buf + total, cap - 1u - total);
        if (r > 0) {
            total += (size_t)r;
        } else {
            break;
        }
    }
    buf[total] = '\0';
}

/* ==================== Test 1: frame_dec.c ==================== */
static void test_frame_dec(void)
{
    /* hash_frame64: empty, aligned, unaligned, trailing bytes, sensitivity */
    uint64_t h_empty = hash_frame64(NULL, 0);
    assert(h_empty == UINT64_C(0xcbf29ce484222325));

    uint8_t sample[19];
    for (size_t i = 0; i < sizeof sample; ++i) sample[i] = (uint8_t)(i * 13u + 7u);
    uint64_t h1 = hash_frame64(sample, 16);
    uint64_t h2 = hash_frame64(sample, 16);
    assert(h1 == h2);
    uint64_t h_unaligned = hash_frame64(sample + 1, 16);
    assert(h_unaligned != h1);
    uint64_t h_trail = hash_frame64(sample, 19);
    assert(h_trail != h1);
    sample[18] ^= 1u;
    assert(hash_frame64(sample, 19) != h_trail);

    /* decode_morton_rgba4444 + decode_and_compose_rgb24 + compose_rgba4444_over_rgb24 */
    const size_t npix = 640u * 480u;
    uint8_t *fb4444 = (uint8_t *)calloc(npix, 2);
    uint8_t *rgba = (uint8_t *)calloc(npix, 4);
    uint8_t *bg = (uint8_t *)calloc(npix, 3);
    uint8_t *out_a = (uint8_t *)calloc(npix, 3);
    uint8_t *out_b = (uint8_t *)calloc(npix, 3);
    assert(fb4444 && rgba && bg && out_a && out_b);

    /* Pixel 0: transparent (a=0) -> bg passthrough */
    uint16_t p0 = 0xF000u; /* R=15,G=0,B=0,A=0 */
    /* Pixel 1: opaque green (a=15) -> fg override */
    uint16_t p1 = 0x0F0Fu; /* R=0,G=15,B=0,A=15 */
    /* Pixel 2: semi-transparent red (R=15,G=0,B=0,A=8 -> a=136) over blue bg */
    uint16_t p2 = 0xF008u;
    memcpy(fb4444 + 0, &p0, 2);
    memcpy(fb4444 + 2, &p1, 2);
    memcpy(fb4444 + 4, &p2, 2);

    bg[0] = 10; bg[1] = 20; bg[2] = 30;
    bg[3] = 40; bg[4] = 50; bg[5] = 60;
    bg[6] = 0;  bg[7] = 0;  bg[8] = 255;

    decode_morton_rgba4444(fb4444, rgba);
    assert(rgba[0] == 255 && rgba[1] == 0 && rgba[2] == 0 && rgba[3] == 0);
    assert(rgba[4] == 0 && rgba[5] == 255 && rgba[6] == 0 && rgba[7] == 255);
    assert(rgba[8] == 255 && rgba[9] == 0 && rgba[10] == 0 && rgba[11] == 136);

    decode_and_compose_rgb24(fb4444, bg, out_a);
    compose_rgba4444_over_rgb24(fb4444, bg, out_b, npix);
    assert(memcmp(out_a, out_b, npix * 3u) == 0);

    /* Pixel 0: bg */
    assert(out_a[0] == 10 && out_a[1] == 20 && out_a[2] == 30);
    /* Pixel 1: fg */
    assert(out_a[3] == 0 && out_a[4] == 255 && out_a[5] == 0);
    /* Pixel 2: blend (255*136 + 0*119)/255 = 136, B = (0*136 + 255*119)/255 = 119 */
    assert(out_a[6] == 136 && out_a[7] == 0 && out_a[8] == 119);

    free(fb4444);
    free(rgba);
    free(bg);
    free(out_a);
    free(out_b);

    /* decode_xrgb8888_to_rgba & compose_xrgb8888_to_rgb24 (LE: B,G,R,A) */
    const uint8_t xrgb[16] = {
        /* px0: B=0,G=0,R=0,A=0 -> transparent (eff a=0) */
        0x00, 0x00, 0x00, 0x00,
        /* px1: B=0x10,G=0x20,R=0x30,A=0 -> XRGB opaque (eff a=255) */
        0x10, 0x20, 0x30, 0x00,
        /* px2: B=0x00,G=0xFF,R=0x00,A=0xFF -> explicit opaque green */
        0x00, 0xFF, 0x00, 0xFF,
        /* px3: B=0x00,G=0x00,R=0xFF,A=128 -> ~50% red over bg */
        0x00, 0x00, 0xFF, 128,
    };
    uint8_t xrgba[16] = {0};
    decode_xrgb8888_to_rgba(xrgb, xrgba, 4);
    assert(xrgba[0] == 0x00 && xrgba[1] == 0x00 && xrgba[2] == 0x00 && xrgba[3] == 0x00);
    assert(xrgba[4] == 0x30 && xrgba[5] == 0x20 && xrgba[6] == 0x10 && xrgba[7] == 0xFF);
    assert(xrgba[8] == 0x00 && xrgba[9] == 0xFF && xrgba[10] == 0x00 && xrgba[11] == 0xFF);
    assert(xrgba[12] == 0xFF && xrgba[13] == 0x00 && xrgba[14] == 0x00 && xrgba[15] == 128);

    const uint8_t xbg[12] = {
        11, 22, 33,
        44, 55, 66,
        77, 88, 99,
        0,  0,  255,
    };
    uint8_t xout[12] = {0};
    compose_xrgb8888_to_rgb24(xrgb, xbg, xout, 4);
    assert(xout[0] == 11 && xout[1] == 22 && xout[2] == 33);
    assert(xout[3] == 0x30 && xout[4] == 0x20 && xout[5] == 0x10);
    assert(xout[6] == 0x00 && xout[7] == 0xFF && xout[8] == 0x00);
    assert(xout[9] == 128 && xout[10] == 0 && xout[11] == 127);

    puts("[PASS] frame_dec.c");
}

/* ==================== Test 2: sim_b64.h ==================== */
static void test_sim_b64(void)
{
    static const struct { const char *plain; const char *enc; } vecs[] = {
        {"", ""},
        {"f", "Zg=="},
        {"fo", "Zm8="},
        {"foo", "Zm9v"},
        {"foob", "Zm9vYg=="},
        {"fooba", "Zm9vYmE="},
        {"foobar", "Zm9vYmFy"},
    };
    char enc[64];
    unsigned char dec[64];
    for (size_t i = 0; i < sizeof vecs / sizeof vecs[0]; ++i) {
        size_t elen = sim_b64_encode((const unsigned char *)vecs[i].plain,
                                     strlen(vecs[i].plain), enc, sizeof enc);
        assert(elen == strlen(vecs[i].enc));
        assert(strcmp(enc, vecs[i].enc) == 0);
        ssize_t dlen = sim_b64_decode(enc, dec, sizeof dec);
        assert(dlen == (ssize_t)strlen(vecs[i].plain));
        assert(memcmp(dec, vecs[i].plain, (size_t)dlen) == 0);
    }

    /* Full 0..255 binary roundtrip */
    unsigned char bin_in[256], bin_out[256];
    char bin_b64[512];
    for (int i = 0; i < 256; ++i) bin_in[i] = (unsigned char)i;
    size_t blen = sim_b64_encode(bin_in, sizeof bin_in, bin_b64, sizeof bin_b64);
    assert(blen == 344u);
    ssize_t bdec = sim_b64_decode(bin_b64, bin_out, sizeof bin_out);
    assert(bdec == 256);
    assert(memcmp(bin_in, bin_out, 256) == 0);

    /* Whitespace around quanta allowed */
    ssize_t wlen = sim_b64_decode("  Zm9v\r\n  YmFy \t", dec, sizeof dec);
    assert(wlen == 6 && memcmp(dec, "foobar", 6) == 0);

    /* Strict rejection cases */
    static const char *bad[] = {
        "!!!", "abc", "====", "=AAA", "A===", "AA=A", "Zg==AAAA", "Zm9 v",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        assert(sim_b64_decode(bad[i], dec, sizeof dec) == -1);
    }
    /* Capacity overflow */
    assert(sim_b64_decode("Zm9vYmFy", dec, 5) == -1);
    assert(sim_b64_decode(NULL, dec, sizeof dec) == -1);

    puts("[PASS] sim_b64.h");
}

/* ==================== Test 3: sim_shd.c ==================== */
static void test_sim_shd(void)
{
    assert(strcmp(shd_basename("/usr/bin/sim-shd"), "sim-shd") == 0);
    assert(strcmp(shd_basename("pidof"), "pidof") == 0);
    assert(strcmp(shd_basename(""), "") == 0);
    assert(strcmp(shd_basename(NULL), "") == 0);

    int min_p = 0, max_p = 0;
    shd_compute_pid_range(100, 200, &min_p, &max_p);
    assert(min_p == 1 && max_p == 512);
    shd_compute_pid_range(32700, 32768, &min_p, &max_p);
    assert(min_p == 1 && max_p == 32768);
    shd_compute_pid_range(150000, 150050, &min_p, &max_p);
    assert(min_p >= 1 && max_p == 150178 && (max_p - min_p) <= 32768);

    char comm[64] = {0};
    assert(shd_read_proc_leader((int)getpid(), comm, sizeof comm) == 0);
    assert(comm[0] != '\0');
    assert(shd_read_proc_leader(0, comm, sizeof comm) == -1);

    /* socketpair read_line / write_all */
    int sv[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    assert(shd_write_all(sv[0], "42 5\r\n", 6) == 0);
    char lbuf[64] = {0};
    assert(shd_read_line(sv[1], lbuf, sizeof lbuf, 500) == 4);
    assert(strcmp(lbuf, "42 5") == 0);
    close(sv[0]);
    close(sv[1]);

    /* Real script execution in isolated temp directory */
    char tdir[] = "/tmp/sim_shd_unit_XXXXXX";
    assert(mkdtemp(tdir) != NULL);

    char sh_p[320], out_p[320], err_p[320];
    snprintf(sh_p, sizeof sh_p, "%s/.sim_sh_1.sh", tdir);
    snprintf(out_p, sizeof out_p, "%s/.sim_sh_1.out", tdir);
    snprintf(err_p, sizeof err_p, "%s/.sim_sh_1.err", tdir);

    int fd = open(sh_p, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(fd >= 0);
    const char *s1 = "echo ok_out\necho ok_err >&2\nexit 0\n";
    assert(shd_write_all(fd, s1, strlen(s1)) == 0);
    close(fd);

    assert(shd_run_script_in_dir(tdir, 1u, 5) == 0);
    char obuf[128] = {0}, ebuf[128] = {0};
    assert(shd_read_file(out_p, obuf, sizeof obuf) > 0);
    assert(shd_read_file(err_p, ebuf, sizeof ebuf) > 0);
    assert(strcmp(obuf, "ok_out\n") == 0);
    assert(strcmp(ebuf, "ok_err\n") == 0);

    /* Non-zero return code */
    snprintf(sh_p, sizeof sh_p, "%s/.sim_sh_2.sh", tdir);
    fd = open(sh_p, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(fd >= 0);
    assert(shd_write_all(fd, "exit 37\n", 8) == 0);
    close(fd);
    assert(shd_run_script_in_dir(tdir, 2u, 5) == 37);

    /* Timeout -> 124 */
    snprintf(sh_p, sizeof sh_p, "%s/.sim_sh_3.sh", tdir);
    fd = open(sh_p, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(fd >= 0);
    assert(shd_write_all(fd, "sleep 5\n", 8) == 0);
    close(fd);
    assert(shd_run_script_in_dir(tdir, 3u, 1) == 124);

    /* Cleanup temp directory */
    for (unsigned id = 1; id <= 3; ++id) {
        snprintf(sh_p, sizeof sh_p, "%s/.sim_sh_%u.sh", tdir, id); (void)unlink(sh_p);
        snprintf(out_p, sizeof out_p, "%s/.sim_sh_%u.out", tdir, id); (void)unlink(out_p);
        snprintf(err_p, sizeof err_p, "%s/.sim_sh_%u.err", tdir, id); (void)unlink(err_p);
    }
    (void)rmdir(tdir);

    puts("[PASS] sim_shd.c");
}

/* ==================== Test 4: Gen1 model_profile.h (zve10, a7m3, a7c) ==================== */
static void test_gen1_profiles(void)
{
    /* ZV-E10 */
    assert(strcmp(sim_profile_zve10.model_id, "zve10") == 0);
    assert(sim_profile_zve10.sys_get_instance == 0x616fe4u);
    assert(sim_profile_zve10.draw.offset == 0x6196b8u);
    assert(sim_profile_zve10.ui_loop_tick.offset == 0x8a6dbcu);
    assert(sim_profile_zve10.init.offset == 0x7d5bb0u);
    assert(sim_profile_zve10.exit_fn.offset == 0x7d5bd0u);
    assert(sim_profile_zve10.fill.offset == 0x7d5bf0u);
    assert(sim_profile_zve10.blit.offset == 0x7d5c80u);
    assert(sim_profile_zve10.present.offset == 0x774ef0u);
    assert(sim_profile_zve10.engine_wait.offset == 0x775120u);
    assert(sim_profile_zve10.headless_update.offset == 0x6fb28cu);
    assert(sim_profile_zve10.lz_decode.offset == 0x63e170u);
    assert(sim_profile_zve10.gemini_solid.offset == 0x848478u);
    assert(sim_profile_zve10.gemini_rect.offset == 0x848160u);
    assert(sim_profile_zve10.gemini_quad.offset == 0x847e78u);
    assert(sim_profile_zve10.gemini_line.offset == 0x8485fcu);
    assert(sim_profile_zve10.slow_clear.offset == 0x7c9ba0u);
    assert(sim_profile_zve10.rm_execute.offset == 0x775260u);
    assert(sim_profile_zve10.p_view_manager == 0x149221cu);
    assert(sim_profile_zve10.ui_wake_fd == 0x1492208u);
    assert(sim_profile_zve10.view_root_selector_to_instance == 0x41b6a8u);
    assert(sim_profile_zve10.root_vptr == 0xbacc50u);
    assert(sim_profile_zve10.owner_off == 0x154u);
    assert(sim_profile_zve10.owner_vptr == 0xbace80u);
    assert(sim_profile_zve10.open_menu_fn == 0x47de27u);
    assert(sim_profile_zve10.surface_phys_end == 0x28000000u);
    assert(SIM_ZVE10_GEMINI_FINISH_FN == 0u);
    assert(sim_profile_zve10.view_id_kind == SIM_GEN1_VIEW_ID_NUMERIC);

    /* A7M3 */
    assert(strcmp(sim_profile_a7m3.model_id, "a7m3") == 0);
    assert(sim_profile_a7m3.sys_get_instance == 0x5e5dc0u);
    assert(sim_profile_a7m3.draw.offset == 0x5e8490u);
    assert(sim_profile_a7m3.init.offset == 0x799790u);
    assert(sim_profile_a7m3.exit_fn.offset == 0x7997b0u);
    assert(sim_profile_a7m3.fill.offset == 0x7997d0u);
    assert(sim_profile_a7m3.blit.offset == 0x799860u);
    assert(sim_profile_a7m3.present.offset == 0x73a100u);
    assert(sim_profile_a7m3.engine_wait.offset == 0x73a330u);
    assert(sim_profile_a7m3.headless_update.offset == 0x6bf350u);
    assert(sim_profile_a7m3.lz_decode.offset == 0x60ec64u);
    assert(sim_profile_a7m3.gemini_solid.offset == 0x80ad58u);
    assert(sim_profile_a7m3.gemini_rect.offset == 0x80aa40u);
    assert(sim_profile_a7m3.gemini_quad.offset == 0x80a758u);
    assert(sim_profile_a7m3.gemini_line.offset == 0x80aedcu);
    assert(sim_profile_a7m3.rm_execute.offset == 0x73a470u);
    assert(sim_profile_a7m3.p_view_manager == 0x13289f4u);
    assert(sim_profile_a7m3.view_root_selector_to_instance == 0x2839a4u);
    assert(sim_profile_a7m3.root_vptr == 0x87d738u);
    assert(sim_profile_a7m3.root_page_vptr == 0x87ba90u);
    assert(sim_profile_a7m3.shoot_page_vptr == 0x878328u);
    assert(sim_profile_a7m3.owner_off == 0x124u);
    assert(sim_profile_a7m3.owner_vptr == 0x87d930u);
    assert(sim_profile_a7m3.open_menu_fn == 0x2bcfe1u);
    assert(sim_profile_a7m3.view_id_kind == SIM_GEN1_VIEW_ID_STRING);
    assert(strcmp(sim_profile_a7m3.view_root_str, "view/ROOT") == 0);
    assert(strcmp(sim_profile_a7m3.view_shoot_str, "view/STLREC") == 0);
    assert(strcmp(sim_profile_a7m3.view_close_strs[0], "@V0BA") == 0);
    assert(strcmp(sim_profile_a7m3.view_close_strs[1], "@V011") == 0);
    assert(sim_profile_a7m3.surface_phys_end == 0x40000000u);
    assert(sim_profile_a7m3.key_menu == 0x15010110u);
    assert(sim_profile_a7m3.key_enter == 0x15010060u);
    assert(sim_profile_a7m3.key_disp == 0x150101a0u);

    /* A7C */
    assert(strcmp(sim_profile_a7c.model_id, "a7c") == 0);
    assert(sim_profile_a7c.sys_get_instance == 0x617024u);
    assert(sim_profile_a7c.draw.offset == 0x6196f8u);
    assert(sim_profile_a7c.init.offset == 0x7d5cb0u);
    assert(sim_profile_a7c.exit_fn.offset == 0x7d5cd0u);
    assert(sim_profile_a7c.fill.offset == 0x7d5cf0u);
    assert(sim_profile_a7c.blit.offset == 0x7d5d80u);
    assert(sim_profile_a7c.present.offset == 0x774ff0u);
    assert(sim_profile_a7c.engine_wait.offset == 0x775220u);
    assert(sim_profile_a7c.headless_update.offset == 0x6fb360u);
    assert(sim_profile_a7c.lz_decode.offset == 0x63e1b0u);
    assert(sim_profile_a7c.gemini_solid.offset == 0x848578u);
    assert(sim_profile_a7c.gemini_rect.offset == 0x848260u);
    assert(sim_profile_a7c.gemini_quad.offset == 0x847f78u);
    assert(sim_profile_a7c.gemini_line.offset == 0x8486fcu);
    assert(sim_profile_a7c.rm_execute.offset == 0x775360u);
    assert(sim_profile_a7c.p_view_manager == 0x148d34cu);
    assert(sim_profile_a7c.view_root_selector_to_instance == 0x3ef9b8u);
    assert(sim_profile_a7c.root_vptr == 0xb17ce0u);
    assert(sim_profile_a7c.root_page_vptr == 0xb160c0u);
    assert(sim_profile_a7c.shoot_page_vptr == 0xb128f8u);
    assert(sim_profile_a7c.owner_off == 0x154u);
    assert(sim_profile_a7c.owner_vptr == 0xb17f10u);
    assert(sim_profile_a7c.open_menu_fn == 0x42fa23u);
    assert(sim_profile_a7c.view_id_kind == SIM_GEN1_VIEW_ID_NUMERIC);
    assert(sim_profile_a7c.view_root_id == 0x9cu);
    assert(sim_profile_a7c.view_shoot_id == 0xbfu);
    assert(sim_profile_a7c.view_menu_ids[0] == 0x11u);
    assert(sim_profile_a7c.view_menu_ids[1] == 0x58u);
    assert(sim_profile_a7c.view_menu_ids[2] == 0xb6u);
    assert(sim_profile_a7c.surface_phys_end == 0x40000000u);
    assert(sim_profile_a7c.key_menu == 0x150100f0u);
    assert(sim_profile_a7c.key_enter == 0x15010040u);
    assert(sim_profile_a7c.key_disp == 0x15010180u);

    /* Prologue matcher */
    uint8_t fake_hl[8] = {0xb0,0xb5,0x0c,0x46,0x86,0xb0,0x42,0x49};
    assert(sim_gen1_prologue_matches(fake_hl, sim_profile_a7m3.headless_update.prologue,
                                     sim_profile_a7m3.headless_update.prologue_mask, 8) == 1);
    assert(sim_gen1_prologue_matches(fake_hl, sim_profile_zve10.headless_update.prologue,
                                     sim_profile_zve10.headless_update.prologue_mask, 8) == 0);

    /* Pure ui-raster / ui-present sanity */
    assert(ui_div255(0) == 0 && ui_div255(255) == 1 && ui_div255(65025) == 255);
    uint32_t pres[14] = {0x20000000u, 0x20100000u, 0, 4, 0, 0x4401, 640, 480, 640, 480, 0, 0, 640, 480};
    assert(ui_present_span(pres) == UI_PRESENT_BYTES);
    pres[1] = 0x20000000u; /* overlapping -> reject */
    assert(ui_present_span(pres) == 0);

    puts("[PASS] gen1 model_profile.h (zve10, a7m3, a7c)");
}

/* ==================== Test 5: Gen2 BIONZ XR ==================== */
static void test_gen2_bridge_and_agent(void)
{
    /* Mode dial status table */
    assert(sim_gen2_mode_from_name("AUTO") == 1u);
    assert(sim_gen2_mode_from_name("p") == 3u);
    assert(sim_gen2_mode_from_name("S") == 4u);
    assert(sim_gen2_mode_from_name("A") == 5u);
    assert(sim_gen2_mode_from_name("M") == 6u);
    assert(sim_gen2_mode_from_name("MR1") == 7u);
    assert(sim_gen2_mode_from_name("MR2") == 19u);
    assert(sim_gen2_mode_from_name("MR3") == 20u);
    assert(sim_gen2_mode_from_name("INVALID") == 0u);
    assert(strcmp(sim_gen2_mode_name(19u), "MR2") == 0);
    assert(sim_gen2_mode_name(99u) == NULL);
    assert(sim_gen2_shoot_switch_from_name("still") == 1u);
    assert(sim_gen2_shoot_switch_from_name("movie") == 2u);
    assert(sim_gen2_shoot_switch_from_name("S&Q") == 3u);

    /* HOSDAP02 639,458B container + FNV-1a64 verifier */
    uint8_t *cont = (uint8_t *)calloc(1, HOSDAP02_CONTAINER_SIZE);
    assert(cont != NULL);
    for (size_t i = 0; i < HOSDAP02_DEFAULT_PAYLOAD_SIZE; ++i) {
        cont[HOSDAP02_HEADER_SIZE + i] = (uint8_t)((i * 31u + 17u) & 0xFFu);
    }
    struct hosdap02_header hdr;
    hosdap02_init_header(&hdr, 640, 480, 1280, FAST_SHM_FMT_RGBA4444,
                         cont + HOSDAP02_HEADER_SIZE, HOSDAP02_DEFAULT_PAYLOAD_SIZE,
                         77ull, 123456ull);
    memcpy(cont, &hdr, sizeof hdr);
    struct hosdap02_header parsed;
    assert(hosdap02_verify_container(cont, HOSDAP02_CONTAINER_SIZE, &parsed) == 0);
    assert(parsed.seq == 77ull && parsed.payload_size == HOSDAP02_DEFAULT_PAYLOAD_SIZE);

    /* Corrupt 1 payload byte -> FNV-1a64 must fail (-6) */
    cont[HOSDAP02_HEADER_SIZE + 500] ^= 0x80u;
    assert(hosdap02_verify_container(cont, HOSDAP02_CONTAINER_SIZE, NULL) == -6);
    /* Corrupt magic -> -2 */
    cont[0] = 'X';
    assert(hosdap02_verify_container(cont, HOSDAP02_CONTAINER_SIZE, NULL) == -2);
    free(cont);

    /* Event packers: App32 (32B), Infra20 (20B), FX30 (32B) */
    struct sim_gen2_app32_event a32;
    sim_gen2_pack_app32_key(&a32, 0x150100f0u, 1u, 1u, 1000ull);
    assert(a32.event_type == FAST_SHM_EV_KEY && a32.value == 1u);
    sim_gen2_pack_app32_dial(&a32, 0x15070040u, 1, 2u, 2000ull);
    assert(a32.value == 0x00000400u);
    sim_gen2_pack_app32_dial(&a32, 0x15070040u, -1, 3u, 3000ull);
    assert(a32.value == 0xFFFFFC00u);

    struct sim_gen2_infra20_event i20;
    sim_gen2_pack_infra20_key(&i20, 0x15010040u, 0u);
    assert(i20.press == 0u && i20.release == 1u);
    sim_gen2_pack_infra20_dial(&i20, 0x15070030u, -1);
    assert(i20.value == 0xFFFFFC00u && i20.release == 1u && i20.press == 0u);

    struct sim_gen2_fx30_event fx;
    sim_gen2_pack_fx30(&fx, 1u, 0x15070030u, SIM_GEN2_DIAL_CW, 0, 0, 9u);
    assert(sim_gen2_verify_fx30(&fx) == 1);
    fx.value ^= 1u;
    assert(sim_gen2_verify_fx30(&fx) == 0);

    /* Fast SHM ctrl + 64-slot SPSC ring full/wrap tests */
    struct fast_shm_ctrl *ctrl = (struct fast_shm_ctrl *)calloc(1, sizeof *ctrl);
    assert(ctrl != NULL);
    fast_shm_ctrl_init(ctrl, 1024, 600, FAST_SHM_FMT_XRGB8888);
    assert(fast_shm_ctrl_valid(ctrl) == 1);
    assert(fast_shm_active_osd_offset(ctrl) == FAST_SHM_OSD_SLOT0_OFF);
    ctrl->osd_active_slot = 1u;
    assert(fast_shm_active_osd_offset(ctrl) == FAST_SHM_OSD_SLOT1_OFF);

    for (uint32_t i = 0; i < 63u; ++i) {
        struct fast_shm_key_cmd cmd = { .seq = i + 1u, .event_type = FAST_SHM_EV_KEY, .code = 0x100u + i, .value = 1u };
        assert(fast_shm_ring_push(ctrl, &cmd) == 0);
    }
    struct fast_shm_key_cmd extra = { .seq = 64u, .event_type = FAST_SHM_EV_KEY, .code = 0x999u, .value = 1u };
    assert(fast_shm_ring_push(ctrl, &extra) == -1); /* ring full */

    for (uint32_t i = 0; i < 63u; ++i) {
        struct fast_shm_key_cmd out;
        assert(fast_shm_ring_pop(ctrl, &out) == 1);
        assert(out.seq == i + 1u && out.code == 0x100u + i);
    }
    struct fast_shm_key_cmd empty_out;
    assert(fast_shm_ring_pop(ctrl, &empty_out) == 0);

    /* Agent integration over pipe + SHM ring */
    int pfd[2];
    assert(pipe(pfd) == 0);
    __sync_lock_test_and_set(&sim_transport_fd, pfd[1]);
    sim_gen2_agent_reset();
    sim_gen2_agent_attach_shm(ctrl);

    struct fast_shm_key_cmd mcmd = { .seq = 1u, .event_type = FAST_SHM_EV_MODE_DIAL, .value = SIM_GEN2_MODE_MR3 };
    assert(fast_shm_ring_push(ctrl, &mcmd) == 0);
    assert(sim_gen2_agent_poll_ring() == 1);
    assert(gen2_state.mode_dial_status == 20u);
    assert(ctrl->mode_dial_status == 20u);

    sim_gen2_agent_dispatch_line("PING");
    sim_gen2_agent_dispatch_line("MODE MR1");
    sim_gen2_agent_dispatch_line("SHOOTMODE sq");
    sim_gen2_agent_dispatch_line("DIAL front -1");
    sim_gen2_agent_dispatch_line("SHM_INFO");
    sim_gen2_agent_dispatch_line("STOP");
    assert(gen2_state.running == 0);
    assert(gen2_state.mode_dial_status == 7u);
    assert(gen2_state.shoot_switch_status == 3u);
    assert(gen2_state.last_app32.value == SIM_GEN2_DIAL_CCW);

    char resp[1024];
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strstr(resp, "SIM_PONG\n") != NULL);
    assert(strstr(resp, "SIM_MODE_OK MR1 7\n") != NULL);
    assert(strstr(resp, "SIM_SHOOTMODE_OK sq 3\n") != NULL);
    assert(strstr(resp, "SIM_DIAL_OK front -1\n") != NULL);
    assert(strstr(resp, "SIM_SHM_INFO attached=1") != NULL);
    assert(strstr(resp, "SIM_STOPPED\n") != NULL);

    __sync_lock_test_and_set(&sim_transport_fd, -1);
    close(pfd[0]);
    close(pfd[1]);
    free(ctrl);

    /* Gen2 LD_PRELOAD preservation helper */
    sim_gen2_capture_plugins_from_str("/usr/lib/libsim-gen2-preload.so:/usr/lib/sim-plugins/userA.so:/usr/lib/sim-plugins/userB.so");
    char wrapped[512];
    assert(sim_gen2_build_wrapped_preload_locked("/usr/lib/fw_hook.so:/usr/lib/sim-plugins/userA.so", wrapped, sizeof wrapped) == 0);
    assert(strcmp(wrapped,
                  "/usr/lib/libsim-gen2-preload.so:/usr/lib/fw_hook.so:/usr/lib/sim-plugins/userA.so:/usr/lib/sim-plugins/userB.so") == 0);
    /* Too-small buffer rejected cleanly */
    char tiny[16];
    assert(sim_gen2_build_wrapped_preload_locked("/usr/lib/fw_hook.so", tiny, sizeof tiny) == -1);

    puts("[PASS] gen2 sim_gen2_bridge.h + agent + preload");
}

/* ==================== Test 6: Gen3 BIONZ XR2 ==================== */
static void test_gen3_bridge_and_agent(void)
{
    assert(sim_gen3_lcd_phys_valid(SIM_GEN3_LCD_PHYS_START, SIM_GEN3_LCD_BYTES) == 1);
    assert(sim_gen3_lcd_phys_valid(SIM_GEN3_LCD_PHYS_END - SIM_GEN3_LCD_BYTES, SIM_GEN3_LCD_BYTES) == 1);
    assert(sim_gen3_lcd_phys_valid(SIM_GEN3_LCD_PHYS_END - SIM_GEN3_LCD_BYTES + 1u, SIM_GEN3_LCD_BYTES) == 0);
    assert(sim_gen3_lcd_phys_valid(SIM_GEN3_LCD_PHYS_START - 4096u, SIM_GEN3_LCD_BYTES) == 0);
    assert(sim_gen3_lcd_phys_valid(SIM_GEN3_LCD_PHYS_START, 0u) == 0);

    char fline[128] = {0};
    assert(sim_gen3_format_frame_line(fline, sizeof fline, 42ull, UINT64_C(0x2F0100000), 1234u) > 0);
    uint64_t seq = 0, phys = 0;
    uint32_t draw_us = 0;
    assert(sim_gen3_parse_frame_line(fline, &seq, &phys, &draw_us) == 0);
    assert(seq == 42ull && phys == UINT64_C(0x2F0100000) && draw_us == 1234u);
    assert(sim_gen3_parse_frame_line("UI_FRAME 1 0000000000001000 0\n", &seq, &phys, &draw_us) == -2);

    char ready[192] = {0};
    assert(sim_gen3_format_ready_line(ready, sizeof ready, "a7m5") > 0);
    assert(strstr(ready, "SIM_HARNESS_READY gen3 model=a7m5 soc=CXD90201") != NULL);

    uint8_t *lcd = (uint8_t *)calloc(1, SIM_GEN3_LCD_BYTES);
    assert(lcd != NULL);
    lcd[0] = 0xFF; lcd[1] = 0x0F;
    struct sim_gen3_frame_hdr fhdr;
    sim_gen3_init_frame_hdr(&fhdr, SIM_GEN3_LCD_PHYS_START, 1ull, lcd, SIM_GEN3_LCD_BYTES);
    assert(fhdr.magic == SIM_GEN3_FRAME_MAGIC && fhdr.width == 640u && fhdr.height == 480u);
    assert(fhdr.fnv1a64 == sim_gen3_fnv1a64(lcd, SIM_GEN3_LCD_BYTES));

    /* Gen3 agent dispatch + LCD polling + common RPC FILE_PUT/FILE_GET */
    int pfd[2];
    assert(pipe(pfd) == 0);
    __sync_lock_test_and_set(&sim_transport_fd, pfd[1]);
    sim_gen3_agent_reset();
    sim_gen3_agent_attach_test_lcd(lcd, SIM_GEN3_LCD_BYTES);

    sim_gen3_agent_dispatch_line("PING");
    sim_gen3_agent_dispatch_line("LCD_INFO");
    sim_gen3_agent_dispatch_line("LCD_SET_PHYS 0x2f0100000");
    sim_gen3_agent_dispatch_line("LCD_SET_PHYS 0x1000");
    sim_gen3_agent_dispatch_line("LCD_POLL");
    sim_gen3_agent_dispatch_line("LCD_POLL"); /* unchanged */
    sim_gen3_agent_dispatch_line("FRAMES");
    sim_gen3_agent_dispatch_line("KEYIN 0x150100f0 click");
    sim_gen3_agent_dispatch_line("DIAL wheel 5");

    /* Verify common FILE_PUT + FILE_GET through Gen3 agent */
    char tdir[] = "/tmp/sim_gen3_rpc_XXXXXX";
    assert(mkdtemp(tdir) != NULL);
    char cmd[640], fpath[320];
    snprintf(fpath, sizeof fpath, "%s/test.bin", tdir);
    snprintf(cmd, sizeof cmd, "FILE_PUT_BEGIN 1 0644 %s", fpath);
    sim_gen3_agent_dispatch_line(cmd);
    sim_gen3_agent_dispatch_line("FILE_PUT_CHUNK 1 1 aGVsbG8=");
    sim_gen3_agent_dispatch_line("FILE_PUT_END 1");
    snprintf(cmd, sizeof cmd, "FILE_GET 2 %s", fpath);
    sim_gen3_agent_dispatch_line(cmd);
    sim_gen3_agent_dispatch_line("STOP");
    assert(gen3_state.running == 0);

    char resp[2048];
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strstr(resp, "SIM_PONG\n") != NULL);
    assert(strstr(resp, "SIM_LCD_INFO phys=0x2f0000000") != NULL);
    assert(strstr(resp, "SIM_LCD_PHYS_OK 0x2f0100000\n") != NULL);
    assert(strstr(resp, "SIM_ERR bad_lcd_phys\n") != NULL);
    assert(strstr(resp, "UI_FRAME 1 00000002f0100000 0\n") != NULL);
    assert(strstr(resp, "SIM_LCD_UNCHANGED 1\n") != NULL);
    assert(strstr(resp, "SIM_FRAMES 1\n") != NULL);
    assert(strstr(resp, "SIM_KEYIN_OK 0x150100f0\n") != NULL);
    assert(strstr(resp, "SIM_DIAL_OK wheel 5\n") != NULL);
    assert(strstr(resp, "SIM_PUT_DONE 1 5\n") != NULL);
    assert(strstr(resp, "SIM_GET_DATA 2 aGVsbG8=\n") != NULL);
    assert(strstr(resp, "SIM_GET_DONE 2 5\n") != NULL);
    assert(strstr(resp, "SIM_STOPPED\n") != NULL);

    (void)unlink(fpath);
    (void)rmdir(tdir);
    __sync_lock_test_and_set(&sim_transport_fd, -1);
    close(pfd[0]);
    close(pfd[1]);
    free(lcd);

    puts("[PASS] gen3 sim_gen3_bridge.h + agent + common RPC");
}

/* ==================== Test 7: Gen1 Virtual Camera Stack ==================== */
static void test_gen1_cam_stack(void)
{
    /* sim_wire_next_kv & sim_wire_parse_i32 */
    const char *cur = "  iso=800  ev_x10=-15  ";
    char k[32], v[32];
    int iv = 0;
    assert(sim_wire_next_kv(&cur, k, sizeof k, v, sizeof v) == 1);
    assert(strcmp(k, "iso") == 0 && strcmp(v, "800") == 0);
    assert(sim_wire_parse_i32(v, &iv) == 0 && iv == 800);
    assert(sim_wire_next_kv(&cur, k, sizeof k, v, sizeof v) == 1);
    assert(strcmp(k, "ev_x10") == 0 && strcmp(v, "-15") == 0);
    assert(sim_wire_parse_i32(v, &iv) == 0 && iv == -15);
    assert(sim_wire_next_kv(&cur, k, sizeof k, v, sizeof v) == 0);

    const char *bad_cur = "broken_token";
    assert(sim_wire_next_kv(&bad_cur, k, sizeof k, v, sizeof v) == -1);
    assert(sim_wire_parse_i32("12abc", &iv) == -1);
    assert(sim_wire_parse_i32("", &iv) == -1);

    /* Default E PZ 16-50mm F3.5-5.6 OSS state (aligned with host VirtualCameraStack defaults) */
    sim_cam_state_reset();
    sim_cam_state_t st;
    sim_cam_snapshot(&st);
    assert(st.exp_mode == SIM_CAM_EXP_P);
    assert(st.min_focal == 160 && st.max_focal == 500);
    assert(st.open_ap == 350 && st.min_ap == 2200);
    assert(st.focal_x10 == 160 && st.aperture_x10 == 35);
    assert(st.focus_mode == 0 && st.focus_dist_cm == 200 && st.af_locked == 0);
    assert(st.flash_mode == SIM_CAM_FLASH_AUTO && st.flash_comp_x10 == 0 && st.flash_ready == 1);
    assert(st.wb_mode == 0 && st.wb_kelvin == 5500 && st.wb_ab == 0 && st.wb_gm == 0);
    assert(st.style == 1 && st.pp == 0);

    int pfd[2];
    assert(pipe(pfd) == 0);
    __sync_lock_test_and_set(&sim_transport_fd, pfd[1]);

    /* CAM_QUERY exact core wire prefix (allows additive trailing keys) */
    char resp[4096];
    const char *exp_default =
        "SIM_CAM_STATE exp_mode=1 iso=0 shutter_num=1 shutter_den=125 aperture_x10=35 ev_x10=0 "
        "wb_mode=0 wb_kelvin=5500 wb_ab=0 wb_gm=0 style=1 pp=0 "
        "flash_mode=1 flash_comp_x10=0 flash_ready=1 focal_x10=160 focus_mode=0 focus_dist_cm=200";
    sim_cam_handle_query("");
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strncmp(resp, exp_default, strlen(exp_default)) == 0);

    /* CAM_SET all 17 keys + forward-compatible unknown key */
    const char *exp_set =
        "SIM_CAM_STATE exp_mode=4 iso=3200 shutter_num=1 shutter_den=500 aperture_x10=56 ev_x10=-10 "
        "wb_mode=7 wb_kelvin=4200 wb_ab=3 wb_gm=-2 style=11 pp=12 "
        "flash_mode=2 flash_comp_x10=15 flash_ready=1 focal_x10=350 focus_mode=2 focus_dist_cm=150";
    sim_cam_handle_set(
        "exp_mode=4 iso=3200 shutter_num=1 shutter_den=500 aperture_x10=56 ev_x10=-10 "
        "wb_mode=7 wb_kelvin=4200 wb_ab=3 wb_gm=-2 style=11 pp=12 "
        "flash_mode=2 flash_comp_x10=15 focal_x10=350 focus_mode=2 focus_dist_cm=150 future_knob=99");
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strncmp(resp, exp_set, strlen(exp_set)) == 0);
    assert(sim_cam_get_fw_exp_mode() == SIM_CAM_EXP_M);

    /* Clamping out-of-range values (low and high) */
    sim_cam_handle_set("exp_mode=99 iso=999999 shutter_num=0 shutter_den=999999 aperture_x10=1 ev_x10=-999 "
                       "wb_kelvin=100 wb_ab=99 wb_gm=-99 flash_mode=99 flash_comp_x10=99 focal_x10=99999 focus_dist_cm=1");
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strstr(resp, "exp_mode=4 iso=102400 shutter_num=1 shutter_den=32000 aperture_x10=10 ev_x10=-50") != NULL);
    assert(strstr(resp, "wb_kelvin=2500 wb_ab=9 wb_gm=-9") != NULL);
    assert(strstr(resp, "flash_mode=5 flash_comp_x10=30 flash_ready=1 focal_x10=6000 focus_mode=2 focus_dist_cm=10") != NULL);

    /* Atomic rejection on malformed CAM_SET (state must remain unchanged) */
    sim_cam_handle_set("iso=400 bad_pair_without_eq");
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_ERR bad_cam_set\n") == 0);
    sim_cam_snapshot(&st);
    assert(st.iso == 102400);

    sim_cam_handle_set("iso=not_an_int");
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_ERR bad_cam_set\n") == 0);

    /* CAM_FLASH fire / test / charge / recycle timing */
    sim_cam_state_reset();
    sim_cam_handle_set("flash_mode=0");
    read_pipe_all(pfd[0], resp, sizeof resp);

    sim_cam_handle_flash_at("fire", 1000ull);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_CAM_EVENT flash fired=0\n") == 0);

    sim_cam_handle_flash_at("test", 1000ull);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_CAM_EVENT flash fired=1\n") == 0);

    /* Still recharging at +200ms -> fired=0 */
    sim_cam_handle_flash_at("test", 1200ull);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_CAM_EVENT flash fired=0\n") == 0);

    /* Recycled at +800ms -> fired=1 */
    sim_cam_handle_flash_at("test", 1800ull);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_CAM_EVENT flash fired=1\n") == 0);

    /* Explicit charge restores flash_ready=1 */
    sim_cam_handle_flash_at("charge", 1900ull);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strstr(resp, "SIM_CAM_STATE ") != NULL && strstr(resp, "flash_ready=1") != NULL);

    sim_cam_handle_flash_at("invalid_op", 1900ull);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_ERR bad_cam_flash\n") == 0);

    /* Physical keys: S1 AF lock/release (emits locked=1 on press, locked=0 on release) */
    sim_cam_state_reset();
    sim_cam_on_key_at(SIM_CAM_KEY_SHUTTER_S1, 1, 2000ull);
    sim_cam_snapshot(&st);
    assert(st.af_locked == 1);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_CAM_EVENT af_lock locked=1 focus_dist_cm=200\n") == 0);

    sim_cam_on_key_at(SIM_CAM_KEY_SHUTTER_S1, 0, 2050ull);
    sim_cam_snapshot(&st);
    assert(st.af_locked == 0);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_CAM_EVENT af_lock locked=0 focus_dist_cm=200\n") == 0);

    /* Physical keys: S2 capture + AUTO(-1)/FILL/OFF flash logic */
    /* AUTO mode with charged strobe -> flash_fired=-1 (host AE/luma decides, strobe stays ready) */
    sim_cam_handle_set("flash_mode=1 iso=400 ev_x10=0");
    read_pipe_all(pfd[0], resp, sizeof resp);
    sim_cam_on_key_at(SIM_CAM_KEY_SHUTTER_S2, 1, 3000ull);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_CAM_EVENT capture flash_fired=-1 focal_x10=160 aperture_x10=35 shutter_num=1 shutter_den=125 iso=400\n") == 0);
    sim_cam_snapshot(&st);
    assert(st.shot_count == 1u && st.flash_ready == 1 && st.flash_fired_count == 0u);

    /* AUTO mode while strobe recharging -> flash_fired=0 */
    sim_cam_handle_flash_at("test", 3050ull);
    read_pipe_all(pfd[0], resp, sizeof resp);
    sim_cam_on_key_at(SIM_CAM_KEY_SHUTTER_S2, 1, 3100ull);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_CAM_EVENT capture flash_fired=0 focal_x10=160 aperture_x10=35 shutter_num=1 shutter_den=125 iso=400\n") == 0);

    /* FILL mode after recycle -> flash fires (=1) and discharges strobe */
    sim_cam_handle_set("flash_mode=2 iso=100");
    read_pipe_all(pfd[0], resp, sizeof resp);
    sim_cam_on_key_at(SIM_CAM_KEY_SHUTTER_S2, 1, 4000ull);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_CAM_EVENT capture flash_fired=1 focal_x10=160 aperture_x10=35 shutter_num=1 shutter_den=125 iso=100\n") == 0);

    /* Immediate S2 while flash recharging -> flash_fired=0 */
    sim_cam_on_key_at(SIM_CAM_KEY_SHUTTER_S2, 1, 4200ull);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strstr(resp, "SIM_CAM_EVENT capture flash_fired=0 ") != NULL);

    /* CAM_SHOT_SYNC: updates shot_count & flash recycle without duplicate SIM_CAM_EVENT capture */
    sim_cam_handle_shot_sync_at("flash_fired=1", 5100ull);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strstr(resp, "SIM_CAM_SHOT_SYNC_OK shots=5 flash_ready=0\n") != NULL);
    assert(strstr(resp, "SIM_CAM_EVENT capture") == NULL);

    sim_cam_handle_shot_sync_at("flash_fired=0", 6000ull);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strstr(resp, "SIM_CAM_SHOT_SYNC_OK shots=6 flash_ready=1\n") != NULL);
    assert(strstr(resp, "SIM_CAM_EVENT capture") == NULL);

    sim_cam_handle_shot_sync_at("bad_token", 6100ull);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_ERR bad_cam_shot_sync\n") == 0);

    sim_cam_snapshot(&st);
    assert(st.shot_count == 6u && st.flash_fired_count == 3u);

    /* Extended fields: shoot_mode, bg_defocus, audio_rec_level, drive_mode, metering_mode, steadyshot */
    sim_cam_handle_set("shoot_mode=2 bg_defocus=2 af_area=3 touch_af_on=1 touch_af_x=120 touch_af_y=240 "
                       "no_lens_release=0 audio_rec_level=28 drive_mode=2 metering_mode=3 steadyshot_still=2 steadyshot_movie=2");
    read_pipe_all(pfd[0], resp, sizeof resp);
    sim_cam_snapshot(&st);
    assert(st.shoot_mode == SIM_CAM_SHOOT_SQ && st.bg_defocus == 2 && st.af_area == 3);
    assert(st.touch_af_on == 1 && st.touch_af_x == 120 && st.touch_af_y == 240);
    assert(st.no_lens_release == 0 && st.audio_rec_level == 28 && st.drive_mode == 2 && st.metering_mode == 3);
    assert(st.steadyshot_still == 2 && st.steadyshot_movie == 2);

    /* Physical keys: Zoom T (0x15010200, +20) / Zoom W (0x15010210, -20) & [160, 500] clamping */
    assert(SIM_CAM_KEY_ZOOM_T == 0x15010200u && SIM_CAM_KEY_ZOOM_W == 0x15010210u);
    sim_cam_state_reset();
    sim_cam_on_key_at(SIM_CAM_KEY_ZOOM_T, 1, 5000ull);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_CAM_EVENT zoom focal_x10=180\n") == 0);
    for (int i = 0; i < 20; ++i) sim_cam_on_key_at(SIM_CAM_KEY_ZOOM_T, 1, 5010ull + (uint64_t)i);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(sim_cam_get_focal_x10() == 500);
    assert(strstr(resp, "SIM_CAM_EVENT zoom focal_x10=500\n") != NULL);

    sim_cam_on_key_at(SIM_CAM_KEY_ZOOM_W, 1, 5100ull);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_CAM_EVENT zoom focal_x10=480\n") == 0);
    for (int i = 0; i < 20; ++i) sim_cam_on_key_at(SIM_CAM_KEY_ZOOM_W, 1, 5110ull + (uint64_t)i);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(sim_cam_get_focal_x10() == 160);
    assert(strstr(resp, "SIM_CAM_EVENT zoom focal_x10=160\n") != NULL);

    __sync_lock_test_and_set(&sim_transport_fd, -1);
    close(pfd[0]);
    close(pfd[1]);
    sim_cam_state_reset();

    puts("[PASS] gen1 sim_cam_stack.h (wire, keys, flash, zoom)");
}

static void test_gemini_subpixel_and_scale(void)
{
    unsigned char dst_buf[640u * 480u * 2u];
    unsigned char src_buf[72u * 64u * 2u];
    memset(dst_buf, 0, sizeof dst_buf);
    memset(src_buf, 0, sizeof src_buf);

    /* Fill 70x60 linear RGBA4444 texture with top row bright red, rest white */
    uint16_t *s16 = (uint16_t *)src_buf;
    for (unsigned y = 0; y < 60u; ++y) {
        for (unsigned x = 0; x < 70u; ++x) {
            s16[y * 72u + x] = (y == 0u) ? 0xF00Fu : 0xFFFFu;
        }
    }

    struct ui_gemini_surface dst = {dst_buf, sizeof dst_buf, 640u, 480u, 1280u, 0u, UI_GEMINI_MORTON_BOTTOM_UP, 0u};
    struct ui_gemini_surface src = {src_buf, sizeof src_buf, 72u, 64u, 144u, 0u, UI_GEMINI_LINEAR, 1u};
    struct ui_gemini_state st = {0};
    st.viewport.x = 0; st.viewport.y = 0; st.viewport.w = 640; st.viewport.h = 480;
    st.blend_enabled = 0u; st.scissor_enabled = 0u; st.rgb_write = 1u; st.alpha_write = 1u;
    const unsigned char white[4] = {255u, 255u, 255u, 255u};
    const struct ui_gemini_rect sr = {0, 0, 70, 60};
    const struct ui_gemini_rect dr = {0, 0, 70, 60};

    /* 1. Subpixel translation with bilinear filtering (Stock ISO picker scroll case) */
    float m_sub[16] = {1.0f,0,0,0, 0,1.0f,0,0, 0,0,1.0f,0, 21.0f,161.959f,0,1.0f};
    assert(ui_gemini_rect(&dst, &src, &st, m_sub, white, &sr, &dr, UI_GEMINI_MULTIPLY) == 0);
    size_t off_top = ui_gemini_offset(&dst, 25u, 162u);
    uint16_t px_top = 0;
    memcpy(&px_top, dst_buf + off_top, 2);
    assert((px_top & 0xFu) == 0xFu && ((px_top >> 12) & 0xFu) == 0xFu);

    /* Mid-pixel shift (y=161.5) blends row 0 (red) and row 1 (white) -> partial green nibble */
    memset(dst_buf, 0, sizeof dst_buf);
    float m_mid[16] = {1.0f,0,0,0, 0,1.0f,0,0, 0,0,1.0f,0, 21.0f,161.5f,0,1.0f};
    assert(ui_gemini_rect(&dst, &src, &st, m_mid, white, &sr, &dr, UI_GEMINI_MULTIPLY) == 0);
    memcpy(&px_top, dst_buf + off_top, 2);
    assert((px_top & 0xFu) == 0xFu);           /* opaque alpha */
    assert(((px_top >> 12) & 0xFu) == 0xFu);   /* full red */
    assert(((px_top >> 8) & 0xFu) > 0u && ((px_top >> 8) & 0xFu) < 0xFu); /* blended green */

    /* 2. Positive axis-aligned scaling with bilinear filtering */
    memset(dst_buf, 0, sizeof dst_buf);
    float m_scale[16] = {1.5f,0,0,0, 0,0.75f,0,0, 0,0,1.0f,0, 10.25f,20.5f,0,1.0f};
    assert(ui_gemini_rect(&dst, &src, &st, m_scale, white, &sr, &dr, UI_GEMINI_MULTIPLY) == 0);
    size_t off_mid = ui_gemini_offset(&dst, 60u, 45u);
    uint16_t px_mid = 0;
    memcpy(&px_mid, dst_buf + off_mid, 2);
    assert(px_mid == 0xFFFFu);

    /* 3. Subpixel quad coordinates */
    float m_id[16] = {1.0f,0,0,0, 0,1.0f,0,0, 0,0,1.0f,0, 0,0,0,1.0f};
    float pts[8] = {10.5f, 20.25f, 10.5f, 80.25f, 80.5f, 80.25f, 80.5f, 20.25f};
    assert(ui_gemini_quad(&dst, &src, &st, m_id, white, &sr, pts, UI_GEMINI_MULTIPLY) == 0);

    /* 4. Reject invalid negative scale / rotation / non-axis-aligned quad */
    float m_neg[16] = {-1.0f,0,0,0, 0,1.0f,0,0, 0,0,1.0f,0, 0,0,0,1.0f};
    float m_rot[16] = {1.0f,0.5f,0,0, 0,1.0f,0,0, 0,0,1.0f,0, 0,0,0,1.0f};
    assert(ui_gemini_rect(&dst, &src, &st, m_neg, white, &sr, &dr, UI_GEMINI_MULTIPLY) != 0);
    assert(ui_gemini_rect(&dst, &src, &st, m_rot, white, &sr, &dr, UI_GEMINI_MULTIPLY) != 0);
    float pts_skew[8] = {10.0f, 20.0f, 12.0f, 80.0f, 80.0f, 80.0f, 80.0f, 20.0f};
    assert(ui_gemini_quad(&dst, &src, &st, m_id, white, &sr, pts_skew, UI_GEMINI_MULTIPLY) != 0);

    /* 5. Near-integer 1:1 snap produces exact texel output */
    memset(dst_buf, 0, sizeof dst_buf);
    float m_snap[16] = {1.0f,0,0,0, 0,1.0f,0,0, 0,0,1.0f,0, 20.0004f,100.9996f,0,1.0f};
    assert(ui_gemini_rect(&dst, &src, &st, m_snap, white, &sr, &dr, UI_GEMINI_MULTIPLY) == 0);
    uint16_t px_snap = 0;
    memcpy(&px_snap, dst_buf + ui_gemini_offset(&dst, 25u, 101u), 2);
    assert(px_snap == 0xF00Fu);

    /* 6. Translucent solid fill LUT + 8px Morton tile-row loop matches reference exactly */
    st.blend_enabled = 1u;
    const unsigned b_modes[2] = { 0x00170067u, 0x00670067u };
    const unsigned char tint[4] = { 200u, 80u, 40u, 136u };
    for (int mi = 0; mi < 2; ++mi) {
        st.blend = b_modes[mi];
        unsigned char ref_buf[640u * 480u * 2u];
        memset(dst_buf, 0, sizeof dst_buf);
        memset(ref_buf, 0, sizeof ref_buf);
        /* Seed varied background pixels across head, multiple 8px tiles, and tail */
        for (unsigned py = 10u; py < 26u; ++py) {
            for (unsigned px = 5u; px < 35u; ++px) {
                uint16_t bg = (uint16_t)(((px & 15u) << 12) | ((py & 15u) << 8) | (((px + py) & 15u) << 4) | ((px * 3u) & 15u));
                size_t off = ui_gemini_offset(&dst, px, py);
                memcpy(dst_buf + off, &bg, 2);
                memcpy(ref_buf + off, &bg, 2);
                ui_gemini_blend_srcover_np((uint16_t *)(void *)(ref_buf + off),
                                           tint[0], tint[1], tint[2], tint[3], st.blend >> 16);
            }
        }
        struct ui_gemini_rect fill_dr = { 5, 10, 30, 16 };
        assert(ui_gemini_rect(&dst, NULL, &st, m_id, tint, NULL, &fill_dr, UI_GEMINI_TEXTURE) == 0);
        for (unsigned py = 10u; py < 26u; ++py) {
            for (unsigned px = 5u; px < 35u; ++px) {
                size_t off = ui_gemini_offset(&dst, px, py);
                assert(memcmp(dst_buf + off, ref_buf + off, 2) == 0);
            }
        }
    }
    /* Solid sa=0 is no-op; sa=255 is opaque */
    const unsigned char zero_a[4] = { 255u, 0u, 0u, 0u };
    const unsigned char full_a[4] = { 0xAAu, 0xBBu, 0xCCu, 0xFFu };
    struct ui_gemini_rect tiny_dr = { 2, 2, 12, 4 };
    memset(dst_buf, 0x11, sizeof dst_buf);
    st.blend = 0x00170067u;
    assert(ui_gemini_rect(&dst, NULL, &st, m_id, zero_a, NULL, &tiny_dr, UI_GEMINI_TEXTURE) == 0);
    assert(dst_buf[ui_gemini_offset(&dst, 4u, 3u)] == 0x11u);
    assert(ui_gemini_rect(&dst, NULL, &st, m_id, full_a, NULL, &tiny_dr, UI_GEMINI_TEXTURE) == 0);
    uint16_t opq_px = 0;
    memcpy(&opq_px, dst_buf + ui_gemini_offset(&dst, 4u, 3u), 2);
    assert(opq_px == 0xABCFu);

    /* 7. Non-1:1 srcover_np / srcover_pm fast paths (nearest & bilinear) + transparent skip */
    uint16_t *s_alpha = (uint16_t *)src_buf;
    for (unsigned y = 0; y < 60u; ++y) {
        for (unsigned x = 0; x < 70u; ++x) {
            s_alpha[y * 72u + x] = (x < 35u) ? 0xF000u : 0x0F08u; /* left: a=0 with nonzero RGB, right: semi green */
        }
    }
    struct ui_gemini_surface src_nn = {src_buf, sizeof src_buf, 72u, 64u, 144u, 0u, UI_GEMINI_LINEAR, 0u};
    memset(dst_buf, 0, sizeof dst_buf);
    uint16_t bg_px = 0x00FFu;
    for (unsigned py = 0; py < 40u; ++py) {
        for (unsigned px = 0; px < 100u; ++px) {
            memcpy(dst_buf + ui_gemini_offset(&dst, px, py), &bg_px, 2);
        }
    }
    float m_nn[16] = {1.25f,0,0,0, 0,0.5f,0,0, 0,0,1.0f,0, 0.5f,0.25f,0,1.0f};
    st.blend = 0x00170067u;
    assert(ui_gemini_rect(&dst, &src_nn, &st, m_nn, white, &sr, &dr, UI_GEMINI_MULTIPLY) == 0);
    uint16_t px_skip = 0, px_blend = 0;
    memcpy(&px_skip, dst_buf + ui_gemini_offset(&dst, 10u, 10u), 2);
    memcpy(&px_blend, dst_buf + ui_gemini_offset(&dst, 60u, 10u), 2);
    assert(px_skip == bg_px); /* transparent source texel skipped */
    assert(((px_blend >> 8) & 15u) > 0u && ((px_blend >> 4) & 15u) < 15u);

    /* Bilinear srcover_np skips transparent zero-alpha region cleanly */
    struct ui_gemini_surface src_bl = src_nn;
    src_bl.filter = 1u;
    memset(dst_buf, 0, sizeof dst_buf);
    memcpy(dst_buf + ui_gemini_offset(&dst, 10u, 10u), &bg_px, 2);
    memcpy(dst_buf + ui_gemini_offset(&dst, 60u, 10u), &bg_px, 2);
    assert(ui_gemini_rect(&dst, &src_bl, &st, m_nn, white, &sr, &dr, UI_GEMINI_MULTIPLY) == 0);
    memcpy(&px_skip, dst_buf + ui_gemini_offset(&dst, 10u, 10u), 2);
    memcpy(&px_blend, dst_buf + ui_gemini_offset(&dst, 60u, 10u), 2);
    assert(px_skip == bg_px);
    assert(((px_blend >> 8) & 15u) > 0u);

    /* srcover_pm path */
    st.blend = 0x00170017u;
    memset(dst_buf, 0, sizeof dst_buf);
    assert(ui_gemini_rect(&dst, &src_nn, &st, m_nn, white, &sr, &dr, UI_GEMINI_MULTIPLY) == 0);
    memcpy(&px_blend, dst_buf + ui_gemini_offset(&dst, 60u, 10u), 2);
    assert(px_blend != 0u);

    /* A8 alpha=0 under premultiplied srcover_pm must NOT skip (RGB != 0 is additive) */
    unsigned char a8_buf[16u * 16u];
    memset(a8_buf, 0, sizeof a8_buf);
    struct ui_gemini_surface src_a8 = {a8_buf, sizeof a8_buf, 16u, 16u, 16u, 3u, UI_GEMINI_LINEAR, 1u};
    struct ui_gemini_rect sr_a8 = {0, 0, 16, 16};
    struct ui_gemini_rect dr_a8 = {0, 0, 16, 16};
    const unsigned char a8_rgb[4] = { 0xFFu, 0x00u, 0x00u, 0xFFu };
    float m_a8[16] = {1.5f,0,0,0, 0,1.5f,0,0, 0,0,1.0f,0, 0.25f,0.25f,0,1.0f};
    st.blend = 0x00170017u;
    memset(dst_buf, 0, sizeof dst_buf);
    assert(ui_gemini_rect(&dst, &src_a8, &st, m_a8, a8_rgb, &sr_a8, &dr_a8, UI_GEMINI_ALPHA_MASK) == 0);
    memcpy(&px_blend, dst_buf + ui_gemini_offset(&dst, 8u, 8u), 2);
    assert(px_blend == 0xF000u);
    src_a8.filter = 0u;
    memset(dst_buf, 0, sizeof dst_buf);
    assert(ui_gemini_rect(&dst, &src_a8, &st, m_a8, a8_rgb, &sr_a8, &dr_a8, UI_GEMINI_ALPHA_MASK) == 0);
    memcpy(&px_blend, dst_buf + ui_gemini_offset(&dst, 8u, 8u), 2);
    assert(px_blend == 0xF000u);

    /* 8. ui_gemini_line (Bresenham + Liang-Barsky clip + affine + NaN reject) */
    memset(dst_buf, 0, sizeof dst_buf);
    st.blend_enabled = 0u;
    const unsigned char red_opaque[4] = { 255u, 0u, 0u, 255u };
    assert(ui_gemini_line(&dst, &st, m_id, red_opaque, 10.0, 20.0, 50.0, 20.0) == 0);
    uint16_t lpx = 0;
    memcpy(&lpx, dst_buf + ui_gemini_offset(&dst, 30u, 20u), 2);
    assert(lpx == 0xF00Fu);
    /* Huge offscreen coords clip safely without overflow or hang */
    assert(ui_gemini_line(&dst, &st, m_id, red_opaque, -1e8, -1e8, 1e8, 1e8) == 0);
    memcpy(&lpx, dst_buf + ui_gemini_offset(&dst, 0u, 0u), 2);
    assert(lpx == 0xF00Fu);
    /* Scissor clips out pixels outside scissor rect */
    st.scissor_enabled = 1u;
    st.scissor.x = 100; st.scissor.y = 380; st.scissor.w = 20; st.scissor.h = 20; /* top-origin y=[80,100) */
    memset(dst_buf, 0, sizeof dst_buf);
    assert(ui_gemini_line(&dst, &st, m_id, red_opaque, 0.0, 90.0, 200.0, 90.0) == 0);
    memcpy(&lpx, dst_buf + ui_gemini_offset(&dst, 50u, 90u), 2);
    assert(lpx == 0u);
    memcpy(&lpx, dst_buf + ui_gemini_offset(&dst, 110u, 90u), 2);
    assert(lpx == 0xF00Fu);
    assert(ui_gemini_line(&dst, &st, m_id, red_opaque, NAN, 0.0, 10.0, 10.0) == -5);

    puts("[PASS] gen1 ui-gemini-raster.h (subpixel, scale, LUT, line, quad, guards)");
}

static void test_gpe_range_clear(void)
{
    uint32_t rec[19];
    memset(rec, 0, sizeof rec);
    rec[1] = 3u;
    rec[15] = 0x20000000u;
    rec[16] = 0x20000000u + UI_PRESENT_BYTES;
    rec[17] = 0u;
    rec[18] = 0x0f100001u;
    assert(ui_range_clear_span(rec) == UI_PRESENT_BYTES);

    unsigned char buf[16384];
    memset(buf, 0xAA, sizeof buf);
    rec[15] = 0x20312200u;
    rec[16] = 0x20312200u + sizeof buf;
    assert(ui_range_clear_span(rec) == sizeof buf);
    assert(ui_range_clear(buf, sizeof buf, rec) == 0);
    assert(buf[0] == 0u && buf[sizeof buf - 1u] == 0u);

    rec[17] = 0x12345678u;
    assert(ui_range_clear(buf, sizeof buf, rec) == 0);
    uint32_t w0 = 0u, wlast = 0u;
    memcpy(&w0, buf, 4);
    memcpy(&wlast, buf + sizeof buf - 4u, 4);
    assert(w0 == 0x12345678u && wlast == 0x12345678u);

    /* Reject malformed/out-of-bounds records */
    uint32_t bad[19];
    memcpy(bad, rec, sizeof bad); bad[1] = 2u; assert(ui_range_clear_span(bad) == 0u);
    memcpy(bad, rec, sizeof bad); bad[18] = 0u; assert(ui_range_clear_span(bad) == 0u);
    memcpy(bad, rec, sizeof bad); bad[15] = 0x20312204u; assert(ui_range_clear_span(bad) == 0u);
    memcpy(bad, rec, sizeof bad); bad[16] = 0x20316204u; assert(ui_range_clear_span(bad) == 0u);
    memcpy(bad, rec, sizeof bad); bad[15] = 0x1fffff00u; assert(ui_range_clear_span(bad) == 0u);
    memcpy(bad, rec, sizeof bad); bad[16] = 0x28000008u; assert(ui_range_clear_span(bad) == 0u);
    memcpy(bad, rec, sizeof bad); bad[16] = bad[15]; assert(ui_range_clear_span(bad) == 0u);
    memcpy(bad, rec, sizeof bad); bad[16] = bad[15] + UI_RANGE_CLEAR_MAX_BYTES + 8u;
    assert(ui_range_clear_span(bad) == 0u);

    puts("[PASS] gen1 ui-present.h (general GPE range clear & guards)");
}

static void test_gen1_fsys_glob_and_dcf_pb(void)
{
    /* Wildcard glob matching */
    assert(sim_fsys_glob_match("*.JPG", "DSC00001.JPG") == 1);
    assert(sim_fsys_glob_match("*.JPG", "dsc00002.jpg") == 1);
    assert(sim_fsys_glob_match("*.JPG", "DSC00001.PNG") == 0);
    assert(sim_fsys_glob_match("*.*", "DSC00001.JPG") == 1);
    assert(sim_fsys_glob_match("*.*", "100MSDCF") == 1);
    assert(sim_fsys_glob_match("*", "100MSDCF") == 1);
    assert(sim_fsys_glob_match("DSC0000?.JPG", "DSC00009.JPG") == 1);
    assert(sim_fsys_glob_match("DSC0000?.JPG", "DSC00010.JPG") == 0);
    /* Dotfiles and .simtmp must ALWAYS be skipped */
    assert(sim_fsys_glob_match("*", ".") == 0);
    assert(sim_fsys_glob_match("*", "..") == 0);
    assert(sim_fsys_glob_match("*", ".hidden") == 0);
    assert(sim_fsys_glob_match("*", "DSC00001.JPG.simtmp") == 0);
    assert(sim_fsys_glob_match("*.JPG", ".DSC00001.JPG") == 0);

    /* Real temp directory: sorted Fsys_FindFirst/Next + DCF photo scanner + SIM_PB_EVENT */
    char tdir[] = "/tmp/sim_sd_test_XXXXXX";
    assert(mkdtemp(tdir) != NULL);
    char d_dcim[320], d_100[320], d_101[320], fpath[384];
    snprintf(d_dcim, sizeof d_dcim, "%s/DCIM", tdir);
    snprintf(d_100, sizeof d_100, "%s/DCIM/100MSDCF", tdir);
    snprintf(d_101, sizeof d_101, "%s/DCIM/101MSDCF", tdir);
    assert(mkdir(d_dcim, 0755) == 0);
    assert(mkdir(d_100, 0755) == 0);
    assert(mkdir(d_101, 0755) == 0);

    const char *files[] = {
        "DCIM/100MSDCF/DSC00003.JPG",
        "DCIM/100MSDCF/DSC00001.JPG",
        "DCIM/100MSDCF/DSC00002.jpg",
        "DCIM/100MSDCF/.hidden.JPG",
        "DCIM/100MSDCF/DSC00004.JPG.simtmp",
        "DCIM/100MSDCF/NOTES.TXT",
        "DCIM/101MSDCF/DSC00001.JPG",
    };
    for (size_t i = 0; i < sizeof files / sizeof files[0]; ++i) {
        snprintf(fpath, sizeof fpath, "%s/%s", tdir, files[i]);
        int fd = open(fpath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        assert(fd >= 0);
        const char *body = "JPEGDATA1234";
        assert(write(fd, body, strlen(body)) == (ssize_t)strlen(body));
        close(fd);
    }

    /* Fsys_FindFirst with *.JPG wildcard -> sorted 3 entries in 100MSDCF */
    unsigned char fi[64];
    assert(sim_fsys_find_first_in_root(tdir, "B:\\DCIM\\100MSDCF\\*.JPG", 0u, fi) == 0);
    assert(strcmp(*(const char **)(fi + 0), "DSC00001.JPG") == 0);
    uint64_t fsz = 0;
    memcpy(&fsz, fi + 8, sizeof fsz);
    assert(fsz == 12ull && fi[38] == 0x20u);
    assert(sim_fsys_find_next(fi) == 0);
    assert(strcmp(*(const char **)(fi + 0), "DSC00002.jpg") == 0);
    assert(sim_fsys_find_next(fi) == 0);
    assert(strcmp(*(const char **)(fi + 0), "DSC00003.JPG") == 0);
    assert(sim_fsys_find_next(fi) == -1);

    /* DCF photo scanner + playback open/step/close wire events */
    int pfd[2];
    assert(pipe(pfd) == 0);
    __sync_lock_test_and_set(&sim_transport_fd, pfd[1]);

    sim_pb_state_t pb;
    memset(&pb, 0, sizeof pb);
    assert(sim_pb_open(&pb, tdir) == 4);
    assert(pb.active == 1 && pb.index == 3);
    assert(strcmp(pb.photos[0].rel_path, "DCIM/100MSDCF/DSC00001.JPG") == 0);
    assert(strcmp(pb.photos[1].rel_path, "DCIM/100MSDCF/DSC00002.jpg") == 0);
    assert(strcmp(pb.photos[2].rel_path, "DCIM/100MSDCF/DSC00003.JPG") == 0);
    assert(strcmp(pb.photos[3].rel_path, "DCIM/101MSDCF/DSC00001.JPG") == 0);
    assert(pb.photos[3].folder_num == 101u && pb.photos[3].file_num == 1u);

    char resp[1024];
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_PB_EVENT open idx=4 total=4 path=DCIM/101MSDCF/DSC00001.JPG\n") == 0);

    /* Next wraps 4 -> 1; Prev wraps 1 -> 4 */
    assert(sim_pb_step(&pb, +1) == 0);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_PB_EVENT show idx=1 total=4 path=DCIM/100MSDCF/DSC00001.JPG\n") == 0);

    assert(sim_pb_step(&pb, -1) == 3);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_PB_EVENT show idx=4 total=4 path=DCIM/101MSDCF/DSC00001.JPG\n") == 0);

    sim_pb_close(&pb);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(strcmp(resp, "SIM_PB_EVENT close\n") == 0);
    /* Second close is a no-op */
    sim_pb_close(&pb);
    read_pipe_all(pfd[0], resp, sizeof resp);
    assert(resp[0] == '\0');

    __sync_lock_test_and_set(&sim_transport_fd, -1);
    close(pfd[0]);
    close(pfd[1]);

    for (size_t i = 0; i < sizeof files / sizeof files[0]; ++i) {
        snprintf(fpath, sizeof fpath, "%s/%s", tdir, files[i]);
        (void)unlink(fpath);
    }
    (void)rmdir(d_100);
    (void)rmdir(d_101);
    (void)rmdir(d_dcim);
    (void)rmdir(tdir);

    puts("[PASS] gen1 cam_sim.h glob + DCF playback scanner");
}

static void test_gen1_ladders_shootmode_and_evq(void)
{
    /* 1. ISO 1/3-stop ladder (AUTO=58, 40..102400 <-> 7..41; viewUnified2.so:0xd70258) */
    assert(sim_iso_to_model(0) == 58);
    assert(sim_iso_from_model(58) == 0);
    assert(sim_iso_to_model(40) == 7 && sim_iso_from_model(7) == 40);
    assert(sim_iso_to_model(100) == 11 && sim_iso_from_model(11) == 100);
    assert(sim_iso_to_model(400) == 17 && sim_iso_from_model(17) == 400);
    assert(sim_iso_to_model(800) == 20 && sim_iso_from_model(20) == 800);
    assert(sim_iso_to_model(3200) == 26 && sim_iso_from_model(26) == 3200);
    assert(sim_iso_to_model(6400) == 29 && sim_iso_from_model(29) == 6400);
    assert(sim_iso_to_model(51200) == 38 && sim_iso_from_model(38) == 51200);
    assert(sim_iso_to_model(102400) == 41 && sim_iso_from_model(41) == 102400);
    assert(sim_iso_to_model(204800) == 41);

    /* Backup key 0x010708bf exposure dial mapping (AUTO=1, P=2, A=3, S=4, M=5) */
    assert(sim_exp_mode_to_bkup_val(SIM_CAM_EXP_AUTO) == 0x01u);
    assert(sim_exp_mode_to_bkup_val(SIM_CAM_EXP_P) == 0x02u);
    assert(sim_exp_mode_to_bkup_val(SIM_CAM_EXP_A) == 0x03u);
    assert(sim_exp_mode_to_bkup_val(SIM_CAM_EXP_S) == 0x04u);
    assert(sim_exp_mode_to_bkup_val(SIM_CAM_EXP_M) == 0x05u);

    /* 2. Aperture 1/3-stop ladder + [open_ap, min_ap] clamping */
    assert(sim_step_aperture_x10(35, +1, 350, 2200) == 40);
    assert(sim_step_aperture_x10(35, -1, 350, 2200) == 35);  /* clamped to open F3.5 */
    assert(sim_step_aperture_x10(220, +1, 350, 2200) == 220); /* clamped to min F22 */
    assert(sim_step_aperture_x10(28, -1, 140, 1600) == 25);

    /* 3. Shutter 1/3-stop ladder (slowest 30s -> fastest 1/4000s) */
    int sn = 0, sd = 0;
    sim_step_shutter(1, 125, +1, &sn, &sd);
    assert(sn == 1 && sd == 160);
    sim_step_shutter(1, 125, -1, &sn, &sd);
    assert(sn == 1 && sd == 100);
    sim_step_shutter(1, 4000, +5, &sn, &sd);
    assert(sn == 1 && sd == 4000);
    sim_step_shutter(30, 1, -5, &sn, &sd);
    assert(sn == 30 && sd == 1);

    /* 4. EV & Flash Comp 1/3-stop step conversions + Flash/Focus FW mappings */
    assert(sim_ev_x10_to_steps(0) == 0 && sim_steps_to_ev_x10(0) == 0);
    assert(sim_ev_x10_to_steps(10) == 3 && sim_steps_to_ev_x10(3) == 10);
    assert(sim_ev_x10_to_steps(-10) == -3 && sim_steps_to_ev_x10(-3) == -10);
    assert(sim_ev_x10_to_steps(3) == 1 && sim_steps_to_ev_x10(1) == 3);
    assert(sim_ev_x10_to_steps(-7) == -2 && sim_steps_to_ev_x10(-2) == -7);

    for (int fm = SIM_CAM_FLASH_OFF; fm <= SIM_CAM_FLASH_WIRELESS; ++fm) {
        assert(sim_flash_mode_from_fw(sim_flash_mode_to_fw(fm)) == fm);
    }
    for (int f = 0; f <= 3; ++f) {
        int fw_f = 0, fw_af = 0;
        sim_focus_mode_to_fw(f, &fw_f, &fw_af);
        assert(sim_focus_mode_from_fw(1, fw_f, 1, fw_af) == f);
    }

    /* 5. shoot_mode -> firmware exposure mode mapping (Still 1..4, Movie 0x1b..0x1e, S&Q 0x3e..0x41) */
    assert(sim_cam_fw_exp_mode_for_shoot(SIM_CAM_SHOOT_STILL, SIM_CAM_EXP_P) == 1);
    assert(sim_cam_fw_exp_mode_for_shoot(SIM_CAM_SHOOT_STILL, SIM_CAM_EXP_M) == 4);
    assert(sim_cam_fw_exp_mode_for_shoot(SIM_CAM_SHOOT_MOVIE, SIM_CAM_EXP_P) == 0x1b);
    assert(sim_cam_fw_exp_mode_for_shoot(SIM_CAM_SHOOT_MOVIE, SIM_CAM_EXP_M) == 0x1e);
    assert(sim_cam_fw_exp_mode_for_shoot(SIM_CAM_SHOOT_SQ, SIM_CAM_EXP_P) == 0x3e);
    assert(sim_cam_fw_exp_mode_for_shoot(SIM_CAM_SHOOT_SQ, SIM_CAM_EXP_M) == 0x41);
    int sm = -1, em = -1;
    assert(sim_cam_exp_mode_from_fw_raw(0x1d, &sm, &em) == 1 && sm == SIM_CAM_SHOOT_MOVIE && em == SIM_CAM_EXP_S);
    assert(sim_cam_exp_mode_from_fw_raw(0x41, &sm, &em) == 1 && sm == SIM_CAM_SHOOT_SQ && em == SIM_CAM_EXP_M);
    assert(sim_cam_exp_mode_from_fw_raw(0x16, &sm, &em) == 1 && sm == SIM_CAM_SHOOT_STILL && em == SIM_CAM_EXP_A);

    /* 6. DataService buffer packing (DM_DATAID 0, 1, 2, 4, 5) */
    sim_cam_state_t st = sim_cam_state_defaults;
    st.aperture_x10 = 56;
    st.shutter_num = 1;
    st.shutter_den = 500;
    st.ev_x10 = -10;
    st.af_locked = 1;
    st.focal_x10 = 330;
    unsigned char ds[64];
    uint16_t u16 = 0;
    assert(sim_ds_fill_buf(0, ds, sizeof ds, &st) == 32);
    memcpy(&u16, ds + 0x00, 2); assert(u16 == 560u);
    memcpy(&u16, ds + 0x06, 2); assert(u16 == 350u);
    memcpy(&u16, ds + 0x08, 2); assert(u16 == 2200u);
    memcpy(&u16, ds + 0x0a, 2); assert(u16 == 1u);
    assert(sim_ds_fill_buf(1, ds, sizeof ds, &st) == 32);
    memcpy(&u16, ds + 0x00, 2); assert(u16 == 1u);
    memcpy(&u16, ds + 0x02, 2); assert(u16 == 500u);
    memcpy(&u16, ds + 0x0e, 2); assert(u16 == 1u);
    assert(sim_ds_fill_buf(2, ds, sizeof ds, &st) == 32);
    memcpy(&u16, ds + 0x02, 2); assert(u16 == 2u);
    assert((int8_t)ds[0x07] == -3);
    memcpy(&u16, ds + 0x0a, 2); assert(u16 == 2u);
    assert(sim_ds_fill_buf(4, ds, sizeof ds, &st) == 64);
    assert(ds[0x00] == 1u && ds[0x1e] == 1u && ds[0x2b] == 0u);
    memcpy(&u16, ds + 0x14, 2); assert(u16 == 50u);

    /* 7. Thumb-2 prologue decoder safety checks */
    const uint8_t clean_t2[12] = {0x2d,0xe9,0xf0,0x41, 0x84,0xb0, 0x05,0x46, 0x00,0xaf, 0x00,0xbf};
    int ldr_off = -1;
    assert(sim_thumb_decode_prologue_len(clean_t2, 8u, &ldr_off) == 8 && ldr_off == -1);
    const uint8_t branch_t2[8] = {0xf0,0xb5, 0x00,0xf0,0x10,0xb8, 0x00,0xbf}; /* push + b.w */
    assert(sim_thumb_decode_prologue_len(branch_t2, 8u, &ldr_off) == -1);

    /* 8. sim_evq 256-slot capacity + consecutive touch-move coalescing + overflow */
    sim_evq_ring_t q;
    memset(&q, 0, sizeof q);
    sim_infra_ev_t down_pkt, move1, move2, up_pkt;
    memset(&down_pkt, 0, sizeof down_pkt);
    memset(&move1, 0, sizeof move1);
    memset(&move2, 0, sizeof move2);
    memset(&up_pkt, 0, sizeof up_pkt);
    down_pkt.w0 = 0x11013001u; down_pkt.w1 = 0x00100020u; down_pkt.w2 = 1u;
    move1.w0    = 0x11013001u; move1.w1    = 0x00300040u; move1.w2    = SIM_TP_MOVE_STATUS;
    move2.w0    = 0x11013001u; move2.w1    = 0x00500060u; move2.w2    = SIM_TP_MOVE_STATUS;
    up_pkt.w0   = 0x11013001u; up_pkt.w1   = 0x00500060u; up_pkt.w3   = 1u;

    assert(sim_evq_ring_push(&q, 1, NULL, &down_pkt) == 1);
    assert(sim_evq_ring_push(&q, 1, NULL, &move1) == 1);
    assert(sim_evq_ring_push(&q, 1, NULL, &move2) == 2); /* coalesced into move1 slot! */
    assert(sim_evq_ring_push(&q, 1, NULL, &up_pkt) == 1);

    sim_queued_ev_t out;
    assert(sim_evq_ring_pop(&q, &out) == 1 && out.pkt.w2 == 1u);
    assert(sim_evq_ring_pop(&q, &out) == 1 && out.pkt.w2 == SIM_TP_MOVE_STATUS && out.pkt.w1 == 0x00500060u);
    assert(sim_evq_ring_pop(&q, &out) == 1 && out.pkt.w3 == 1u);
    assert(sim_evq_ring_pop(&q, &out) == 0);

    /* Fill all 255 usable slots of 256-slot ring, then verify overflow returns -1 */
    for (unsigned i = 0; i < SIM_EVQ_CAP - 1u; ++i) {
        down_pkt.w1 = i;
        assert(sim_evq_ring_push(&q, 0, NULL, &down_pkt) == 1);
    }
    assert(sim_evq_ring_push(&q, 0, NULL, &down_pkt) == -1);

    /* 9. Auto-repeat key whitelist (arrows + zoom only; never shutter/movie/menu/c1/c2) */
    assert(sim_is_repeatable_key(0x15010050u) == 1); /* UP */
    assert(sim_is_repeatable_key(0x15010060u) == 1); /* DOWN */
    assert(sim_is_repeatable_key(0x15010070u) == 1); /* RIGHT */
    assert(sim_is_repeatable_key(0x15010080u) == 1); /* LEFT */
    assert(sim_is_repeatable_key(SIM_CAM_KEY_ZOOM_T) == 1);
    assert(sim_is_repeatable_key(SIM_CAM_KEY_ZOOM_W) == 1);
    assert(sim_is_repeatable_key(SIM_CAM_KEY_SHUTTER_S1) == 0);
    assert(sim_is_repeatable_key(SIM_CAM_KEY_SHUTTER_S2) == 0);
    assert(sim_is_repeatable_key(SIM_CAM_KEY_MOVIE) == 0);
    assert(sim_is_repeatable_key(0x150100F0u) == 0); /* MENU */
    assert(sim_is_repeatable_key(0x15010310u) == 0); /* C1 */
    assert(sim_is_repeatable_key(0x150100E0u) == 0); /* C2 */

    /* 10. Held-key repeat & watchdog poll() timeout helpers */
    assert(SIM_KEY_REPEAT_DELAY == 500ull);
    assert(SIM_KEY_REPEAT_PERIOD == 150ull);
    assert(sim_held_key_remaining_ms(0u, 1000ull, 500ull) == -1);
    assert(sim_held_key_remaining_ms(0x15010070u, 1000ull, 500ull) == 500);
    assert(sim_held_key_remaining_ms(0x15010070u, 1000ull, 1000ull) == 0);
    assert(sim_held_key_remaining_ms(0x15010070u, 1000ull, 1200ull) == 0);
    assert(sim_held_key_remaining_ms(0x15010070u, 200000ull, 0ull) == 60000);
    assert(sim_min_nonneg_timeout(-1, -1) == -1);
    assert(sim_min_nonneg_timeout(-1, 30) == 30);
    assert(sim_min_nonneg_timeout(30, -1) == 30);
    assert(sim_min_nonneg_timeout(0, 30) == 0);
    assert(sim_min_nonneg_timeout(150, 30) == 30);
    assert(sim_min_nonneg_timeout(12, 30) == 12);
    assert(sim_transport_poll_timeout_ms(-1, -1) == SIM_TRANSPORT_IDLE_POLL_MS);
    assert(sim_transport_poll_timeout_ms(-1, 30) == 30);
    assert(sim_transport_poll_timeout_ms(120, -1) == 120);
    assert(sim_transport_poll_timeout_ms(0, 30) == 0);

    puts("[PASS] gen1 ladders, shoot_mode, DataService, Thumb-2 decoder & evq coalescing");
}

int main(void)
{
    test_frame_dec();
    test_sim_b64();
    test_sim_shd();
    test_gen1_profiles();
    test_gen2_bridge_and_agent();
    test_gen3_bridge_and_agent();
    test_gen1_cam_stack();
    test_gen1_fsys_glob_and_dcf_pb();
    test_gen1_ladders_shootmode_and_evq();
    test_gemini_subpixel_and_scale();
    test_gpe_range_clear();
    puts("TEST_C_HARNESS_PASS");
    return 0;
}
