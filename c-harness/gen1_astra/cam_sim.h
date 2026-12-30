/* Camera hardware/FSYS/VDF stubs for Gen1 Astra models. */
#ifndef SIM_CAM_SIM_H
#define SIM_CAM_SIM_H

#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <unistd.h>

#include "../common/sim_wire.h"

typedef void (*sim_fsys_sd_changed_fn_t)(int is_format);
static sim_fsys_sd_changed_fn_t sim_fsys_sd_changed_hook = NULL;

static inline void sim_fsys_notify_sd_changed(int is_format)
{
    sim_fsys_sd_changed_fn_t fn = sim_fsys_sd_changed_hook;
    if (fn) fn(is_format);
}

#ifndef SIM_GEN1_PANEL_HINGE_OFF
#define SIM_GEN1_PANEL_HINGE_OFF 0x5d3e98u
#endif

static volatile int sim_movie_rec = 0;
static volatile int sim_flipped = 0; /* 0 = upright 0 deg, 1 = flipped 180 deg */

/* Pure portable wildcard glob matching for FAT32/DCF filenames (case-insensitive). */
static inline unsigned char sim_fsys_upper(unsigned char c)
{
    return (c >= 'a' && c <= 'z') ? (unsigned char)(c - ('a' - 'A')) : c;
}

SIM_MAYBE_UNUSED static int sim_fsys_is_hidden_or_tmp(const char *name)
{
    if (!name || !name[0] || name[0] == '.') return 1;
    size_t len = strlen(name);
    if (len >= 7u && strcmp(name + len - 7u, ".simtmp") == 0) return 1;
    return 0;
}

SIM_MAYBE_UNUSED static int sim_fsys_glob_match(const char *pat, const char *name)
{
    if (!name || sim_fsys_is_hidden_or_tmp(name)) return 0;
    if (!pat || !pat[0] || !strcmp(pat, "*") || !strcmp(pat, "*.*")) return 1;

    const char *p = pat;
    const char *s = name;
    const char *star_p = NULL;
    const char *star_s = NULL;
    while (*s) {
        if (*p == '*') {
            star_p = ++p;
            star_s = s;
        } else if (*p == '?' || sim_fsys_upper((unsigned char)*p) == sim_fsys_upper((unsigned char)*s)) {
            ++p;
            ++s;
        } else if (star_p) {
            p = star_p;
            s = ++star_s;
        } else {
            return 0;
        }
    }
    while (*p == '*') ++p;
    return (*p == '\0') ? 1 : 0;
}

static int sim_fsys_cmp_strptr(const void *a, const void *b)
{
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcmp(sa, sb);
}

static const char *sim_fsys_sd_root_prefix(void)
{
    return "/mnt/sd";
}

static void sim_map_fsys_path_with_root(const char *sd_root, const char *src,
                                        char *dst, size_t dst_sz,
                                        char *out_rel, size_t out_rel_sz)
{
    const char *rel = src ? src : "";
    if (((rel[0] >= 'A' && rel[0] <= 'Z') || (rel[0] >= 'a' && rel[0] <= 'z')) && rel[1] == ':') {
        rel += 2;
    }
    while (*rel == '/' || *rel == '\\') rel++;
    if (out_rel && out_rel_sz > 0) {
        snprintf(out_rel, out_rel_sz, "%s", rel);
        for (char *p = out_rel; *p; ++p) {
            if (*p == '\\') *p = '/';
        }
    }
    snprintf(dst, dst_sz, "%s/%s", sd_root, rel);
    for (char *p = dst; *p; ++p) {
        if (*p == '\\') *p = '/';
    }
}

SIM_MAYBE_UNUSED static void sim_map_fsys_path(const char *src, char *dst, size_t dst_sz)
{
    sim_map_fsys_path_with_root(sim_fsys_sd_root_prefix(), src, dst, dst_sz, NULL, 0);
}

#define SIM_FSYS_FIND_SLOTS 16
#define SIM_FSYS_FIND_MAX_ENTRIES 1024u

typedef struct {
    void *key;
    char dir_path[256];
    char name_buf[256];
    char **names;
    size_t count;
    size_t pos;
} sim_find_slot_t;

static sim_find_slot_t sim_find_slots[SIM_FSYS_FIND_SLOTS];

static void sim_find_slot_clear(sim_find_slot_t *sl)
{
    if (!sl) return;
    if (sl->names) {
        for (size_t i = 0; i < sl->count; ++i) free(sl->names[i]);
        free(sl->names);
        sl->names = NULL;
    }
    sl->count = 0;
    sl->pos = 0;
    sl->key = NULL;
}

