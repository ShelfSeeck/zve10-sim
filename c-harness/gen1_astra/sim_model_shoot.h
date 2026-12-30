/* Gen1 Astra Shooting / Still / Movie / Audio ModelManager get and execute handlers. */
#ifndef SIM_MODEL_SHOOT_H
#define SIM_MODEL_SHOOT_H

static int sim_get_model_media(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id;
    if (info_id == 0x00) {
        /* ModelMedia media type & slot lists (libObj.so:0x636c54..0x636ca4):
         * key 0x103[0]=1 (SD card in slot 1), 0x103[1]=0 (slot 2 empty). */
        static const uint32_t slot1_on[2] = { 1u, 0u };
        static const uint32_t zeros[2]    = { 0u, 0u };
        sim_pl_add_numlist(out, 0x100u, slot1_on, 2);
        sim_pl_add_numlist(out, 0x101u, zeros, 2);
        sim_pl_add_numlist(out, 0x102u, zeros, 2);
        sim_pl_add_numlist(out, 0x103u, slot1_on, 2);
        sim_pl_add_numlist(out, 0x104u, zeros, 2);
        sim_pl_add_numlist(out, 0x107u, zeros, 2);
        sim_pl_add_numlist(out, 0x108u, zeros, 2);
        return 1;
    }
    if (info_id == 0x40) {
        int32_t slot = 1;
        if (!sim_pl_get_num(in, 0x12000001u, &slot)) {
            (void)sim_pl_get_num(in, 0x00120001u, &slot);
        }
        sim_pl_add_bool(out, 0x40u, (slot == 1) ? 1u : 0u);
        return 1;
    }
    if (info_id == 0x41) {
        sim_pl_add_bool(out, 0x41u, 1u);
        return 1;
    }
    if (info_id == 0x02) {
        sim_pl_add_bool(out, 0x105u, 0u);
        return 1;
    }
    if (info_id == 0x4a) {
        sim_pl_add_num(out, 0x12000001u, 1);
        return 1;
    }
    if (info_id == 0x4f) {
        /* ModelMediaBase::GetInfo(0x4f) (libObj.so:0x3d199a): 16-byte PrmBinary(0x53) = {total, free}. */
        int32_t slot = 1;
        if (!sim_pl_get_num(in, 0x12000001u, &slot)) {
            (void)sim_pl_get_num(in, 0x00120001u, &slot);
        }
        uint64_t cap[2] = { 0ull, 0ull };
        if (slot == 1) {
            uint32_t total_cl = 1048576u, free_cl = 983040u, spc = 64u, bps = 512u;
            sim_fsys_compute_sd_stats(&total_cl, &free_cl, &spc, &bps);
            uint64_t unit = (uint64_t)spc * (uint64_t)bps;
            cap[0] = (uint64_t)total_cl * unit;
            cap[1] = (uint64_t)free_cl * unit;
        }
        sim_pl_add_bin(out, 0x53u, cap, 16u);
        return 1;
    }
    if (info_id == 0x50 || info_id == 0x51 || info_id == 0x53 ||
        info_id == 0x54 || info_id == 0x58 || info_id == 0x59) {
        sim_pl_add_bool(out, 0x55u, 0u);
        sim_pl_add_bool(out, 0x56u, 0u);
        return 1;
    }
    if (info_id == 0x52) {
        sim_pl_add_bool(out, 0x57u, 0u);
        return 1;
    }
    if (info_id == 0x55) {
        sim_pl_add_num(out, 0x4bu, 0);
        sim_pl_add_num(out, 0x4cu, 0); /* not in 2..5 */
        sim_pl_add_num(out, 0x4du, 0); /* not in 2..6 */
        sim_pl_add_bool(out, 0x5au, 0u);
        sim_pl_add_bool(out, 0x5bu, 0u);
        sim_pl_add_bool(out, 0x5du, 0u);
        sim_pl_add_bool(out, 0x5eu, 0u);
        sim_pl_add_num(out, 0x64u, 0); /* not in 2..3 */
        return 1;
    }
    if (info_id == 0x45 || info_id == 0x46) {
        sim_pl_add_num(out, 0x4cu, 0);
        sim_pl_add_num(out, 0x4du, 0);
        sim_pl_add_bool(out, 0x45u, 0u);
        sim_pl_add_bool(out, 0x46u, 0u);
        return 1;
    }
    return 0;
}

