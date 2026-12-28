/* Camera hardware/FSYS/VDF stubs for Gen1 Astra models. */
#ifndef SIM_CAM_SIM_H
#define SIM_CAM_SIM_H

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef SIM_GEN1_PANEL_HINGE_OFF
#define SIM_GEN1_PANEL_HINGE_OFF 0x5d3e98u
#endif

static volatile int sim_movie_rec = 0;
static volatile int sim_flipped = 0; /* 0 = upright 0 deg, 1 = flipped 180 deg */

#if SIM_GEN1_PANEL_HINGE_OFF != 0
static int sim_panel_hinge_state(void *self)
{
    (void)self;
    return sim_flipped ? 0 : 1;
}
#endif

static void sim_thumb_patch_addr(uintptr_t addr, uintptr_t target)
{
    uintptr_t raw = addr & ~(uintptr_t)1u;
    uintptr_t p0 = raw & ~(uintptr_t)4095u;
    uintptr_t p1 = (raw + 12u + 4095u) & ~(uintptr_t)4095u;
    mprotect((void *)p0, p1 - p0, PROT_READ | PROT_WRITE | PROT_EXEC);
    if ((raw & 2u) != 0u) {
        unsigned char *w = (unsigned char *)raw;
        w[0] = 0x00; w[1] = 0xbf; /* nop.n for 4-byte Align(PC,4) */
        thumb_jump(w + 2, target);
        __builtin___clear_cache((char *)raw, (char *)(raw + 10u));
    } else {
        thumb_jump((unsigned char *)raw, target);
        __builtin___clear_cache((char *)raw, (char *)(raw + 8u));
    }
}

static int sim_thumb_patch_sym(void *handle, const char *sym, uintptr_t target)
{
    void *p = handle ? dlsym(handle, sym) : NULL;
    if (!p) return 0;
    sim_thumb_patch_addr((uintptr_t)p, target);
    return 1;
}

static int sim_ret0(void) { return 0; }
static int sim_ret1(void) { return 1; }
static int sim_media_exist(int slot) { return (slot == 1) ? 1 : 0; }
static int sim_media_type(int slot) { return (slot == 1) ? 1 : 15; }
static uint32_t sim_mount_drives(void) { return 0x02u; } /* B: */

static int sim_inh_2arg(void *self, void *view, uint32_t grp, uint32_t inh)
{
    (void)self; (void)view;
    return (grp == 22u && inh == 3u) ? sim_movie_rec : 0;
}

static int sim_inh_1arg(void *self, void *view, uint32_t inh)
{
    (void)self; (void)view; (void)inh;
    return 0;
}

static void sim_map_fsys_path(const char *src, char *dst, size_t dst_sz)
{
    const char *rel = src ? src : "";
    if (((rel[0] >= 'A' && rel[0] <= 'Z') || (rel[0] >= 'a' && rel[0] <= 'z')) && rel[1] == ':') {
        rel += 2;
    }
    while (*rel == '/' || *rel == '\\') rel++;
    snprintf(dst, dst_sz, "/mnt/sd/%s", rel);
    for (char *p = dst; *p; ++p) {
        if (*p == '\\') *p = '/';
    }
}

static int sim_fsys_open(const char *path, int *out_fh, int mode)
{
    char mapped[512];
    sim_map_fsys_path(path, mapped, sizeof mapped);
    int flags = (mode & 0x06) ? (O_RDWR | O_CREAT) : O_RDONLY;
    int fd = open(mapped, flags, 0666);
    if (fd < 0) return -1;
    if (out_fh) *out_fh = fd;
    return 0;
}

static int sim_fsys_read(int fh, void *buf, uint32_t sz)
{
    ssize_t n = read(fh, buf, sz);
    return (n < 0) ? -1 : (int)n;
}

static int sim_fsys_write(int fh, const void *buf, uint32_t sz)
{
    ssize_t n = write(fh, buf, sz);
    return (n < 0) ? -1 : (int)n;
}

static int sim_fsys_seek(int fh, int64_t off, int whence, int64_t *out_pos)
{
    off64_t pos = lseek64(fh, (off64_t)off, whence);
    if (pos < 0) return -1;
    if (out_pos) *out_pos = (int64_t)pos;
    return 0;
}

static int sim_fsys_close(int fh)
{
    return (close(fh) == 0) ? 0 : -1;
}

typedef struct {
    void *key;
    DIR *dir;
    char dir_path[256];
    char name_buf[256];
} sim_find_slot_t;

static sim_find_slot_t sim_find_slots[16];

static sim_find_slot_t *sim_find_slot_get(void *key, int alloc_new)
{
    for (int i = 0; i < 16; ++i) {
        if (sim_find_slots[i].key == key) return &sim_find_slots[i];
    }
    if (!alloc_new) return NULL;
    for (int i = 0; i < 16; ++i) {
        if (!sim_find_slots[i].key) {
            sim_find_slots[i].key = key;
            return &sim_find_slots[i];
        }
    }
    if (sim_find_slots[0].dir) { closedir(sim_find_slots[0].dir); sim_find_slots[0].dir = NULL; }
    sim_find_slots[0].key = key;
    return &sim_find_slots[0];
}