static sim_find_slot_t *sim_find_slot_get(void *key, int alloc_new)
{
    for (int i = 0; i < SIM_FSYS_FIND_SLOTS; ++i) {
        if (sim_find_slots[i].key == key) return &sim_find_slots[i];
    }
    if (!alloc_new) return NULL;
    for (int i = 0; i < SIM_FSYS_FIND_SLOTS; ++i) {
        if (!sim_find_slots[i].key) {
            sim_find_slots[i].key = key;
            return &sim_find_slots[i];
        }
    }
    sim_find_slot_clear(&sim_find_slots[0]);
    sim_find_slots[0].key = key;
    return &sim_find_slots[0];
}

SIM_MAYBE_UNUSED static int sim_fsys_find_next(void *find_info)
{
    if (!find_info) return -1;
    sim_find_slot_t *sl = sim_find_slot_get(find_info, 0);
    if (!sl || !sl->names) return -1;
    unsigned char *fi = (unsigned char *)find_info;
    while (sl->pos < sl->count) {
        const char *ename = sl->names[sl->pos++];
        snprintf(sl->name_buf, sizeof sl->name_buf, "%s", ename);
        char full[512];
        snprintf(full, sizeof full, "%s/%s", sl->dir_path, ename);
        struct stat st;
        int has_st = (stat(full, &st) == 0);
        int is_dir = (has_st && S_ISDIR(st.st_mode)) ? 1 : 0;
        memset(fi, 0, 40);
        *(const char **)(fi + 0) = sl->name_buf;
        if (has_st) {
            uint64_t fsz = is_dir ? 0ull : (uint64_t)st.st_size;
            uint32_t mtime = (uint32_t)st.st_mtime;
            memcpy(fi + 8, &fsz, sizeof fsz);
            memcpy(fi + 16, &mtime, sizeof mtime);
        }
        uint8_t fat_attr = is_dir ? 0x10u : 0x20u;
        if (has_st && !is_dir && (st.st_mode & 0222) == 0) {
            fat_attr |= 0x01u; /* FAT ATTR_READ_ONLY */
        }
        *(uint8_t *)(fi + 38) = fat_attr;
        return 0;
    }
    sim_find_slot_clear(sl);
    return -1;
}

SIM_MAYBE_UNUSED static int sim_fsys_find_first_in_root(const char *sd_root, const char *pat,
                                                        uint32_t attr_mask, void *find_info)
{
    (void)attr_mask;
    if (!find_info) return -1;
    sim_find_slot_t *sl = sim_find_slot_get(find_info, 1);
    sim_find_slot_clear(sl);
    sl->key = find_info;

    char mapped[512];
    sim_map_fsys_path_with_root(sd_root, pat, mapped, sizeof mapped, NULL, 0);
    size_t len = strlen(mapped);
    while (len > 1 && mapped[len - 1] == '/') mapped[--len] = '\0';

    char dir_path[256];
    char glob_pat[128];
    const char *slash = strrchr(mapped, '/');
    const char *tail = slash ? (slash + 1) : mapped;
    int tail_has_wild = (strchr(tail, '*') != NULL || strchr(tail, '?') != NULL);

    if (tail_has_wild) {
        if (slash && slash > mapped) {
            size_t dlen = (size_t)(slash - mapped);
            if (dlen >= sizeof dir_path) dlen = sizeof dir_path - 1u;
            memcpy(dir_path, mapped, dlen);
            dir_path[dlen] = '\0';
        } else {
            snprintf(dir_path, sizeof dir_path, "/");
        }
        snprintf(glob_pat, sizeof glob_pat, "%s", tail);
    } else {
        struct stat st;
        if (stat(mapped, &st) == 0 && S_ISDIR(st.st_mode)) {
            snprintf(dir_path, sizeof dir_path, "%s", mapped);
            snprintf(glob_pat, sizeof glob_pat, "*");
        } else if (slash && slash > mapped) {
            size_t dlen = (size_t)(slash - mapped);
            if (dlen >= sizeof dir_path) dlen = sizeof dir_path - 1u;
            memcpy(dir_path, mapped, dlen);
            dir_path[dlen] = '\0';
            snprintf(glob_pat, sizeof glob_pat, "%s", tail);
        } else {
            sim_find_slot_clear(sl);
            return -1;
        }
    }

    DIR *d = opendir(dir_path);
    if (!d) {
        sim_find_slot_clear(sl);
        return -1;
    }

    size_t cap = 32u;
    size_t count = 0u;
    char **names = (char **)malloc(cap * sizeof(char *));
    if (!names) {
        closedir(d);
        sim_find_slot_clear(sl);
        return -1;
    }

    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (!sim_fsys_glob_match(glob_pat, de->d_name)) continue;
        if (count >= SIM_FSYS_FIND_MAX_ENTRIES) break;
        if (count >= cap) {
            size_t ncap = cap * 2u;
            char **tmp = (char **)realloc(names, ncap * sizeof(char *));
            if (!tmp) break;
            names = tmp;
            cap = ncap;
        }
        size_t nlen = strlen(de->d_name);
        char *copy = (char *)malloc(nlen + 1u);
        if (!copy) break;
        memcpy(copy, de->d_name, nlen + 1u);
        names[count++] = copy;
    }
    closedir(d);

    if (count == 0u) {
        free(names);
        sim_find_slot_clear(sl);
        return -1;
    }
    if (count > 1u) {
        qsort(names, count, sizeof(char *), sim_fsys_cmp_strptr);
    }

    snprintf(sl->dir_path, sizeof sl->dir_path, "%s", dir_path);
    sl->names = names;
    sl->count = count;
    sl->pos = 0u;
    return sim_fsys_find_next(find_info);
}