static int sim_get_model_camera(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    sim_cam_state_t st;
    sim_cam_snapshot(&st);

    switch (info_id) {
    case 0x0f: { /* ExposureMode */
        int fw = sim_cam_fw_exp_mode_for_shoot(st.shoot_mode, st.exp_mode);
        sim_pl_add_num(out, 0x12bu, fw);
        sim_pl_add_num(out, 0x12cu, fw);
        return 1;
    }
    case 0x34: /* Aperture & Range (F*100 units; open_ap & min_ap are already F*100) */
        sim_pl_add_bool(out, 0x27eu, 1u);
        sim_pl_add_num(out, 0x1b5u, st.aperture_x10 * 10);
        sim_pl_add_num(out, 0x1b6u, st.open_ap);
        sim_pl_add_num(out, 0x1b7u, st.min_ap);
        sim_pl_add_num(out, 0x2f0u, st.open_ap);
        sim_pl_add_num(out, 0x2f1u, st.min_ap);
        return 1;
    case 0x35: /* Shutter Speed */
        sim_pl_add_bool(out, 0x27fu, 1u);
        sim_pl_add_num(out, 0x1b8u, st.shutter_num);
        sim_pl_add_num(out, 0x1b9u, st.shutter_den);
        sim_pl_add_num(out, 0x1bau, 1);
        sim_pl_add_num(out, 0x1bbu, 4000);
        sim_pl_add_num(out, 0x1bcu, 30);
        sim_pl_add_num(out, 0x1bdu, 1);
        sim_pl_add_num(out, 0x1beu, 0);
        sim_pl_add_num(out, 0xa18u, 0);
        return 1;
    case 0x48: { /* ISO (libObj.so:0x49b066 Set/Act pairing; viewUnified2.so:0xd70258 ladder) */
        int m = sim_iso_to_model(st.iso);
        sim_pl_add_num(out, 0x1f0u, m);
        sim_pl_add_num(out, 0x1f1u, m);              /* ISO Set */
        sim_pl_add_num(out, 0x1f4u, m);              /* ISO Act */
        sim_pl_add_num(out, 0x1f2u, st.iso_auto_min);/* AutoMin Set */
        sim_pl_add_num(out, 0x1f5u, st.iso_auto_min);/* AutoMin Act */
        sim_pl_add_num(out, 0x1f3u, st.iso_auto_max);/* AutoMax Set */
        sim_pl_add_num(out, 0x1f6u, st.iso_auto_max);/* AutoMax Act */
        sim_pl_add_num(out, 0x427u, 0);
        sim_pl_add_num(out, 0x428u, 0);
        return 1;
    }
    case 0x49: /* ISO sub-flag */
    case 0xee:
        sim_pl_add_num(out, 0x216u, 0);
        return 1;
    case 0x2f: /* ExposureStep (ACT_ExposureCompensation_Classic viewUnified2.so:0x77864e & 0x779e04) */
        sim_pl_add_num(out, 0x19du, 0); /* 0 = enabled */
        sim_pl_add_num(out, 0x19eu, sim_ev_x10_to_steps(st.ev_x10));
        sim_pl_add_num(out, 0x1a0u, (st.exp_step == 3) ? 2 : 3); /* 3 -> 1/3 EV, 2 -> 1/2 EV */
        return 1;
    case 0x33: { /* EV Bias */
        int steps = sim_ev_x10_to_steps(st.ev_x10);
        sim_pl_add_num(out, 0x1aau, 0);
        sim_pl_add_num(out, 0x1abu, 0);
        sim_pl_add_num(out, 0x1adu, steps);
        sim_pl_add_num(out, 0x1aeu, steps);
        sim_pl_add_num(out, 0x1b0u, st.exp_step); /* 2 = 1/3 EV step, 3 = 1/2 EV */
        sim_pl_add_num(out, 0x1b1u, st.exp_step);
        return 1;
    }
    case 0x51: /* EV Step */
        sim_pl_add_num(out, 0x286u, st.exp_step);
        sim_pl_add_num(out, 0x287u, st.exp_step);
        return 1;
    case 0x13: /* White Balance (authentic Sony FW codes 0x01..0x12 + PriorAWB) */
        sim_pl_add_num(out, 0x137u, st.wb_fw);
        sim_pl_add_num(out, 0x138u, st.wb_fw);
        sim_pl_add_num(out, 0x13au, st.wb_ab);
        sim_pl_add_num(out, 0x13bu, st.wb_ab);
        sim_pl_add_num(out, 0x13du, st.wb_gm);
        sim_pl_add_num(out, 0x13eu, st.wb_gm);
        sim_pl_add_num(out, 0x140u, st.wb_kelvin);
        sim_pl_add_num(out, 0x141u, st.wb_kelvin);
        sim_pl_add_num(out, 0x1ecu, 0);
        sim_pl_add_num(out, 0x1edu, 0);
        sim_pl_add_num(out, 0x4e5u, 0);
        sim_pl_add_num(out, 0x4e6u, 0);
        sim_pl_add_num(out, 0x4e8u, 0);
        sim_pl_add_num(out, 0x4e9u, 0);
        sim_pl_add_num(out, 0x533u, st.prior_awb);
        sim_pl_add_num(out, 0x534u, st.prior_awb);
        return 1;
    case 0x15: /* White Balance Custom Slot query */
        sim_pl_add_num(out, 0x14fu, st.wb_kelvin);
        sim_pl_add_num(out, 0x150u, 0);
        return 1;
    case 0xf3: /* AWB Priority */
        sim_pl_add_num(out, 0x9bfu, st.prior_awb);
        sim_pl_add_num(out, 0x9c0u, st.prior_awb);
        return 1;
    case 0x28:
    case 0x2a: /* Creative Style + contrast/saturation/sharpness */
        sim_pl_add_num(out, 0x180u, st.style);
        sim_pl_add_num(out, 0x181u, st.style);
        sim_pl_add_num(out, 0x183u, st.style_contrast);
        sim_pl_add_num(out, 0x184u, st.style_contrast);
        sim_pl_add_num(out, 0x186u, st.style_saturation);
        sim_pl_add_num(out, 0x187u, st.style_saturation);
        sim_pl_add_num(out, 0x189u, st.style_sharpness);
        sim_pl_add_num(out, 0x18au, st.style_sharpness);
        sim_pl_add_num(out, 0x18cu, 0);
        sim_pl_add_num(out, 0x18du, 0);
        sim_pl_add_num(out, 0x18fu, 0);
        sim_pl_add_num(out, 0x190u, 0);
        if (info_id == 0x28) {
            sim_pl_add_num(out, 0x191u, 0);
        }
        return 1;
    case 0x4a: /* Picture Profile */
        sim_pl_add_num(out, 0x275u, st.pp);
        return 1;
    case 0x61: /* Picture Effect */
        sim_pl_add_num(out, 0x2b6u, st.pic_effect);
        sim_pl_add_num(out, 0x2b9u, st.pic_effect_opt);
        sim_pl_add_num(out, 0x2bcu, 0);
        sim_pl_add_num(out, 0x39fu, 0);
        sim_pl_add_num(out, 0x2bfu, 0);
        sim_pl_add_num(out, 0x2c2u, 0);
        sim_pl_add_num(out, 0x2c5u, 0);
        sim_pl_add_num(out, 0x2c8u, 0);
        sim_pl_add_num(out, 0x2cbu, 0);
        sim_pl_add_num(out, 0x32cu, 0);
        sim_pl_add_num(out, 0x32fu, 0);
        return 1;
    case 0x104: /* Soft Skin Effect */
        sim_pl_add_num(out, 0xa1bu, st.soft_skin);
        return 1;
    case 0x2b: /* Metering + Spot Size */
        sim_pl_add_num(out, 0x194u, st.metering_mode);
        sim_pl_add_num(out, 0x195u, st.metering_mode);
        sim_pl_add_num(out, 0x536u, st.spot_size);
        sim_pl_add_num(out, 0x537u, st.spot_size);
        sim_pl_add_num(out, 0x539u, 0);
        sim_pl_add_num(out, 0x53au, 0);
        return 1;
    case 0x0e: { /* Focus Mode (preserves AF-A == 2 in st.af_mode_fw) */
        int fm = 0, af = 1;
        sim_focus_mode_to_fw(st.focus_mode, &fm, &af);
        if (st.af_mode_fw == 2 && st.focus_mode == 0) af = 2; /* AF-A */
        sim_pl_add_num(out, 0x125u, fm);
        sim_pl_add_num(out, 0x126u, fm);
        sim_pl_add_num(out, 0x128u, af);
        sim_pl_add_num(out, 0x129u, af);
        sim_pl_add_num(out, 0x37du, af);
        sim_pl_add_num(out, 0x37eu, af);
        return 1;
    }
    case 0x04: /* Focus Distance */
        sim_pl_add_num(out, 0x10au, st.focus_dist_cm);
        sim_pl_add_bool(out, 0x10bu, 1u);
        sim_pl_add_bool(out, 0x1a1u, 0u);
        return 1;
    case 0x18: /* AF Area */
        sim_pl_add_num(out, 0x154u, st.af_area);
        sim_pl_add_num(out, 0x155u, st.af_area);
        sim_pl_add_num(out, 0x9c4u, st.af_tracking);
        sim_pl_add_num(out, 0x2f6u, st.af_area);
        sim_pl_add_num(out, 0x2f7u, st.af_area);
        sim_pl_add_num(out, 0x9c5u, st.af_tracking);
        return 1;
    case 0x66: /* Phase-diff AF support */
        sim_pl_add_num(out, 0x2dbu, 1);
        return 1;
    case 0xda: /* AF Area / AF Light (libObj.so:0x49df1e..0x49e0bc) */
        sim_pl_add_num(out, 0x621u, 0);
        sim_pl_add_num(out, 0x622u, st.af_local_num);
        sim_pl_add_point(out, 0x623u, st.touch_af_x, st.touch_af_y);
        sim_pl_add_point(out, 0x624u, st.touch_af_x, st.touch_af_y);
        sim_pl_add_num(out, 0x625u, st.af_area);
        sim_pl_add_num(out, 0x626u, st.af_local_num);
        sim_pl_add_num(out, 0x627u, st.af_tracking);
        sim_pl_add_num(out, 0x628u, 0);
        sim_pl_add_num(out, 0x629u, 0);
        sim_pl_add_num(out, 0x62au, 1);
        sim_pl_add_num(out, 0x62bu, 2); /* ViewStlrec 0x2991b4 & getAfAreaACTVal fallback=2 */
        sim_pl_add_num(out, 0x62cu, 2);
        sim_pl_add_num(out, 0x62du, 0);
        sim_pl_add_num(out, 0x8bcu, 0);
        sim_pl_add_num(out, 0x8bdu, 0);
        return 1;
    case 0x79: /* Touch-AF */
        sim_pl_add_num(out, 0x320u, st.touch_af_on);
        sim_pl_add_num(out, 0x321u, st.touch_af_on);
        sim_pl_add_num(out, 0x323u, st.touch_af_x);
        sim_pl_add_num(out, 0x324u, st.touch_af_x);
        sim_pl_add_num(out, 0x326u, st.touch_af_y);
        sim_pl_add_num(out, 0x327u, st.touch_af_y);
        return 1;
    case 0x73: /* Lens Type */
        sim_pl_add_num(out, 0x30cu, 1); /* E-mount attached */
        return 1;
    case 0x78: /* Lens Attach Type */
        sim_pl_add_num(out, 0x31cu, 1); /* attached */
        return 1;
    case 0x60: /* Lens ID */
        sim_pl_add_num(out, 0x2b2u, 1);
        sim_pl_add_num(out, 0x2b3u, 0x8003);
        return 1;
    case 0xb5: /* Lens Ring Type (viewUnified2.so:0x1c84d2..0x1c863e: 0=iris+A, 1=manual iris, 2=no iris ring -> body dial Av enabled) */
        sim_pl_add_num(out, 0x4b5u, 2);
        return 1;
    case 0x6c: /* Release w/o Lens */
        sim_pl_add_num(out, 0x2eeu, st.no_lens_release);
        sim_pl_add_num(out, 0x2efu, st.no_lens_release);
        return 1;
    case 0x53: /* Iris HUD Status */
        sim_pl_add_num(out, 0x329u, 0);
        sim_pl_add_num(out, 0x28au, 0);
        sim_pl_add_num(out, 0x328u, 0);
        sim_pl_add_num(out, 0x401u, 0);
        return 1;
    case 0x94: /* Power Zoom Lens Info */
        sim_pl_add_num(out, 0x3eeu, (st.max_focal > st.min_focal) ? 1 : 0);
        return 1;
    case 0x8f: /* Focal Length */
        sim_pl_add_num(out, 0x3ceu, st.focal_x10);
        sim_pl_add_num(out, 0x3cfu, 10);
        sim_pl_add_num(out, 0x455u, 1);
        return 1;
    case 0x07: { /* Zoom State & OSD Bar */
        int mag = (st.min_focal > 0) ? ((st.focal_x10 * 100) / st.min_focal) : 100;
        int ratio = 0;
        if (st.max_focal > st.min_focal && st.focal_x10 >= st.min_focal) {
            ratio = ((st.focal_x10 - st.min_focal) * 100) / (st.max_focal - st.min_focal);
        }
        sim_pl_add_num(out, 0x10fu, mag);
        sim_pl_add_num(out, 0x110u, mag);
        sim_pl_add_num(out, 0x111u, 0);
        sim_pl_add_num(out, 0x112u, mag);
        sim_pl_add_bool(out, 0x113u, 0u);
        sim_pl_add_num(out, 0x402u, ratio);
        sim_pl_add_num(out, 0x293u, 0);
        sim_pl_add_num(out, 0x2e3u, 0);
        sim_pl_add_num(out, 0x359u, 0);
        sim_pl_add_num(out, 0x35au, 0);
        sim_pl_add_num(out, 0x35bu, 0);
        sim_pl_add_num(out, 0x35cu, 0);
        sim_pl_add_num(out, 0x35du, 0);
        sim_pl_add_num(out, 0x376u, 0);
        sim_pl_add_num(out, 0x43cu, 0);
        return 1;
    }
    case 0x6a: /* Zoom Enable */
        sim_pl_add_num(out, 0x2e5u, 1);
        sim_pl_add_num(out, 0x2e6u, 1);
        return 1;
    case 0x11: /* Zoom Setting mode (3=Optical/ClearImage, 5=Digital) */
        sim_pl_add_num(out, 0x11au, 0);
        sim_pl_add_num(out, 0x11bu, 0);
        sim_pl_add_num(out, 0x135u, (st.zoom_setting == 2) ? 5 : 3);
        return 1;
    case 0x69: /* Zoom Setting optical-only flag (1=Optical Only, 0=ClearImage/Digital) */
        sim_pl_add_num(out, 0x2e1u, (st.zoom_setting == 0) ? 1 : 0);
        sim_pl_add_num(out, 0x2e2u, (st.zoom_setting == 0) ? 1 : 0);
        return 1;
    case 0xe5: /* W/T Zoom Speed */
        sim_pl_add_num(out, 0x906u, st.wt_zoom_stby);
        sim_pl_add_num(out, 0xa27u, st.wt_zoom_rec);
        return 1;
    case 0x106: /* C1 Background Defocus */
        sim_pl_add_num(out, 0xa21u, st.bg_defocus);
        sim_pl_add_num(out, 0xa22u, st.bg_defocus);
        sim_pl_add_num(out, 0xa23u, st.bg_defocus);
        return 1;
    case 0x71: /* BgDefocus Bool mirror */
        sim_pl_add_bool(out, 0x31du, (st.bg_defocus == 2) ? 1u : 0u);
        sim_pl_add_bool(out, 0x31eu, (st.bg_defocus == 2) ? 1u : 0u);
        return 1;
    case 0x105: /* Product Showcase Set (FixedCameraSetting) */
        sim_pl_add_num(out, 0xa1cu, st.product_showcase);
        sim_pl_add_num(out, 0xa1du, st.product_showcase);
        sim_pl_add_num(out, 0xa1eu, st.product_showcase);
        sim_pl_add_num(out, 0xa1fu, st.product_showcase);
        return 1;
    case 0xc9: /* SteadyShot High */
        sim_pl_add_num(out, 0x50bu, st.steadyshot_still);
        sim_pl_add_num(out, 0x50cu, st.steadyshot_still);
        return 1;
    case 0xbc: /* Shutter Type */
        sim_pl_add_num(out, 0x4d0u, st.shutter_type);
        sim_pl_add_num(out, 0x4d1u, st.shutter_type);
        sim_pl_add_num(out, 0x9e9u, st.shutter_type);
        sim_pl_add_num(out, 0x9eau, st.shutter_type);
        return 1;
    case 0xdc: /* Live Streaming camera flag */
        sim_pl_add_num(out, 0x615u, st.live_streaming);
        return 1;
    case 0xac: /* Movie AF Transition Speed */
        sim_pl_add_num(out, 0x45du, st.movie_af_speed);
        sim_pl_add_num(out, 0x45eu, st.movie_af_speed);
        sim_pl_add_num(out, 0x45fu, st.movie_af_speed);
        return 1;
    case 0x95: /* Movie AF Subj Shift Sens */
        sim_pl_add_num(out, 0x3f0u, st.movie_af_sens);
        sim_pl_add_num(out, 0x3f1u, st.movie_af_sens);
        sim_pl_add_num(out, 0x3f6u, st.movie_af_sens);
        sim_pl_add_num(out, 0x3f7u, st.movie_af_sens);
        return 1;
    case 0x40: /* Zebra Display / Level */
        sim_pl_add_num(out, 0x1ddu, st.zebra_disp);
        sim_pl_add_num(out, 0x1deu, st.zebra_disp);
        sim_pl_add_num(out, 0x1dfu, st.zebra_disp);
        sim_pl_add_num(out, 0x4eau, st.zebra_level);
        sim_pl_add_num(out, 0x4ebu, st.zebra_level);
        sim_pl_add_num(out, 0x4ecu, 0);
        return 1;
    case 0x67: /* Custom Live View Display */
        sim_pl_add_num(out, 0x2ddu, st.liveview_disp);
        sim_pl_add_num(out, 0x2deu, st.liveview_disp);
        sim_pl_add_num(out, 0x938u, st.liveview_disp);
        sim_pl_add_num(out, 0x4cdu, st.liveview_disp);
        sim_pl_add_num(out, 0x4ceu, st.liveview_disp);
        return 1;
    case 0xf1: /* Touch Function of Operation */
        sim_pl_add_num(out, 0x99fu, st.touch_func);
        return 1;
    case 0x1a: /* Touch Function mirror */
        sim_pl_add_num(out, 0x15du, st.touch_func);
        sim_pl_add_num(out, 0x15eu, st.touch_func);
        return 1;
    case 0x63: /* Lens Comp: Shading */
        sim_pl_add_num(out, 0x2d3u, st.lens_comp_shading);
        return 1;
    case 0x64: /* Lens Comp: Chromatic Aberration */
        sim_pl_add_num(out, 0x2d6u, st.lens_comp_ca);
        return 1;
    case 0x65: /* Lens Comp: Distortion */
        sim_pl_add_num(out, 0x2d9u, st.lens_comp_dist);
        return 1;
    case 0x5e: /* Auto Image Extract */
        sim_pl_add_num(out, 0x2a6u, st.auto_image_extract);
        return 1;
    case 0xef: /* Focus Area Limitation */
        sim_pl_add_num(out, 0x2acu, st.af_area_limit);
        return 1;
    case 0xe9: /* Face AF */
        sim_pl_add_num(out, 0x927u, st.face_af);
        return 1;
    case 0xeb: /* Face Frame Display */
        sim_pl_add_num(out, 0x930u, st.face_frame_disp);
        return 1;
    case 0xfc: /* Animal Eye Frame Display (0x237) */
        sim_pl_add_num(out, 0x9edu, st.animal_eye_disp);
        return 1;
    case 0xf5: /* Right/Left Eye Select (0x27b: 0=Auto, 1=Right, 2=Left) */
        sim_pl_add_num(out, 0x9cfu, st.rl_eye_select);
        return 1;
    case 0xa8: /* Pre-AF (0x124) */
        sim_pl_add_num(out, 0x449u, st.pre_af);
        return 1;
    case 0xed: /* AF Area Auto Clear */
        sim_pl_add_num(out, 0x937u, st.af_area_auto_clear);
        return 1;
    case 0xea: /* Face Detection in Multi Metering */
        sim_pl_add_num(out, 0x92du, st.face_det_multi);
        return 1;
    case 0xc3: /* Focus Magnif in AF */
        sim_pl_add_num(out, 0x4f3u, st.focus_magnif_af);
        return 1;
    case 0x77: /* MF Assist */
        sim_pl_add_num(out, 0x312u, st.mf_assist);
        return 1;
    case 0x44: /* Peaking Settings (0x1e3=Display, 0x1e4=Color, 0x1e6=Level) */
        sim_pl_add_num(out, 0x1e3u, st.peaking_disp);
        sim_pl_add_num(out, 0x1e4u, st.peaking_color);
        sim_pl_add_num(out, 0x1e6u, st.peaking_level);
        return 1;
    case 0xec: /* Priority on Registered Face */
        sim_pl_add_num(out, 0x934u, st.priority_reg_face);
        return 1;
    case 0x6f: /* Focus Magnifier info (libObj.so:0x49bfc8..0x49c116, 14 PrmNumber keys) */
        sim_pl_add_num(out, 0x2fcu, 0);
        sim_pl_add_num(out, 0x2fdu, 0);
        sim_pl_add_num(out, 0x2ffu, 0);
        sim_pl_add_num(out, 0x300u, 0);
        sim_pl_add_num(out, 0x302u, 0);
        sim_pl_add_num(out, 0x303u, 0);
        sim_pl_add_num(out, 0x45au, 0);
        sim_pl_add_num(out, 0x45bu, 0);
        sim_pl_add_num(out, 0x4f5u, 0);
        sim_pl_add_num(out, 0x4f6u, 0);
        sim_pl_add_num(out, 0x93bu, 0);
        sim_pl_add_num(out, 0x93cu, 0);
        sim_pl_add_num(out, 0x93eu, 0);
        sim_pl_add_num(out, 0x93fu, 0);
        return 1;
    case 0x76: /* ViewPanoramaStl info (libObj.so:0x49c1ca..0x49c23c, 4 PrmNumber keys) */
        sim_pl_add_num(out, 0x30du, 0);
        sim_pl_add_num(out, 0x30eu, 0);
        sim_pl_add_num(out, 0x30fu, 0);
        sim_pl_add_num(out, 0x313u, 0);
        return 1;
    case 0x42: /* AEL (viewUnified2.so:0x433540: 3=OFF, 0=locked) */
        sim_pl_add_num(out, 0x1e1u, 3);
        sim_pl_add_num(out, 0x1e2u, 3);
        return 1;
    default:
        return 0;
    }
}