static int sim_fsys_find_next(void *find_info)
{
    if (!find_info) return -1;
    sim_find_slot_t *sl = sim_find_slot_get(find_info, 0);
    if (!sl || !sl->dir) return -1;
    unsigned char *fi = (unsigned char *)find_info;
    struct dirent *de;
    while ((de = readdir(sl->dir)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        snprintf(sl->name_buf, sizeof sl->name_buf, "%s", de->d_name);
        *(const char **)(fi + 0) = sl->name_buf;
        int is_dir = (de->d_type == DT_DIR);
        if (de->d_type == DT_UNKNOWN) {
            char full[512];
            snprintf(full, sizeof full, "%s/%s", sl->dir_path, de->d_name);
            struct stat st;
            if (stat(full, &st) == 0 && S_ISDIR(st.st_mode)) is_dir = 1;
        }
        *(uint8_t *)(fi + 38) = is_dir ? 0x10u : 0x20u;
        return 0;
    }
    closedir(sl->dir);
    sl->dir = NULL;
    sl->key = NULL;
    return -1;
}

static int sim_fsys_find_first(const char *pat, uint32_t attr_mask, void *find_info)
{
    (void)attr_mask;
    if (!find_info) return -1;
    sim_find_slot_t *sl = sim_find_slot_get(find_info, 1);
    if (sl->dir) { closedir(sl->dir); sl->dir = NULL; }
    char mapped[512];
    sim_map_fsys_path(pat, mapped, sizeof mapped);
    size_t len = strlen(mapped);
    if (len >= 4 && !strcmp(mapped + len - 4, "/*.*")) mapped[len - 4] = '\0';
    else if (len >= 2 && !strcmp(mapped + len - 2, "/*")) mapped[len - 2] = '\0';
    else if (len >= 1 && mapped[len - 1] == '*') mapped[len - 1] = '\0';
    len = strlen(mapped);
    while (len > 1 && mapped[len - 1] == '/') mapped[--len] = '\0';
    DIR *d = opendir(mapped);
    if (!d) { sl->key = NULL; return -1; }
    sl->dir = d;
    snprintf(sl->dir_path, sizeof sl->dir_path, "%s", mapped);
    return sim_fsys_find_next(find_info);
}

static int sim_fsys_get_free_space(int drv_char, uint32_t *info)
{
    (void)drv_char;
    if (info) {
        info[1] = 16384u;
        info[3] = 1u;
        info[4] = 4096u;
    }
    return 0;
}

static int sim_fsys_mkdir(const char *path)
{
    char mapped[512];
    sim_map_fsys_path(path, mapped, sizeof mapped);
    return (mkdir(mapped, 0755) == 0 || errno == EEXIST) ? 0 : -1;
}

static int sim_fsys_remove(const char *path)
{
    char mapped[512];
    sim_map_fsys_path(path, mapped, sizeof mapped);
    return (unlink(mapped) == 0) ? 0 : -1;
}

/* Interpose VdfCh::getPanelOut and DataflowInfraCh::sndRcvAsyncDataflowMsg via
 * LD_PRELOAD so Sony's Appframework UI thread never deadlocks in
 * osal_rcv_msg_tmo(..., 0xffffffff) waiting on absent VDF/DSP coprocessors. */
int sim_vdf_get_panel_out(void *self, unsigned char *out)
    __asm__("_ZN17OBJAVBBCBASECLASS5VdfCh11getPanelOutERN3VDF31VDF_PRM_DISP_GET_PANEL_OUT_COMPE");
int sim_vdf_get_panel_out(void *self, unsigned char *out)
{
    (void)self;
    if (out) {
        memset(out + 8, 0, 12);
        out[8] = 1; /* LCD panel output active */
    }
    return 0;
}

int sim_df_snd_rcv_async(void *self, void *rcv_buf, uint16_t rcv_sz,
                         void *snd_buf, uint16_t snd_sz,
                         uint32_t dest_port, uint32_t timeout_ms)
    __asm__("_ZN17OBJAVBBCBASECLASS15DataflowInfraCh22sndRcvAsyncDataflowMsgEPvtS1_tjj");
int sim_df_snd_rcv_async(void *self, void *rcv_buf, uint16_t rcv_sz,
                         void *snd_buf, uint16_t snd_sz,
                         uint32_t dest_port, uint32_t timeout_ms)
{
    (void)self; (void)snd_buf; (void)snd_sz; (void)dest_port; (void)timeout_ms;
    if (rcv_buf && rcv_sz > 8u) {
        memset((unsigned char *)rcv_buf + 8, 0, (size_t)rcv_sz - 8u);
    }
    return 0;
}

static void sim_install_cam_stubs(void)
{
    static int obj_done = 0, vw_done = 0, fsys_done = 0;

    if (!obj_done) {
        void *h_obj = dlopen("libObj.so", RTLD_LAZY | RTLD_NOLOAD);
        if (h_obj) {
            int c = 0;
            c += sim_thumb_patch_sym(h_obj, "_ZN12SvcCautionIF12IsCautionHitEt", (uintptr_t)sim_ret0);
            c += sim_thumb_patch_sym(h_obj, "_ZN12SvcCautionIF13GetHitCautionEt", (uintptr_t)sim_ret0);
            obj_done = 1;
            sim_tline("SIM_CAM_OBJ patched=%d\n", c);
        }
    }

    if (!vw_done && views_base) {
        void *h_vw = dlopen("libviewUnified2.so", RTLD_LAZY | RTLD_NOLOAD);
        if (!h_vw) h_vw = dlopen("/usr/lib/viewUnified2.so", RTLD_LAZY | RTLD_NOLOAD);
        if (h_vw) {
            int c = 0;
            c += sim_thumb_patch_sym(h_vw, "_ZN24CmnViewModelWrpMediaType17getInfoMediaExistEi", (uintptr_t)sim_media_exist);
            c += sim_thumb_patch_sym(h_vw, "_ZN24CmnViewModelWrpMediaType16getInfoMediaTypeEi", (uintptr_t)sim_media_type);
            c += sim_thumb_patch_sym(h_vw, "_ZN24CmnViewModelWrpMediaType22doesPlaybackMediaExistEv", (uintptr_t)sim_ret1);
            c += sim_thumb_patch_sym(h_vw, "_ZN24CmnViewModelWrpMediaType19isMediaWriteProtectEi", (uintptr_t)sim_ret0);
            c += sim_thumb_patch_sym(h_vw, "_ZN24CmnViewModelWrpMediaType17isMediaFormatNeedEi", (uintptr_t)sim_ret0);
            c += sim_thumb_patch_sym(h_vw, "_ZN19CmnViewBigModelUtil19isMediaExistSlotOneEP15ViewBaseProduct", (uintptr_t)sim_ret1);
            c += sim_thumb_patch_sym(h_vw, "_ZN19CmnViewBigModelUtil19isMediaExistSlotTwoEP15ViewBaseProduct", (uintptr_t)sim_ret0);
            c += sim_thumb_patch_sym(h_vw, "_ZN27CmnForUseMultipleViewStatus16getInitialStatusEv", (uintptr_t)sim_ret0);
            c += sim_thumb_patch_sym(h_vw, "_ZN18WrapperSettingUtil7isInhOnEP15ViewBaseProductjj", (uintptr_t)sim_inh_2arg);
            c += sim_thumb_patch_sym(h_vw, "_ZN18WrapperSettingUtil7isInhOnEP15ViewBaseProductj", (uintptr_t)sim_inh_1arg);
            c += sim_thumb_patch_sym(h_vw, "_ZN10CmnRecUtil7isInhOnEP15ViewBaseProductjj", (uintptr_t)sim_inh_2arg);
            void (*set_init)(int) = (void (*)(int))dlsym(h_vw, "_ZN27CmnForUseMultipleViewStatus16setInitialStatusEi");
            if (set_init) set_init(0);
#if SIM_GEN1_PANEL_HINGE_OFF != 0
            sim_thumb_patch_addr(views_base + SIM_GEN1_PANEL_HINGE_OFF, (uintptr_t)sim_panel_hinge_state);
            c++;
#endif
            vw_done = 1;
            sim_tline("SIM_CAM_VW patched=%d\n", c);
        }
    }

    if (!fsys_done) {
        void *h_fs = dlopen("libInfraFsys.so", RTLD_LAZY | RTLD_NOLOAD);
        if (h_fs) {
            int c = 0;
            c += sim_thumb_patch_sym(h_fs, "Fsys_GetMountDrives", (uintptr_t)sim_mount_drives);
            c += sim_thumb_patch_sym(h_fs, "Fsys_Open", (uintptr_t)sim_fsys_open);
            c += sim_thumb_patch_sym(h_fs, "Fsys_Read", (uintptr_t)sim_fsys_read);
            c += sim_thumb_patch_sym(h_fs, "Fsys_Write", (uintptr_t)sim_fsys_write);
            c += sim_thumb_patch_sym(h_fs, "Fsys_Seek", (uintptr_t)sim_fsys_seek);
            c += sim_thumb_patch_sym(h_fs, "Fsys_Close", (uintptr_t)sim_fsys_close);
            c += sim_thumb_patch_sym(h_fs, "Fsys_FindFirst", (uintptr_t)sim_fsys_find_first);
            c += sim_thumb_patch_sym(h_fs, "Fsys_FindNext", (uintptr_t)sim_fsys_find_next);
            c += sim_thumb_patch_sym(h_fs, "Fsys_GetFreeSpace", (uintptr_t)sim_fsys_get_free_space);
            c += sim_thumb_patch_sym(h_fs, "Fsys_Mkdir", (uintptr_t)sim_fsys_mkdir);
            c += sim_thumb_patch_sym(h_fs, "Fsys_Remove", (uintptr_t)sim_fsys_remove);
            fsys_done = 1;
            sim_tline("SIM_CAM_FSYS patched=%d\n", c);
        }
    }
}

#endif