SIM_MAYBE_UNUSED static int sim_fsys_find_first(const char *pat, uint32_t attr_mask, void *find_info)
{
    return sim_fsys_find_first_in_root(sim_fsys_sd_root_prefix(), pat, attr_mask, find_info);
}

#ifndef SIM_CAM_SIM_HOST_TEST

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

/* CmnViewInhUtil::isFactorOn(int inh_id, int factor_id, bool) & isFactorOn_opt (static methods) */
static int sim_inh_factor_on(int inh_id, int factor_id, int flag)
{
    (void)flag;
    return (inh_id == 0x16 && factor_id == 3) ? sim_movie_rec : 0;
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

static int sim_fsys_stat(const char *path, void *stat_buf)
{
    char mapped[512];
    sim_map_fsys_path(path, mapped, sizeof mapped);
    struct stat st;
    if (stat(mapped, &st) != 0) return -1;
    if (stat_buf) {
        unsigned char *sb = (unsigned char *)stat_buf;
        int is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
        uint64_t fsz = is_dir ? 0ull : (uint64_t)st.st_size;
        uint32_t mtime = (uint32_t)st.st_mtime;
        memset(sb, 0, 40);
        memcpy(sb + 8, &fsz, sizeof fsz);
        memcpy(sb + 16, &mtime, sizeof mtime);
        uint8_t fat_attr = is_dir ? 0x10u : 0x20u;
        if (!is_dir && (st.st_mode & 0222) == 0) {
            fat_attr |= 0x01u; /* FAT ATTR_READ_ONLY */
        }
        sb[38] = fat_attr;
    }
    return 0;
}

static int sim_fsys_flush(int fh)
{
    if (fh < 0) return -1;
    return (fsync(fh) == 0 || errno == EINVAL) ? 0 : -1;
}

static int sim_fsys_get_drive_letter(int dev_id)
{
    (void)dev_id;
    return 'B';
}

static uint64_t sim_fsys_sum_dir_bytes(const char *path, int depth)
{
    if (!path || depth > 8) return 0ull;
    DIR *dd = opendir(path);
    if (!dd) return 0ull;
    uint64_t total = 0ull;
    struct dirent *de;
    while ((de = readdir(dd)) != NULL) {
        if (de->d_name[0] == '.' &&
            (de->d_name[1] == '\0' || (de->d_name[1] == '.' && de->d_name[2] == '\0'))) {
            continue;
        }
        char child[512];
        int n = snprintf(child, sizeof child, "%s/%s", path, de->d_name);
        if (n < 0 || (size_t)n >= sizeof child) continue;
        struct stat st;
        if (lstat(child, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            total += sim_fsys_sum_dir_bytes(child, depth + 1);
        } else if (S_ISREG(st.st_mode) && st.st_size > 0) {
            total += (uint64_t)st.st_size;
        }
    }
    closedir(dd);
    return total;
}

static void sim_fsys_compute_sd_stats(uint32_t *out_total_clusters,
                                      uint32_t *out_free_clusters,
                                      uint32_t *out_sec_per_cluster,
                                      uint32_t *out_bytes_per_sec)
{
    /* Virtual 32 GiB SDHC FAT32 geometry: 512B/sector * 64 sectors/cluster = 32 KiB/cluster.
     * Subtract actual /mnt/sd bytes instead of host/initramfs tmpfs statvfs free space. */
    const uint32_t bps = 512u;
    const uint32_t spc = 64u;
    const uint32_t total_cl = 1048576u; /* 32 GiB / 32 KiB */
    const uint64_t cluster_bytes = (uint64_t)bps * (uint64_t)spc;
    uint64_t used_bytes = sim_fsys_sum_dir_bytes(sim_fsys_sd_root_prefix(), 0);
    uint64_t used_cl = (used_bytes + cluster_bytes - 1ull) / cluster_bytes;
    uint32_t free_cl = (used_cl < (uint64_t)total_cl)
        ? (uint32_t)((uint64_t)total_cl - used_cl)
        : 0u;
    if (out_total_clusters)  *out_total_clusters  = total_cl;
    if (out_free_clusters)   *out_free_clusters   = free_cl;
    if (out_sec_per_cluster) *out_sec_per_cluster = spc;
    if (out_bytes_per_sec)   *out_bytes_per_sec   = bps;
}

static int sim_fsys_get_drive_info(int drv_char, void *info)
{
    (void)drv_char;
    if (info) {
        uint32_t total_cl = 0, free_cl = 0, spc = 64u, bps = 512u;
        sim_fsys_compute_sd_stats(&total_cl, &free_cl, &spc, &bps);
        uint32_t *w = (uint32_t *)info;
        memset(info, 0, 32);
        w[0] = total_cl;
        w[1] = free_cl;
        w[2] = total_cl - free_cl;
        w[3] = spc;
        w[4] = bps;
        w[5] = 0x0bu; /* FAT32 */
    }
    return 0;
}

static int sim_fsys_get_device_info(const char *dev, void *info)
{
    (void)dev;
    if (info) {
        uint32_t total_cl = 0, free_cl = 0, spc = 64u, bps = 512u;
        sim_fsys_compute_sd_stats(&total_cl, &free_cl, &spc, &bps);
        uint32_t *w = (uint32_t *)info;
        memset(info, 0, 32);
        w[0] = total_cl * spc; /* total 512B sectors (32 GiB) */
        w[1] = bps;
        w[2] = 1u;             /* media present */
        w[3] = 0u;             /* not write-protected */
    }
    return 0;
}

static int sim_fsys_rename(const char *old_path, const char *new_path)
{
    char old_m[512], new_m[512];
    sim_map_fsys_path(old_path, old_m, sizeof old_m);
    sim_map_fsys_path(new_path, new_m, sizeof new_m);
    return (rename(old_m, new_m) == 0) ? 0 : -1;
}

static int sim_fsys_chmod(const char *path, int mode)
{
    char mapped[512];
    sim_map_fsys_path(path, mapped, sizeof mapped);
    struct stat st;
    if (stat(mapped, &st) != 0) return -1;
    if (S_ISDIR(st.st_mode)) return 0;
    mode_t posix_mode = (mode & 0x01) ? 0444 : 0644; /* FAT ATTR_READ_ONLY <-> 0444 */
    return (chmod(mapped, posix_mode) == 0) ? 0 : -1;
}

static int sim_fsys_get_free_space(int drv_char, uint32_t *info)
{
    (void)drv_char;
    if (info) {
        uint32_t total_cl = 0, free_cl = 0, spc = 64u, bps = 512u;
        sim_fsys_compute_sd_stats(&total_cl, &free_cl, &spc, &bps);
        info[0] = total_cl;
        info[1] = free_cl;
        info[2] = 0u;
        info[3] = spc;
        info[4] = bps;
    }
    return 0;
}

static int sim_fsys_mkdir(const char *path)
{
    char mapped[512];
    sim_map_fsys_path(path, mapped, sizeof mapped);
    return (mkdir(mapped, 0755) == 0 || errno == EEXIST) ? 0 : -1;
}

static int sim_fsys_rmdir(const char *path)
{
    char mapped[512];
    sim_map_fsys_path(path, mapped, sizeof mapped);
    return (rmdir(mapped) == 0) ? 0 : -1;
}

static int sim_fsys_remove(const char *path)
{
    char mapped[512], rel[384];
    sim_map_fsys_path_with_root(sim_fsys_sd_root_prefix(), path,
                                mapped, sizeof mapped, rel, sizeof rel);
    (void)chmod(mapped, 0644);
    if (unlink(mapped) != 0) return -1;
    if (rel[0]) {
        sim_tline(SIM_WIRE_FMT_SD_EVENT, rel);
    }
    sim_fsys_notify_sd_changed(0);
    return 0;
}

static void sim_fsys_rm_tree_under_sd(const char *dir_path, int remove_self, int depth)
{
    if (!dir_path || depth > 8) return;
    const char *root = sim_fsys_sd_root_prefix();
    size_t rlen = strlen(root);
    if (strncmp(dir_path, root, rlen) != 0 ||
        (dir_path[rlen] != '\0' && dir_path[rlen] != '/')) return;
    if (remove_self && (dir_path[rlen] == '\0' || (dir_path[rlen] == '/' && dir_path[rlen + 1] == '\0'))) {
        return; /* Never remove /mnt/sd mount point itself */
    }
    DIR *d = opendir(dir_path);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        char child[640];
        snprintf(child, sizeof child, "%s/%s", dir_path, de->d_name);
        struct stat st;
        if (lstat(child, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            sim_fsys_rm_tree_under_sd(child, 1, depth + 1);
        } else {
            (void)chmod(child, 0644);
            (void)unlink(child);
        }
    }
    closedir(d);
    if (remove_self) {
        (void)rmdir(dir_path);
    }
}

static int sim_fsys_format_sd_card(void)
{
    char dcim[256], d100[256];
    snprintf(dcim, sizeof dcim, "%s/DCIM", sim_fsys_sd_root_prefix());
    snprintf(d100, sizeof d100, "%s/DCIM/100MSDCF", sim_fsys_sd_root_prefix());
    sim_fsys_rm_tree_under_sd(dcim, 0, 0);
    (void)mkdir(dcim, 0755);
    (void)mkdir(d100, 0755);
    sim_tline(SIM_WIRE_FMT_SD_EVENT_FORMAT);
    sim_fsys_notify_sd_changed(1);
    return 0;
}

static int sim_fsys_format(const char *dev, void *opt, int quick, void *cb, void *arg, void *out)
{
    (void)dev; (void)opt; (void)quick; (void)cb; (void)arg; (void)out;
    return sim_fsys_format_sd_card();
}

static int sim_fsys_format_async(const char *dev)
{
    (void)dev;
    return sim_fsys_format_sd_card();
}

static int sim_fsys_mount(const char *dev, uint32_t flag, char *out_drv, void *info)
{
    (void)dev; (void)flag; (void)info;
    if (out_drv) *out_drv = 'B';
    return 0;
}

static int sim_fsys_mount_async(const char *dev)
{
    (void)dev;
    return 0;
}

static int sim_fsys_unmount(int drv_char, int flag)
{
    (void)drv_char; (void)flag;
    return 0;
}

static int sim_fsys_destroy_backup(const char *dev)
{
    (void)dev;
    return 0;
}

static int sim_fsys_set_timestamp(const char *path, const void *ts)
{
    (void)ts;
    char mapped[512];
    sim_map_fsys_path(path, mapped, sizeof mapped);
    if (access(mapped, F_OK) != 0) return -1;
    (void)utimes(mapped, NULL);
    return 0;
}

static int sim_fsys_remove_all(const char *pat, uint32_t attr, void *cb, void *arg)
{
    (void)attr; (void)cb; (void)arg;
    char mapped[512];
    sim_map_fsys_path(pat, mapped, sizeof mapped);
    size_t len = strlen(mapped);
    while (len > 1 && mapped[len - 1] == '/') mapped[--len] = '\0';
    const char *slash = strrchr(mapped, '/');
    char dir_path[256], glob_pat[128];
    if (slash && slash > mapped) {
        size_t dlen = (size_t)(slash - mapped);
        if (dlen >= sizeof dir_path) dlen = sizeof dir_path - 1u;
        memcpy(dir_path, mapped, dlen);
        dir_path[dlen] = '\0';
        snprintf(glob_pat, sizeof glob_pat, "%s", slash + 1);
    } else {
        snprintf(dir_path, sizeof dir_path, "%s", sim_fsys_sd_root_prefix());
        snprintf(glob_pat, sizeof glob_pat, "*");
    }
    DIR *d = opendir(dir_path);
    if (!d) return 0;
    const char *root = sim_fsys_sd_root_prefix();
    size_t rlen = strlen(root);
    int removed = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (!sim_fsys_glob_match(glob_pat, de->d_name)) continue;
        char full[640];
        snprintf(full, sizeof full, "%s/%s", dir_path, de->d_name);
        struct stat st;
        if (stat(full, &st) != 0 || S_ISDIR(st.st_mode)) continue;
        (void)chmod(full, 0644);
        if (unlink(full) == 0) {
            removed++;
            if (strncmp(full, root, rlen) == 0 && full[rlen] == '/') {
                sim_tline(SIM_WIRE_FMT_SD_EVENT, full + rlen + 1);
            }
        }
    }
    closedir(d);
    if (removed > 0) sim_fsys_notify_sd_changed(0);
    return 0;
}

static int sim_fsys_rmdir_recursive(const char *path)
{
    char mapped[512];
    sim_map_fsys_path(path, mapped, sizeof mapped);
    size_t len = strlen(mapped);
    while (len > 1 && mapped[len - 1] == '/') mapped[--len] = '\0';
    sim_fsys_rm_tree_under_sd(mapped, 1, 0);
    sim_fsys_notify_sd_changed(0);
    return 0;
}

static int sim_fsys_chmod_all(const char *pat, uint32_t attr, void *cb, void *arg)
{
    (void)cb; (void)arg;
    char mapped[512];
    sim_map_fsys_path(pat, mapped, sizeof mapped);
    const char *slash = strrchr(mapped, '/');
    if (!slash || slash == mapped) return 0;
    char dir_path[256], glob_pat[128];
    size_t dlen = (size_t)(slash - mapped);
    if (dlen >= sizeof dir_path) dlen = sizeof dir_path - 1u;
    memcpy(dir_path, mapped, dlen);
    dir_path[dlen] = '\0';
    snprintf(glob_pat, sizeof glob_pat, "%s", slash + 1);
    DIR *d = opendir(dir_path);
    if (!d) return 0;
    mode_t posix_mode = (attr & 0x01u) ? 0444 : 0644;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (!sim_fsys_glob_match(glob_pat, de->d_name)) continue;
        char full[640];
        snprintf(full, sizeof full, "%s/%s", dir_path, de->d_name);
        struct stat st;
        if (stat(full, &st) == 0 && !S_ISDIR(st.st_mode)) {
            (void)chmod(full, posix_mode);
        }
    }
    closedir(d);
    return 0;
}