static int sim_get_model_stillrec(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    sim_cam_state_t st;
    sim_cam_snapshot(&st);

    switch (info_id) {
    case 0x28: { /* Flash Mode + Wireless Flash */
        int fw_fm = sim_flash_mode_to_fw(st.flash_mode);
        int wl = (st.wireless_flash || st.flash_mode == SIM_CAM_FLASH_WIRELESS) ? 1 : 0;
        sim_pl_add_num(out, 0x1a9u, fw_fm);
        sim_pl_add_num(out, 0x1aau, fw_fm);
        sim_pl_add_num(out, 0x2d0u, wl);
        sim_pl_add_num(out, 0x2d1u, wl);
        return 1;
    }
    case 0x68: { /* Wireless Flash */
        int wl = (st.wireless_flash || st.flash_mode == SIM_CAM_FLASH_WIRELESS) ? 1 : 0;
        sim_pl_add_num(out, 0x289u, wl);
        sim_pl_add_num(out, 0x28au, wl);
        return 1;
    }
    case 0x29: /* Internal Strobe Status */
        sim_pl_add_num(out, 0x1abu, st.flash_ready ? 2 : 1);
        return 1;
    case 0x48:
    case 0x49: { /* Ext Strobe Status */
        int ready_v = st.flash_ready ? 1 : 2;
        if (info_id == 0x48) {
            sim_pl_add_num(out, 0x227u, ready_v);
            sim_pl_add_num(out, 0x228u, 0);
            sim_pl_add_num(out, 0x229u, 0);
            sim_pl_add_num(out, 0x22au, 0);
            sim_pl_add_num(out, 0x22bu, 0);
        } else {
            sim_pl_add_num(out, 0x22cu, ready_v);
            sim_pl_add_num(out, 0x22du, 0);
            sim_pl_add_num(out, 0x22eu, 0);
            sim_pl_add_num(out, 0x22fu, 0);
            sim_pl_add_num(out, 0x230u, 0);
        }
        return 1;
    }
    case 0x2c: { /* Flash Comp */
        int steps = sim_ev_x10_to_steps(st.flash_comp_x10);
        sim_pl_add_num(out, 0x1afu, steps);
        sim_pl_add_num(out, 0x1b0u, steps);
        sim_pl_add_num(out, 0x1b2u, 1);
        sim_pl_add_num(out, 0x1b3u, 1);
        return 1;
    }
    case 0x0c: /* Drive Mode (Sony FW category in 0x12c/0x15e/0x166) */
        sim_pl_add_num(out, 0x12cu, st.drive_fw_cat);
        sim_pl_add_num(out, 0x12du, st.self_timer_sec);
        sim_pl_add_num(out, 0x12eu, 0);
        sim_pl_add_num(out, 0x12fu, 0);
        sim_pl_add_num(out, 0x15eu, st.drive_fw_cat);
        sim_pl_add_num(out, 0x15fu, st.self_timer_sec);
        sim_pl_add_num(out, 0x160u, 0);
        sim_pl_add_num(out, 0x161u, 0);
        sim_pl_add_num(out, 0x166u, st.drive_fw_cat);
        sim_pl_add_num(out, 0x167u, st.self_timer_sec);
        sim_pl_add_num(out, 0x168u, st.self_timer_sec);
        sim_pl_add_num(out, 0x169u, 0);
        sim_pl_add_num(out, 0x2a9u, st.drive_cont_speed);
        sim_pl_add_num(out, 0x2aau, st.drive_cont_speed);
        sim_pl_add_num(out, 0x2abu, 0);
        sim_pl_add_num(out, 0x2acu, 0);
        sim_pl_add_num(out, 0x2bdu, 0);
        sim_pl_add_num(out, 0x2beu, 0);
        sim_pl_add_num(out, 0x327u, 0);
        sim_pl_add_num(out, 0x328u, 0);
        return 1;
    case 0x0d: /* Bracket Mode / Order */
        sim_pl_add_num(out, 0x130u, st.bracket_ev);
        sim_pl_add_num(out, 0x131u, 0);
        sim_pl_add_num(out, 0x132u, 0);
        sim_pl_add_num(out, 0x133u, st.bracket_order);
        sim_pl_add_num(out, 0x162u, st.bracket_ev);
        sim_pl_add_num(out, 0x163u, 0);
        sim_pl_add_num(out, 0x164u, 0);
        sim_pl_add_num(out, 0x165u, st.bracket_order);
        sim_pl_add_num(out, 0x16au, st.bracket_ev);
        sim_pl_add_num(out, 0x16bu, 0);
        sim_pl_add_num(out, 0x16cu, 0);
        sim_pl_add_num(out, 0x16du, 0);
        sim_pl_add_num(out, 0x2aeu, 0);
        sim_pl_add_num(out, 0x2afu, 0);
        sim_pl_add_num(out, 0x2b1u, 0);
        sim_pl_add_num(out, 0x2b2u, 0);
        return 1;
    case 0x83: /* Self-Timer during Bracket */
        sim_pl_add_num(out, 0x35au, st.bracket_selftimer);
        return 1;
    case 0x0e: /* StillRec Shooting Status (viewUnified2.so:0x5b43f8 / 0x2b0292: 1=ready/idle) */
        sim_pl_add_num(out, 0x13du, 1);
        return 1;
    case 0x0f: /* Panorama Shooting Direction */
        sim_pl_add_num(out, 0x140u, st.pano_dir);
        return 1;
    case 0x10: /* Panorama Image Size */
        sim_pl_add_num(out, 0x143u, st.pano_size);
        return 1;
    case 0x13: /* ISO AUTO Min SS */
        sim_pl_add_num(out, 0x147u, 0);
        return 1;
    case 0x15: /* Self-Timer (viewUnified2.so:0x593b62: 0x14c=2 idle/inactive, 0=running) */
        sim_pl_add_num(out, 0x14bu, st.self_timer_sec);
        sim_pl_add_num(out, 0x14cu, 2);
        return 1;
    case 0x16: /* Record Format / JPEG Quality / Image Size / Aspect Ratio */
        sim_pl_add_num(out, 0x151u, st.image_size);
        sim_pl_add_num(out, 0x152u, st.aspect_ratio);
        sim_pl_add_num(out, 0x153u, st.jpeg_quality);
        sim_pl_add_num(out, 0x154u, 1);
        sim_pl_add_num(out, 0x155u, st.image_size);
        sim_pl_add_num(out, 0x156u, st.aspect_ratio);
        sim_pl_add_num(out, 0x157u, st.jpeg_quality);
        sim_pl_add_num(out, 0x158u, st.record_format);
        sim_pl_add_num(out, 0x2a3u, 0);
        sim_pl_add_num(out, 0x2a4u, 0);
        sim_pl_add_num(out, 0x2a6u, 0);
        sim_pl_add_num(out, 0x2a7u, 0);
        return 1;
    case 0x1c: /* Movie Audio Record */
        sim_pl_add_num(out, 0x180u, st.movie_audio_rec);
        sim_pl_add_num(out, 0x181u, st.movie_audio_rec);
        return 1;
    case 0x1e: /* SteadyShot Still + Adj + FocalLen */
        sim_pl_add_num(out, 0x177u, st.steadyshot_still);
        sim_pl_add_num(out, 0x178u, st.steadyshot_still);
        sim_pl_add_num(out, 0x297u, st.ss_adj);
        sim_pl_add_num(out, 0x298u, st.ss_adj);
        sim_pl_add_num(out, 0x29au, 0);
        sim_pl_add_num(out, 0x29bu, 0);
        sim_pl_add_num(out, 0x29du, st.ss_focal_len);
        sim_pl_add_num(out, 0x29eu, st.ss_focal_len);
        return 1;
    case 0x1f: /* Long Exposure NR */
        sim_pl_add_num(out, 0x17bu, st.long_exp_nr);
        return 1;
    case 0x20: /* High ISO NR */
        sim_pl_add_num(out, 0x17eu, st.high_iso_nr);
        return 1;
    case 0x22: /* Color Space */
        sim_pl_add_num(out, 0x188u, st.color_space);
        return 1;
    case 0x2e: /* DRO Level */
        sim_pl_add_num(out, 0x1b7u, (st.dro_mode <= 6) ? st.dro_mode : 0);
        return 1;
    case 0x2f: /* Auto HDR Level */
        sim_pl_add_num(out, 0x1bau, (st.dro_mode >= 7) ? (st.dro_mode - 6) : 0);
        return 1;
    case 0x08: /* Custom Auto Review */
        sim_pl_add_num(out, 0x10bu, st.auto_review);
        sim_pl_add_num(out, 0x1dfu, st.auto_review);
        sim_pl_add_num(out, 0x1e0u, st.auto_review);
        return 1;
    case 0x47: /* Exp Comp Set */
        sim_pl_add_num(out, 0x220u, st.exp_comp_set);
        return 1;
    case 0x4d: /* AF w/ Shutter (0x05d) */
        sim_pl_add_num(out, 0x23du, st.af_w_shutter);
        return 1;
    case 0x4e: /* e-Front Curtain Shutter (1=ON, 2=OFF) */
        sim_pl_add_num(out, 0x244u, st.front_curtain);
        sim_pl_add_num(out, 0x245u, st.front_curtain);
        return 1;
    case 0x6b: { /* Silent Shooting (2=ON, 1=OFF) */
        int sv = st.silent_shoot ? 2 : 1;
        sim_pl_add_num(out, 0x28fu, sv);
        sim_pl_add_num(out, 0x290u, sv);
        sim_pl_add_num(out, 0x2e9u, sv);
        sim_pl_add_num(out, 0x2eau, sv);
        return 1;
    }
    case 0x7c: /* Interval Shoot Func */
        sim_pl_add_num(out, 0x2edu, st.interval_on);
        sim_pl_add_num(out, 0x2f0u, st.interval_sec);
        sim_pl_add_num(out, 0x2f3u, 0);
        sim_pl_add_num(out, 0x2f6u, 0);
        sim_pl_add_num(out, 0x2f9u, 0);
        sim_pl_add_num(out, 0x2fcu, st.interval_start_s);
        sim_pl_add_num(out, 0x2ffu, 0);
        sim_pl_add_num(out, 0x302u, 0);
        sim_pl_add_num(out, 0x305u, 0);
        sim_pl_add_num(out, 0x308u, st.interval_shots);
        sim_pl_add_num(out, 0x30bu, st.interval_priority);
        sim_pl_add_num(out, 0x30eu, st.interval_ae_track);
        return 1;
    case 0x53: /* HUD StillRec */
        sim_pl_add_num(out, 0x24fu, 0);
        sim_pl_add_num(out, 0x25eu, 0);
        return 1;
    case 0x5c: /* LiveView Ready (libObj.so:0x716c28, viewUnified2.so:0x42e870 -> ViewStlrec Cond 0x38) */
        sim_pl_add_num(out, 0x263u, 1);
        return 1;
    default:
        return 0;
    }
}

static int sim_get_model_mic(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id == 0x07) {
        sim_pl_add_num(out, 0x1200c006u, 0); /* internal 3-capsule mic */
        return 1;
    }
    if (info_id == 0x15) {
        sim_cam_state_t st;
        sim_cam_snapshot(&st);
        sim_pl_add_num(out, 0x1200c012u, st.audio_rec_level);
        return 1;
    }
    return 0;
}

static int sim_get_model_movierec(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id; (void)in;
    if (info_id == 0x01) {
        sim_pl_add_num(out, 0x101u, sim_movie_rec ? 1 : 0);
        return 1;
    }
    if (info_id == 0x03) {
        /* ViewMovieRecPatch 0x1df7c6 -> 0x1a2e94: key 0x103 == 0 skips d2bc==1 abort */
        sim_pl_add_num(out, 0x103u, 0);
        return 1;
    }
    if (info_id == 0x0e) {
        sim_cam_state_t st;
        sim_cam_snapshot(&st);
        sim_pl_add_num(out, 0x214u, st.steadyshot_movie);
        sim_pl_add_num(out, 0x215u, st.steadyshot_movie);
        sim_pl_add_num(out, 0x607u, st.ss_adj);
        sim_pl_add_num(out, 0x608u, st.ss_adj);
        sim_pl_add_num(out, 0x60bu, st.ss_focal_len);
        sim_pl_add_num(out, 0x60cu, st.ss_focal_len);
        return 1;
    }
    if (info_id == 0x2c) {
        /* MovieSteadyShot::isGrayedOut (viewUnified2.so:0x72f9b0): requires key 0x10c == -1. */
        sim_pl_add_num(out, 0x10cu, -1);
        return 1;
    }
    if (info_id == 0x2a) {
        /* ViewMovieRecPatch 0x1a2f30 / 0x1f4fde: key 0x309 == 1 (Movie REC ready) */
        sim_pl_add_num(out, 0x309u, 1);
        return 1;
    }
    if (info_id == 0x32) {
        /* ViewMovieRecPatch 0x1c9c08 / 0x1f4ffa / 0x1f5094:
         * key 0x61d: 0=no media caution, 1=restricted caution 0xe7e, 2=ready for REC */
        sim_pl_add_num(out, 0x61du, 2);
        return 1;
    }
    return 0;
}