static int sim_fsys_get_volume_label(int drv_char, char *buf, uint32_t sz)
{
    (void)drv_char;
    if (buf && sz > 0u) {
        snprintf(buf, sz, "SIM_SD");
    }
    return 0;
}

/* ============================================================================
 * Universal Layer 1 MWF::ObjIf::* NULL-Handle Guard (LD_PRELOAD + RTLD_NEXT)
 * Prevents SIGSEGV in libMWF.so when TopologyManagerIf::getObject() returns
 * NULL for disabled/absent hardware DSP/network services, returning authentic
 * Sony MWF::ERR_INVALID_PARAM (3).
 * ============================================================================ */
#define SIM_MWF_ERR_INVALID_PARAM 3

#define SIM_MWF_GUARD_1(cname, mangled) \
    int cname(void *h) __asm__(mangled); \
    int cname(void *h) { \
        if (!h) return SIM_MWF_ERR_INVALID_PARAM; \
        static void *real_p = NULL; \
        void *p = __sync_fetch_and_add(&real_p, 0); \
        if (!p) { \
            p = dlsym(RTLD_NEXT, mangled); \
            if (p) (void)__sync_lock_test_and_set(&real_p, p); \
        } \
        int (*fn)(void *) = (int (*)(void *))p; \
        return fn ? fn(h) : SIM_MWF_ERR_INVALID_PARAM; \
    }