static int sim_get_model_inh(int model_id, int info_id, void *out, const void *in)
{
    (void)model_id;
    if (info_id == 3) {
        /* ModelInhWrapper info 3 (slot/media/setup inhibit): 0 = uninhibited. */
        sim_pl_add_num(out, 0x105u, 0);
        return 1;
    }
    if (info_id != 1 && info_id != 2) return 0;
    int32_t inh_id = 0;
    (void)sim_pl_get_num(in, 0x101u, &inh_id);
    if (inh_id == 0x16 && sim_movie_rec) {
        uint32_t factors[1] = {1u << 3}; /* CmnViewInhUtil::isFactorOn treats 0x104 as a 32-bit bit-vector */
        sim_pl_add_num(out, 0x103u, 0xc8); /* inhibited */
        sim_pl_add_numlist(out, 0x104u, factors, 1);
    } else {
        sim_pl_add_num(out, 0x103u, 0x64); /* available / uninhibited (libObj.so:0x5ff2ec) */
        sim_pl_add_numlist(out, 0x104u, NULL, 0);
    }
    return 1;
}

/* ---- Declarative ModelManager Execute Handlers ---- */
static void sim_commit_cam_change(const sim_cam_state_t *snap, uint32_t notify_mask)
{
    sim_cam_notify(notify_mask);
    sim_cam_emit_state_snapshot(snap);
}

static int sim_exec_cam_expmode(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t raw = 0;
    if (!sim_pl_get_num(pl, 0x12au, &raw)) return 0;
    int sm = SIM_CAM_SHOOT_STILL, em = SIM_CAM_EXP_P;
    if (!sim_cam_exp_mode_from_fw_raw(raw, &sm, &em)) return 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    sim_cam_state.exp_mode = em;
    sim_cam_state.shoot_mode = sm;
    sim_cam_fw_exp_mode = em;
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_commit_cam_change(&snap, SIM_CAM_NOTIFY_EXPOSURE);
    return 1;
}

static int sim_exec_cam_aperture(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t delta = 0;
    if (!sim_pl_get_num(pl, 0x1a7u, &delta) || delta == 0) return 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    sim_cam_state.aperture_x10 = sim_step_aperture_x10(
        sim_cam_state.aperture_x10, delta, sim_cam_state.open_ap, sim_cam_state.min_ap);
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_commit_cam_change(&snap, SIM_CAM_NOTIFY_EXPOSURE);
    return 1;
}

static int sim_exec_cam_shutter(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t delta = 0;
    if (!sim_pl_get_num(pl, 0x1a8u, &delta) || delta == 0) return 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    sim_step_shutter(sim_cam_state.shutter_num, sim_cam_state.shutter_den, delta,
                     &sim_cam_state.shutter_num, &sim_cam_state.shutter_den);
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_commit_cam_change(&snap, SIM_CAM_NOTIFY_EXPOSURE);
    return 1;
}

static int sim_exec_cam_dial_step(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t delta = 0;
    if (!sim_pl_get_num(pl, 0x29bu, &delta) || delta == 0) return 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    if (sim_cam_state.exp_mode == SIM_CAM_EXP_S) {
        sim_step_shutter(sim_cam_state.shutter_num, sim_cam_state.shutter_den, delta,
                         &sim_cam_state.shutter_num, &sim_cam_state.shutter_den);
    } else {
        sim_cam_state.aperture_x10 = sim_step_aperture_x10(
            sim_cam_state.aperture_x10, delta, sim_cam_state.open_ap, sim_cam_state.min_ap);
    }
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_commit_cam_change(&snap, SIM_CAM_NOTIFY_EXPOSURE);
    return 1;
}

static int sim_exec_cam_ev(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t steps = 0;
    if (!sim_pl_get_num(pl, 0x1acu, &steps)) return 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    sim_cam_state.ev_x10 = sim_cam_clamp_i32(sim_steps_to_ev_x10(steps), -50, 50);
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_commit_cam_change(&snap, SIM_CAM_NOTIFY_EXPOSURE);
    return 1;
}

static int sim_exec_cam_iso(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t v = 0;
    int changed = 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    if (sim_pl_get_num(pl, 0x1eeu, &v)) {
        sim_cam_state.iso = sim_iso_from_model(v);
        changed = 1;
    }
    if (sim_pl_get_num(pl, 0x1efu, &v) || sim_pl_get_num(pl, 0x1f2u, &v)) {
        sim_cam_state.iso_auto_min = sim_cam_clamp_i32(v, SIM_FW_ISO_MIN_IDX, SIM_FW_ISO_MAX_IDX);
        changed = 1;
    }
    if (sim_pl_get_num(pl, 0x1f0u, &v) || sim_pl_get_num(pl, 0x1f3u, &v)) {
        sim_cam_state.iso_auto_max = sim_cam_clamp_i32(v, SIM_FW_ISO_MIN_IDX, SIM_FW_ISO_MAX_IDX);
        changed = 1;
    }
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    if (changed) sim_commit_cam_change(&snap, SIM_CAM_NOTIFY_EXPOSURE);
    return changed;
}

static int sim_exec_cam_wb(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t v = 0;
    int changed = 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    if (sim_pl_get_num(pl, 0x136u, &v)) {
        sim_cam_state.wb_fw = sim_cam_clamp_i32(v, 0x01, 0x12);
        sim_cam_state.wb_mode = sim_wb_fw_to_legacy(sim_cam_state.wb_fw);
        changed = 1;
    }
    if (sim_pl_get_num(pl, 0x139u, &v)) { sim_cam_state.wb_ab = sim_cam_clamp_i32(v, -9, 9); changed = 1; }
    if (sim_pl_get_num(pl, 0x13cu, &v)) { sim_cam_state.wb_gm = sim_cam_clamp_i32(v, -9, 9); changed = 1; }
    if (sim_pl_get_num(pl, 0x13fu, &v)) { sim_cam_state.wb_kelvin = sim_cam_clamp_i32(v, 2500, 9900); changed = 1; }
    if (sim_pl_get_num(pl, 0x532u, &v)) { sim_cam_state.prior_awb = sim_cam_clamp_i32(v, 1, 3); changed = 1; }
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    if (changed) sim_commit_cam_change(&snap, SIM_CAM_NOTIFY_EXPOSURE);
    return changed;
}

static int sim_exec_cam_creative_style(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t v = 0;
    int changed = 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    if (sim_pl_get_num(pl, 0x17fu, &v)) { sim_cam_state.style = sim_cam_clamp_i32(v, 1, 15); changed = 1; }
    if (sim_pl_get_num(pl, 0x182u, &v)) { sim_cam_state.style_contrast = sim_cam_clamp_i32(v, -3, 3); changed = 1; }
    if (sim_pl_get_num(pl, 0x185u, &v)) { sim_cam_state.style_saturation = sim_cam_clamp_i32(v, -3, 3); changed = 1; }
    if (sim_pl_get_num(pl, 0x188u, &v)) { sim_cam_state.style_sharpness = sim_cam_clamp_i32(v, -3, 3); changed = 1; }
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    if (changed) sim_commit_cam_change(&snap, SIM_CAM_NOTIFY_EXPOSURE);
    return changed;
}

static int sim_exec_cam_pp(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t pp = 0;
    if (!sim_pl_get_num(pl, 0x274u, &pp)) return 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    sim_cam_state.pp = sim_cam_clamp_i32(pp, 0, 15);
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_commit_cam_change(&snap, SIM_CAM_NOTIFY_EXPOSURE);
    return 1;
}

static int sim_exec_cam_metering(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t m = 0, sp = 0;
    int has_m = sim_pl_get_num(pl, 0x193u, &m);
    int has_sp = sim_pl_get_num(pl, 0x535u, &sp);
    if (!has_m && !has_sp) return 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    if (has_m)  sim_cam_state.metering_mode = (m == 0) ? 1 : sim_cam_clamp_i32(m, 1, 15);
    if (has_sp) sim_cam_state.spot_size = sim_cam_clamp_i32(sp, 2, 3);
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_commit_cam_change(&snap, SIM_CAM_NOTIFY_EXPOSURE);
    return 1;
}

static int sim_exec_cam_focus(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t fm = 0, af = 0;
    int has_fm = sim_pl_get_num(pl, 0x124u, &fm);
    int has_af = sim_pl_get_num(pl, 0x127u, &af);
    if (!has_fm && !has_af) return 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    sim_cam_state.focus_mode = sim_focus_mode_from_fw(has_fm, fm, has_af, af);
    if (has_af) {
        sim_cam_state.af_mode_fw = sim_cam_clamp_i32(af, 1, 5);
    } else {
        int out_af = 1;
        sim_focus_mode_to_fw(sim_cam_state.focus_mode, NULL, &out_af);
        sim_cam_state.af_mode_fw = out_af;
    }
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_commit_cam_change(&snap, SIM_CAM_NOTIFY_AF);
    return 1;
}

static int sim_exec_cam_af_area(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t area = 0, loc = 0, trk = 0;
    int has_area = sim_pl_get_num(pl, 0x153u, &area);
    int has_loc  = sim_pl_get_num(pl, 0x156u, &loc);
    int has_trk  = sim_pl_get_num(pl, 0x2ccu, &trk);
    if (!has_area && !has_loc && !has_trk) return 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    if (has_area) sim_cam_state.af_area = sim_cam_clamp_i32(area, 0, 15);
    if (has_loc)  sim_cam_state.af_local_num = loc;
    if (has_trk)  sim_cam_state.af_tracking = trk ? 1 : 0;
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_commit_cam_change(&snap, SIM_CAM_NOTIFY_AF);
    return 1;
}

static int sim_exec_cam_touch_af(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t on = 0, x = 320, y = 240;
    int has_on = sim_pl_get_num(pl, 0x31fu, &on);
    int has_x = sim_pl_get_num(pl, 0x322u, &x);
    int has_y = sim_pl_get_num(pl, 0x325u, &y);
    if (!has_on && !has_x && !has_y) return 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    if (has_on) sim_cam_state.touch_af_on = on ? 1 : 0;
    if (has_x)  sim_cam_state.touch_af_x = sim_cam_clamp_i32(x, 0, 639);
    if (has_y)  sim_cam_state.touch_af_y = sim_cam_clamp_i32(y, 0, 479);
    sim_cam_state.af_locked = sim_cam_state.touch_af_on ? 1 : 0;
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_cam_notify(SIM_CAM_NOTIFY_AF);
    sim_tline(SIM_WIRE_FMT_CAM_EV_AF_LOCK, snap.af_locked, snap.focus_dist_cm);
    sim_cam_emit_state_snapshot(&snap);
    return 1;
}

static int sim_exec_cam_zoom(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t dir = 0;
    if (!sim_pl_get_num(pl, 0x111u, &dir) || dir == 0) return 0;
    int step = (dir == 1) ? 20 : ((dir == 2) ? -20 : 0);
    if (step == 0) return 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    sim_cam_state.focal_x10 = sim_cam_clamp_i32(
        sim_cam_state.focal_x10 + step, sim_cam_state.min_focal, sim_cam_state.max_focal);
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_cam_notify(SIM_CAM_NOTIFY_ZOOM);
    sim_tline(SIM_WIRE_FMT_CAM_EV_ZOOM, snap.focal_x10);
    sim_cam_emit_state_snapshot(&snap);
    return 1;
}

static int sim_exec_cam_zoom_setting(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id;
    int32_t v = 0;
    pthread_mutex_lock(&sim_cam_mtx);
    if (exec_id == 0x09u && sim_pl_get_num(pl, 0x133u, &v)) {
        if (v == 5) sim_cam_state.zoom_setting = 2; /* Digital */
        else if (sim_cam_state.zoom_setting == 2) sim_cam_state.zoom_setting = 1;
    } else if (exec_id == 0x62u && sim_pl_get_num(pl, 0x2e0u, &v)) {
        if (v == 1) sim_cam_state.zoom_setting = 0; /* Optical Only */
        else if (sim_cam_state.zoom_setting == 0) sim_cam_state.zoom_setting = 1; /* Clear Image */
    }
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_cam_notify(SIM_CAM_NOTIFY_ZOOM);
    return 1;
}

static int sim_exec_cam_bg_defocus(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t val = 0;
    if (!sim_pl_get_num(pl, 0xa20u, &val)) return 0;
    int mode = sim_cam_clamp_i32(val, 0, 2);
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    sim_cam_state.bg_defocus = mode;
    if (mode == 1 || mode == 2) {
        int open_x10 = sim_cam_state.open_ap / 10;
        int min_x10 = sim_cam_state.min_ap / 10;
        sim_cam_state.aperture_x10 = (mode == 2) ? open_x10 : sim_cam_clamp_i32(110, open_x10, min_x10);
    }
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_commit_cam_change(&snap, SIM_CAM_NOTIFY_EXPOSURE);
    return 1;
}