#define SIM_MWF_GUARD_2(cname, mangled) \
    int cname(void *h, void *a1) __asm__(mangled); \
    int cname(void *h, void *a1) { \
        if (!h) return SIM_MWF_ERR_INVALID_PARAM; \
        static void *real_p = NULL; \
        void *p = __sync_fetch_and_add(&real_p, 0); \
        if (!p) { \
            p = dlsym(RTLD_NEXT, mangled); \
            if (p) (void)__sync_lock_test_and_set(&real_p, p); \
        } \
        int (*fn)(void *, void *) = (int (*)(void *, void *))p; \
        return fn ? fn(h, a1) : SIM_MWF_ERR_INVALID_PARAM; \
    }

#define SIM_MWF_GUARD_3(cname, mangled) \
    int cname(void *h, void *a1, void *a2) __asm__(mangled); \
    int cname(void *h, void *a1, void *a2) { \
        if (!h) return SIM_MWF_ERR_INVALID_PARAM; \
        static void *real_p = NULL; \
        void *p = __sync_fetch_and_add(&real_p, 0); \
        if (!p) { \
            p = dlsym(RTLD_NEXT, mangled); \
            if (p) (void)__sync_lock_test_and_set(&real_p, p); \
        } \
        int (*fn)(void *, void *, void *) = (int (*)(void *, void *, void *))p; \
        return fn ? fn(h, a1, a2) : SIM_MWF_ERR_INVALID_PARAM; \
    }

#define SIM_MWF_GUARD_4(cname, mangled) \
    int cname(void *h, void *a1, void *a2, void *a3) __asm__(mangled); \
    int cname(void *h, void *a1, void *a2, void *a3) { \
        if (!h) return SIM_MWF_ERR_INVALID_PARAM; \
        static void *real_p = NULL; \
        void *p = __sync_fetch_and_add(&real_p, 0); \
        if (!p) { \
            p = dlsym(RTLD_NEXT, mangled); \
            if (p) (void)__sync_lock_test_and_set(&real_p, p); \
        } \
        int (*fn)(void *, void *, void *, void *) = (int (*)(void *, void *, void *, void *))p; \
        return fn ? fn(h, a1, a2, a3) : SIM_MWF_ERR_INVALID_PARAM; \
    }

SIM_MWF_GUARD_2(sim_mwf_issue_cmd_async,  "_ZN3MWF5ObjIf17IssueCommandAsyncEPvPNS_6ObjMsgE")
SIM_MWF_GUARD_3(sim_mwf_issue_cmd_sync,   "_ZN3MWF5ObjIf16IssueCommandSyncEPvPNS_6ObjMsgES3_")
SIM_MWF_GUARD_1(sim_mwf_start_object,     "_ZN3MWF5ObjIf11StartObjectEPv")
SIM_MWF_GUARD_1(sim_mwf_stop_object,      "_ZN3MWF5ObjIf10StopObjectEPv")
SIM_MWF_GUARD_1(sim_mwf_resume_object1,   "_ZN3MWF5ObjIf12ResumeObjectEPv")
SIM_MWF_GUARD_2(sim_mwf_resume_object2,   "_ZN3MWF5ObjIf12ResumeObjectEPvPNS_6ObjMsgE")
SIM_MWF_GUARD_1(sim_mwf_suspend_object1,  "_ZN3MWF5ObjIf13SuspendObjectEPv")
SIM_MWF_GUARD_2(sim_mwf_suspend_object2,  "_ZN3MWF5ObjIf13SuspendObjectEPvPNS_6ObjMsgE")
SIM_MWF_GUARD_2(sim_mwf_set_event_sender, "_ZN3MWF5ObjIf14SetEventSenderEPvPNS_11EventSenderE")
SIM_MWF_GUARD_4(sim_mwf_connect_pin,      "_ZN3MWF5ObjIf10ConnectPinEPvPNS_6ObjMsgES1_PNS_15ObjStatusViewerE")
SIM_MWF_GUARD_2(sim_mwf_disconnect_pin,   "_ZN3MWF5ObjIf13DisconnectPinEPvPNS_6ObjMsgE")