static int sim_exec_cam_nolens(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t v = 1;
    if (!sim_pl_get_num(pl, 0x2edu, &v) && !sim_pl_get_num(pl, 0x2eeu, &v) &&
        !sim_pl_get_num(pl, 0x2efu, &v)) return 0;
    pthread_mutex_lock(&sim_cam_mtx);
    sim_cam_state.no_lens_release = v ? 1 : 0;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_cam_ss_high(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t v = 1;
    if (!sim_pl_get_num(pl, 0x50au, &v)) return 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    sim_cam_state.steadyshot_still = sim_cam_clamp_i32(v, 0, 2);
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_cam_emit_state_snapshot(&snap);
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_cam_misc(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id;
    int32_t v = 0;
    pthread_mutex_lock(&sim_cam_mtx);
    switch (exec_id) {
    case 0xbeu: if (sim_pl_get_num(pl, 0x613u, &v)) sim_cam_state.live_streaming = v ? 1 : 0; break;
    case 0x9au: if (sim_pl_get_num(pl, 0x45cu, &v)) sim_cam_state.movie_af_speed = sim_cam_clamp_i32(v, 3, 9); break;
    case 0x87u: if (sim_pl_get_num(pl, 0x3efu, &v)) sim_cam_state.movie_af_sens = sim_cam_clamp_i32(v, 3, 7); break;
    case 0xc7u:
        if (sim_pl_get_num(pl, 0x904u, &v)) sim_cam_state.wt_zoom_stby = sim_cam_clamp_i32(v, 8, 15);
        if (sim_pl_get_num(pl, 0xa25u, &v)) sim_cam_state.wt_zoom_rec  = sim_cam_clamp_i32(v, 8, 15);
        break;
    case 0x38u:
        if (sim_pl_get_num(pl, 0x1ddu, &v)) sim_cam_state.zebra_disp = v ? 1 : 0;
        if (sim_pl_get_num(pl, 0x4e9u, &v) || sim_pl_get_num(pl, 0x4eau, &v)) sim_cam_state.zebra_level = v;
        break;
    case 0x60u: if (sim_pl_get_num(pl, 0x2dcu, &v)) sim_cam_state.liveview_disp = v ? 1 : 0; break;
    case 0xd2u: if (sim_pl_get_num(pl, 0x99du, &v)) sim_cam_state.touch_func = v; break;
    case 0xe7u: if (sim_pl_get_num(pl, 0xa1cu, &v)) sim_cam_state.product_showcase = v ? 1 : 0; break;
    case 0x5bu:
        if (sim_pl_get_num(pl, 0x2b4u, &v)) sim_cam_state.pic_effect = v;
        if (sim_pl_get_num(pl, 0x2b7u, &v) || sim_pl_get_num(pl, 0x2bau, &v)) sim_cam_state.pic_effect_opt = v;
        break;
    case 0xe6u: if (sim_pl_get_num(pl, 0xa19u, &v)) sim_cam_state.soft_skin = sim_cam_clamp_i32(v, 0, 3); break;
    case 0x5du: if (sim_pl_get_num(pl, 0x2d2u, &v)) sim_cam_state.lens_comp_shading = v; break;
    case 0x5eu: if (sim_pl_get_num(pl, 0x2d5u, &v)) sim_cam_state.lens_comp_ca = v; break;
    case 0x5fu: if (sim_pl_get_num(pl, 0x2d8u, &v)) sim_cam_state.lens_comp_dist = v; break;
    case 0x59u: if (sim_pl_get_num(pl, 0x2a5u, &v)) sim_cam_state.auto_image_extract = v ? 1 : 0; break;
    case 0xd0u: case 0x5au: if (sim_pl_get_num(pl, 0x2acu, &v)) sim_cam_state.af_area_limit = v; break;
    case 0xcau: if (sim_pl_get_num(pl, 0x925u, &v)) sim_cam_state.face_af = v; break;
    case 0xccu: if (sim_pl_get_num(pl, 0x92eu, &v)) sim_cam_state.face_frame_disp = v; break;
    case 0xdcu: if (sim_pl_get_num(pl, 0x9ebu, &v)) sim_cam_state.animal_eye_disp = v; break;
    case 0xd6u: if (sim_pl_get_num(pl, 0x9cdu, &v)) sim_cam_state.rl_eye_select = v; break;
    case 0x97u: if (sim_pl_get_num(pl, 0x447u, &v)) sim_cam_state.pre_af = v; break;
    case 0xceu: if (sim_pl_get_num(pl, 0x935u, &v)) sim_cam_state.af_area_auto_clear = v; break;
    case 0xcbu: if (sim_pl_get_num(pl, 0x92bu, &v)) sim_cam_state.face_det_multi = v; break;
    case 0x49u: case 0x53u:
        if (sim_pl_get_num(pl, 0x17bu, &v) || sim_pl_get_num(pl, 0x285u, &v)) {
            sim_cam_state.exp_step = (v == 3) ? 3 : 2;
        }
        break;
    case 0xadu: if (sim_pl_get_num(pl, 0x4f1u, &v)) sim_cam_state.focus_magnif_af = v; break;
    case 0x6au: if (sim_pl_get_num(pl, 0x310u, &v)) sim_cam_state.mf_assist = v; break;
    case 0x3bu:
        if (sim_pl_get_num(pl, 0x1e3u, &v)) sim_cam_state.peaking_disp = v;
        if (sim_pl_get_num(pl, 0x1e4u, &v)) sim_cam_state.peaking_color = v;
        if (sim_pl_get_num(pl, 0x1e6u, &v)) sim_cam_state.peaking_level = v;
        break;
    case 0xcdu: if (sim_pl_get_num(pl, 0x932u, &v)) sim_cam_state.priority_reg_face = v; break;
    case 0xa7u: if (sim_pl_get_num(pl, 0x9e8u, &v)) sim_cam_state.shutter_type = v; break;
    default: break;
    }
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_still_flash_mode(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id;
    int32_t v = 0;
    int changed = 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    if (exec_id == 0x58u) {
        if (sim_pl_get_num(pl, 0x288u, &v)) {
            sim_cam_state.wireless_flash = v ? 1 : 0;
            if (v == 1) sim_cam_state.flash_mode = SIM_CAM_FLASH_WIRELESS;
            changed = 1;
        }
    } else {
        if (sim_pl_get_num(pl, 0x1a8u, &v)) {
            sim_cam_state.flash_mode = sim_flash_mode_from_fw(v);
            changed = 1;
        }
        if (sim_pl_get_num(pl, 0x2cfu, &v)) {
            sim_cam_state.wireless_flash = v ? 1 : 0;
            changed = 1;
        }
    }
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    if (changed) sim_commit_cam_change(&snap, SIM_CAM_NOTIFY_EXPOSURE);
    return changed;
}

static int sim_exec_still_flash_comp(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t steps = 0;
    if (!sim_pl_get_num(pl, 0x1aeu, &steps)) return 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    sim_cam_state.flash_comp_x10 = sim_cam_clamp_i32(sim_steps_to_ev_x10(steps), -30, 30);
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_commit_cam_change(&snap, SIM_CAM_NOTIFY_EXPOSURE);
    return 1;
}

static int sim_exec_still_flash_test(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id; (void)pl;
    sim_cam_handle_flash("test");
    return 1;
}

static int sim_exec_still_format(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t v = 0;
    int changed = 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    if (sim_pl_get_num(pl, 0x14du, &v)) { sim_cam_state.image_size = sim_cam_clamp_i32(v, 0, 3); changed = 1; }
    if (sim_pl_get_num(pl, 0x14eu, &v)) { sim_cam_state.aspect_ratio = sim_cam_clamp_i32(v, 0, 3); changed = 1; }
    if (sim_pl_get_num(pl, 0x14fu, &v)) { sim_cam_state.jpeg_quality = sim_cam_clamp_i32(v, 0, 3); changed = 1; }
    if (sim_pl_get_num(pl, 0x150u, &v)) { sim_cam_state.record_format = sim_cam_clamp_i32(v, 0, 2); changed = 1; }
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    if (changed) sim_commit_cam_change(&snap, SIM_CAM_NOTIFY_EXPOSURE);
    return changed;
}

static int sim_exec_still_drive(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id;
    int32_t v = 0;
    int changed = 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    if (exec_id == 0x15u) {
        if (sim_pl_get_num(pl, 0x12cu, &v)) { sim_cam_state.drive_fw_cat = sim_cam_clamp_i32(v, 0, 3); changed = 1; }
        if (sim_pl_get_num(pl, 0x2a8u, &v)) { sim_cam_state.drive_cont_speed = v; changed = 1; }
        if (sim_pl_get_num(pl, 0x14au, &v) || sim_pl_get_num(pl, 0x12du, &v)) {
            sim_cam_state.self_timer_sec = sim_cam_clamp_i32(v, 0, 10);
            changed = 1;
        }
        if (changed) {
            sim_cam_state.drive_mode = sim_drive_fw_to_wire(
                sim_cam_state.drive_fw_cat, sim_cam_state.drive_cont_speed, sim_cam_state.self_timer_sec);
        }
    } else if (exec_id == 0x16u) {
        if (sim_pl_get_num(pl, 0x130u, &v)) { sim_cam_state.bracket_ev = v; changed = 1; }
        if (sim_pl_get_num(pl, 0x133u, &v)) { sim_cam_state.bracket_order = v; changed = 1; }
    } else if (exec_id == 0x68u) {
        if (sim_pl_get_num(pl, 0x358u, &v) || sim_pl_get_num(pl, 0x133u, &v)) {
            sim_cam_state.bracket_selftimer = v;
            changed = 1;
        }
    } else {
        if (sim_pl_get_num(pl, 0x21bu, &v) || sim_pl_get_num(pl, 0x1d3u, &v) ||
            sim_pl_get_num(pl, 0x1e1u, &v)) {
            sim_cam_state.drive_mode = sim_cam_clamp_i32(v, 0, 15);
            sim_drive_wire_to_fw(sim_cam_state.drive_mode, &sim_cam_state.drive_fw_cat,
                                 &sim_cam_state.drive_cont_speed, &sim_cam_state.self_timer_sec);
            changed = 1;
        }
    }
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    if (changed) sim_commit_cam_change(&snap, SIM_CAM_NOTIFY_EXPOSURE);
    return changed;
}

static int sim_exec_still_ss(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id; (void)exec_id;
    int32_t v = 0;
    int changed = 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    if (sim_pl_get_num(pl, 0x176u, &v)) { sim_cam_state.steadyshot_still = sim_cam_clamp_i32(v, 0, 2); changed = 1; }
    if (sim_pl_get_num(pl, 0x296u, &v)) { sim_cam_state.ss_adj = v ? 1 : 0; changed = 1; }
    if (sim_pl_get_num(pl, 0x29cu, &v)) { sim_cam_state.ss_focal_len = sim_cam_clamp_i32(v, 8, 1000); changed = 1; }
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    if (changed) {
        sim_cam_emit_state_snapshot(&snap);
        sim_wake_ui_repaint();
    }
    return changed;
}

static int sim_exec_still_misc(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id;
    int32_t v = 0;
    int emit_wire = 0;
    sim_cam_state_t snap;
    pthread_mutex_lock(&sim_cam_mtx);
    switch (exec_id) {
    case 0x1bu:
        if (sim_pl_get_num(pl, 0x17fu, &v) || sim_pl_get_num(pl, 0x180u, &v)) {
            sim_cam_state.movie_audio_rec = v ? 1 : 0;
        }
        break;
    case 0x5au:
        if (sim_pl_get_num(pl, 0x28eu, &v) || sim_pl_get_num(pl, 0x2e8u, &v)) {
            sim_cam_state.silent_shoot = (v == 2) ? 1 : 0;
            emit_wire = 1;
        }
        break;
    case 0x89u:
        if (sim_pl_get_num(pl, 0x389u, &v)) {
            sim_cam_state.silent_shoot = (v == 2) ? 1 : 0;
            emit_wire = 1;
        }
        break;
    case 0x53u:
        if (sim_pl_get_num(pl, 0x243u, &v)) sim_cam_state.front_curtain = sim_cam_clamp_i32(v, 1, 2);
        break;
    case 0x12u:
        if (sim_pl_get_num(pl, 0x10bu, &v)) sim_cam_state.auto_review = sim_cam_clamp_i32(v, 0, 3);
        break;
    case 0x27u:
        if (sim_pl_get_num(pl, 0x1b5u, &v)) {
            sim_cam_state.dro_mode = sim_cam_clamp_i32(v, 0, 6);
            emit_wire = 1;
        }
        break;
    case 0x28u:
        if (sim_pl_get_num(pl, 0x1b8u, &v)) {
            sim_cam_state.dro_mode = (v > 0) ? sim_cam_clamp_i32(6 + v, 7, 13) : 0;
            emit_wire = 1;
        }
        break;
    case 0x65u:
        if (sim_pl_get_num(pl, 0x2ebu, &v)) sim_cam_state.interval_on = v ? 1 : 0;
        if (sim_pl_get_num(pl, 0x2eeu, &v)) sim_cam_state.interval_sec = sim_cam_clamp_i32(v, 1, 60);
        if (sim_pl_get_num(pl, 0x2fau, &v)) sim_cam_state.interval_start_s = sim_cam_clamp_i32(v, 1, 3600);
        if (sim_pl_get_num(pl, 0x306u, &v)) sim_cam_state.interval_shots = sim_cam_clamp_i32(v, 1, 9999);
        if (sim_pl_get_num(pl, 0x309u, &v)) sim_cam_state.interval_priority = v;
        if (sim_pl_get_num(pl, 0x30cu, &v)) sim_cam_state.interval_ae_track = v;
        break;
    case 0x1du: if (sim_pl_get_num(pl, 0x179u, &v)) sim_cam_state.long_exp_nr = v; break;
    case 0x1eu: if (sim_pl_get_num(pl, 0x17cu, &v)) sim_cam_state.high_iso_nr = v; break;
    case 0x21u: if (sim_pl_get_num(pl, 0x186u, &v)) sim_cam_state.color_space = v; break;
    case 0x0eu: if (sim_pl_get_num(pl, 0x141u, &v)) sim_cam_state.pano_size = v; break;
    case 0x13u: if (sim_pl_get_num(pl, 0x13eu, &v)) sim_cam_state.pano_dir = v; break;
    case 0x4du: if (sim_pl_get_num(pl, 0x23bu, &v)) sim_cam_state.af_w_shutter = v; break;
    case 0x47u: if (sim_pl_get_num(pl, 0x21fu, &v)) sim_cam_state.exp_comp_set = v; break;
    default: break;
    }
    snap = sim_cam_state;
    pthread_mutex_unlock(&sim_cam_mtx);
    if (emit_wire) sim_cam_emit_state_snapshot(&snap);
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_mic_level(int model_id, uint32_t exec_id, const void *pl)
{
    (void)model_id;
    int32_t v = 0;
    sim_cam_state_t snap;
    if (exec_id == 0x12u) {
        if (!sim_pl_get_num(pl, 0x1200c012u, &v)) return 0;
        pthread_mutex_lock(&sim_cam_mtx);
        sim_cam_state.audio_rec_level = sim_cam_clamp_i32(v, 0, 31);
        snap = sim_cam_state;
        pthread_mutex_unlock(&sim_cam_mtx);
        sim_cam_emit_state_snapshot(&snap);
        sim_wake_ui_repaint();
        return 1;
    }
    pthread_mutex_lock(&sim_cam_mtx);
    if (exec_id == 0x11u && sim_pl_get_num(pl, 0x1200c010u, &v)) sim_cam_state.audio_out_timing = v;
    if (exec_id == 0x08u && sim_pl_get_num(pl, 0x1200c00bu, &v)) sim_cam_state.wind_noise_red = v;
    pthread_mutex_unlock(&sim_cam_mtx);
    sim_wake_ui_repaint();
    return 1;
}

static int sim_exec_movie_rec(int model_id, uint32_t exec_id, const void *pl)
{
    if (exec_id == 0x0eu) {
        int32_t v = 0;
        int changed = 0;
        sim_cam_state_t snap;
        pthread_mutex_lock(&sim_cam_mtx);
        if (sim_pl_get_num(pl, 0x212u, &v)) { sim_cam_state.steadyshot_movie = sim_cam_clamp_i32(v, 0, 2); changed = 1; }
        if (sim_pl_get_num(pl, 0x605u, &v)) { sim_cam_state.ss_adj = v ? 1 : 0; changed = 1; }
        if (sim_pl_get_num(pl, 0x60du, &v)) { sim_cam_state.ss_focal_len = sim_cam_clamp_i32(v, 8, 1000); changed = 1; }
        snap = sim_cam_state;
        pthread_mutex_unlock(&sim_cam_mtx);
        if (changed) {
            sim_cam_emit_state_snapshot(&snap);
            sim_wake_ui_repaint();
        }
        return changed;
    }
    if (exec_id == 0x21u || exec_id == 0x2bu || exec_id == 0x39u) {
        int32_t v = 0;
        pthread_mutex_lock(&sim_cam_mtx);
        if (exec_id == 0x21u && sim_pl_get_num(pl, 0x180u, &v)) sim_cam_state.movie_audio_rec = v ? 1 : 0;
        if (exec_id == 0x2bu && sim_pl_get_num(pl, 0x250u, &v)) sim_cam_state.movie_auto_slow = v ? 1 : 0;
        if (exec_id == 0x39u && sim_pl_get_num(pl, 0x62du, &v)) sim_cam_state.rec_lamp = v ? 1 : 0;
        pthread_mutex_unlock(&sim_cam_mtx);
        sim_wake_ui_repaint();
        return 1;
    }
    /* ViewMovieRecPatch / ModelMovieRec (0xd4/0x0e/0xc5/...):
     * Start REC: 0x03 (single-slot ZV-E10), 0x1f, 0x24, 0x27, 0x29 (Direct REC), 0x34, 0x3a, 0x3b, 0x3e
     * Stop  REC: 0x06, 0x20, 0x25, 0x28, 0x2a (Direct REC), 0x35, 0x3c, 0x3f */
    int active = (exec_id == 0x03u || exec_id == 0x1fu || exec_id == 0x24u ||
                  exec_id == 0x27u || exec_id == 0x29u || exec_id == 0x34u ||
                  exec_id == 0x3au || exec_id == 0x3bu || exec_id == 0x3eu) ? 1 : 0;
    __sync_lock_test_and_set(&sim_last_movie_mid, model_id);
    sim_movie_rec = active;
    if (sim_fn_set_mov_run) sim_fn_set_mov_run(active);
    sim_tline("SIM_REC_SET %d\n", active);
    sim_cam_notify(SIM_CAM_NOTIFY_MOVIE_REC);
    return 1;
}

#endif /* SIM_MODEL_SHOOT_H */