void *sim_mwf_get_pin(void *h, void *msg, int *err_cd)
    __asm__("_ZN3MWF5ObjIf6GetPinEPvPNS_6ObjMsgEPNS_5ErrCdE");
void *sim_mwf_get_pin(void *h, void *msg, int *err_cd)
{
    if (!h) {
        if (err_cd) *err_cd = SIM_MWF_ERR_INVALID_PARAM;
        return NULL;
    }
    static void *real_p = NULL;
    void *p = __sync_fetch_and_add(&real_p, 0);
    if (!p) {
        p = dlsym(RTLD_NEXT, "_ZN3MWF5ObjIf6GetPinEPvPNS_6ObjMsgEPNS_5ErrCdE");
        if (p) (void)__sync_lock_test_and_set(&real_p, p);
    }
    void *(*fn)(void *, void *, int *) = (void *(*)(void *, void *, int *))p;
    if (!fn) {
        if (err_cd) *err_cd = SIM_MWF_ERR_INVALID_PARAM;
        return NULL;
    }
    return fn(h, msg, err_cd);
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

static int sim_patch_sym_list_or_off(void *handle, const char *const *syms,
                                     uintptr_t fallback_addr, uintptr_t target)
{
    if (handle && syms) {
        for (size_t i = 0; syms[i]; ++i) {
            if (sim_thumb_patch_sym(handle, syms[i], target)) return 1;
        }
    }
    if (fallback_addr) {
        sim_thumb_patch_addr(fallback_addr, target);
        return 1;
    }
    return 0;
}

static void sim_install_cam_stubs(void)
{
    static int obj_done = 0, vw_done = 0, fsys_done = 0;

    if (!obj_done) {
        void *h_obj = dlopen("/usr/lib/libObj.so", RTLD_NOW | RTLD_NOLOAD);
        if (!h_obj) h_obj = dlopen("libObj.so", RTLD_NOW | RTLD_NOLOAD);
        if (h_obj) {
            int c = 0;
            c += sim_thumb_patch_sym(h_obj, "_ZN12SvcCautionIF12IsCautionHitEt", (uintptr_t)sim_ret0);
            c += sim_thumb_patch_sym(h_obj, "_ZN12SvcCautionIF13GetHitCautionEt", (uintptr_t)sim_ret0);
            obj_done = 1;
            sim_tline("SIM_CAM_OBJ patched=%d\n", c);
        }
    }

    if (!vw_done && views_base) {
        void *h_vw = dlopen("/usr/lib/viewUnified2.so", RTLD_LAZY | RTLD_NOLOAD);
        if (!h_vw) h_vw = dlopen("libviewUnified2.so", RTLD_LAZY | RTLD_NOLOAD);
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

            /* Remaining firmware inhibition paths (#99, #101, #105) */
            c += sim_thumb_patch_sym(h_vw, "_ZN14CmnViewInhUtil10isFactorOnEiib", (uintptr_t)sim_inh_factor_on);
            c += sim_thumb_patch_sym(h_vw, "_ZN14CmnViewInhUtil14isFactorOn_optEiibb", (uintptr_t)sim_inh_factor_on);
            c += sim_thumb_patch_sym(h_vw, "_ZN22CmnViewModelWrpInhData14getInfoInhDataEi", (uintptr_t)sim_ret0);

            static const char *const sym_card_locked[] = {
                "_ZN18WrapperSettingUtil12isCardLockedEv",
                "_ZN18WrapperSettingUtil12isCardLockedEP15ViewBaseProduct",
                "_ZN18WrapperSettingUtil12isCardLockedEi",
                NULL
            };
            static const char *const sym_card_ro[] = {
                "_ZN18WrapperSettingUtil14isCardReadOnlyEv",
                "_ZN18WrapperSettingUtil14isCardReadOnlyEP15ViewBaseProduct",
                "_ZN18WrapperSettingUtil14isCardReadOnlyEi",
                NULL
            };
            static const char *const sym_card_unw[] = {
                "_ZN18WrapperSettingUtil16isCardUnWritableEv",
                "_ZN18WrapperSettingUtil16isCardUnWritableEP15ViewBaseProduct",
                "_ZN18WrapperSettingUtil16isCardUnWritableEi",
                NULL
            };
            static const char *const sym_card_full[] = {
                "_ZN18WrapperSettingUtil16isMemoryCardFullEv",
                "_ZN18WrapperSettingUtil16isMemoryCardFullEP15ViewBaseProduct",
                "_ZN18WrapperSettingUtil16isMemoryCardFullEi",
                NULL
            };
#if defined(SIM_GEN1_P_VIEW_MANAGER) && (SIM_GEN1_P_VIEW_MANAGER == 0x149221cu)
            c += sim_patch_sym_list_or_off(h_vw, sym_card_locked, views_base + 0x6e4947u, (uintptr_t)sim_ret0);
            c += sim_patch_sym_list_or_off(h_vw, sym_card_ro,     views_base + 0x6e495fu, (uintptr_t)sim_ret0);
            c += sim_patch_sym_list_or_off(h_vw, sym_card_unw,    views_base + 0x6e4883u, (uintptr_t)sim_ret0);
            c += sim_patch_sym_list_or_off(h_vw, sym_card_full,   views_base + 0x6e4979u, (uintptr_t)sim_ret0);
#else
            c += sim_patch_sym_list_or_off(h_vw, sym_card_locked, 0u, (uintptr_t)sim_ret0);
            c += sim_patch_sym_list_or_off(h_vw, sym_card_ro,     0u, (uintptr_t)sim_ret0);
            c += sim_patch_sym_list_or_off(h_vw, sym_card_unw,    0u, (uintptr_t)sim_ret0);
            c += sim_patch_sym_list_or_off(h_vw, sym_card_full,   0u, (uintptr_t)sim_ret0);
#endif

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
        if (!h_fs) h_fs = dlopen("/usr/lib/libInfraFsys.so", RTLD_LAZY | RTLD_NOLOAD);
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
            c += sim_thumb_patch_sym(h_fs, "Fsys_Stat", (uintptr_t)sim_fsys_stat);
            c += sim_thumb_patch_sym(h_fs, "Fsys_Flush", (uintptr_t)sim_fsys_flush);
            c += sim_thumb_patch_sym(h_fs, "Fsys_GetDriveLetter", (uintptr_t)sim_fsys_get_drive_letter);
            c += sim_thumb_patch_sym(h_fs, "Fsys_GetDriveInfo", (uintptr_t)sim_fsys_get_drive_info);
            c += sim_thumb_patch_sym(h_fs, "Fsys_GetDeviceInfo", (uintptr_t)sim_fsys_get_device_info);
            c += sim_thumb_patch_sym(h_fs, "Fsys_Rename", (uintptr_t)sim_fsys_rename);
            c += sim_thumb_patch_sym(h_fs, "Fsys_Chmod", (uintptr_t)sim_fsys_chmod);
            c += sim_thumb_patch_sym(h_fs, "Fsys_ChmodAll", (uintptr_t)sim_fsys_chmod_all);
            c += sim_thumb_patch_sym(h_fs, "Fsys_Rmdir", (uintptr_t)sim_fsys_rmdir);
            c += sim_thumb_patch_sym(h_fs, "Fsys_RmdirRecursive", (uintptr_t)sim_fsys_rmdir_recursive);
            c += sim_thumb_patch_sym(h_fs, "Fsys_RemoveAll", (uintptr_t)sim_fsys_remove_all);
            c += sim_thumb_patch_sym(h_fs, "Fsys_Format", (uintptr_t)sim_fsys_format);
            c += sim_thumb_patch_sym(h_fs, "Fsys_FormatAsync", (uintptr_t)sim_fsys_format_async);
            c += sim_thumb_patch_sym(h_fs, "Fsys_Mount", (uintptr_t)sim_fsys_mount);
            c += sim_thumb_patch_sym(h_fs, "Fsys_MountAsync", (uintptr_t)sim_fsys_mount_async);
            c += sim_thumb_patch_sym(h_fs, "Fsys_Unmount", (uintptr_t)sim_fsys_unmount);
            c += sim_thumb_patch_sym(h_fs, "Fsys_DestroyBackup", (uintptr_t)sim_fsys_destroy_backup);
            c += sim_thumb_patch_sym(h_fs, "Fsys_SetTimeStamp", (uintptr_t)sim_fsys_set_timestamp);
            c += sim_thumb_patch_sym(h_fs, "Fsys_GetVolumeLabel", (uintptr_t)sim_fsys_get_volume_label);
            c += sim_thumb_patch_sym(h_fs, "Fsys_SetVolumeLabel", (uintptr_t)sim_ret0);
            fsys_done = 1;
            sim_tline("SIM_CAM_FSYS patched=%d\n", c);
        }
    }
}

#endif /* !SIM_CAM_SIM_HOST_TEST */

#endif
