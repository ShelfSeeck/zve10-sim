/* Portable low-level UART transport primitives shared across Gen1/Gen2/Gen3. */
#ifndef SIM_WIRE_H
#define SIM_WIRE_H

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#ifndef SIM_MAYBE_UNUSED
#if defined(__GNUC__) || defined(__clang__)
#define SIM_MAYBE_UNUSED __attribute__((unused))
#else
#define SIM_MAYBE_UNUSED
#endif
#endif

struct sim_kernel_termios {
    uint32_t iflag, oflag, cflag, lflag;
    unsigned char line, cc[19];
};

struct sim_line_reader {
    char rbuf[8192];
    size_t rpos;
    size_t rlen;
};

#define SIM_READLINE_OK       0
#define SIM_READLINE_TOO_LONG 1
#define SIM_READLINE_EOF     -1

/* Shared virtual camera stack wire commands and response/event formats. */
#define SIM_WIRE_CMD_CAM_SET       "CAM_SET "
#define SIM_WIRE_CMD_CAM_FLASH     "CAM_FLASH "
#define SIM_WIRE_CMD_CAM_QUERY     "CAM_QUERY"
#define SIM_WIRE_CMD_CAM_SHOT_SYNC "CAM_SHOT_SYNC "
#define SIM_WIRE_CMD_SD_RESCAN     "SD_RESCAN"

#define SIM_WIRE_FMT_CAM_STATE \
    "SIM_CAM_STATE exp_mode=%d iso=%d shutter_num=%d shutter_den=%d aperture_x10=%d ev_x10=%d " \
    "wb_mode=%d wb_kelvin=%d wb_ab=%d wb_gm=%d style=%d pp=%d " \
    "flash_mode=%d flash_comp_x10=%d flash_ready=%d focal_x10=%d focus_mode=%d focus_dist_cm=%d " \
    "metering=%d af_area=%d drive=%d dro=%d silent=%d ss_still=%d ss_movie=%d audio_lvl=%d " \
    "aspect=%d wb_fw=%d cs=%d touch_x=%d touch_y=%d cleaning=%d\n"
#define SIM_WIRE_FMT_CAM_EV_AF_LOCK \
    "SIM_CAM_EVENT af_lock locked=%d focus_dist_cm=%d\n"
#define SIM_WIRE_FMT_CAM_EV_CAPTURE \
    "SIM_CAM_EVENT capture flash_fired=%d focal_x10=%d aperture_x10=%d shutter_num=%d shutter_den=%d iso=%d\n"
#define SIM_WIRE_FMT_CAM_EV_ZOOM \
    "SIM_CAM_EVENT zoom focal_x10=%d\n"
#define SIM_WIRE_FMT_CAM_EV_FLASH \
    "SIM_CAM_EVENT flash fired=%d\n"
#define SIM_WIRE_FMT_CAM_EV_CLEANING \
    "SIM_CAM_EVENT cleaning %s\n"
#define SIM_WIRE_FMT_PB_EVENT \
    "SIM_PB_EVENT %s idx=%d total=%d path=%s\n"
#define SIM_WIRE_FMT_PB_EVENT_CLOSE \
    "SIM_PB_EVENT close\n"
#define SIM_WIRE_FMT_SD_EVENT \
    "SIM_SD_EVENT remove %s\n"
#define SIM_WIRE_FMT_SD_EVENT_FORMAT \
    "SIM_SD_EVENT format\n"

/* Parse next whitespace-separated "key=value" token from *cursor.
 * Returns 1 on valid k=v, 0 on end-of-string, -1 on malformed/overlong token. */
SIM_MAYBE_UNUSED static int sim_wire_next_kv(const char **cursor,
                                             char *key, size_t key_cap,
                                             char *val, size_t val_cap)
{
    if (!cursor || !*cursor || !key || !val || key_cap < 2u || val_cap < 2u) return -1;
    const char *p = *cursor;
    while (*p == ' ' || *p == '\t') ++p;
    if (*p == '\0') {
        *cursor = p;
        return 0;
    }
    const char *tok_start = p;
    while (*p != '\0' && *p != ' ' && *p != '\t') ++p;
    const char *tok_end = p;
    *cursor = p;

    const char *eq = NULL;
    for (const char *q = tok_start; q < tok_end; ++q) {
        if (*q == '=') {
            eq = q;
            break;
        }
    }
    if (!eq || eq == tok_start || eq + 1 >= tok_end) return -1;
    size_t klen = (size_t)(eq - tok_start);
    size_t vlen = (size_t)(tok_end - (eq + 1));
    if (klen >= key_cap || vlen >= val_cap) return -1;
    memcpy(key, tok_start, klen);
    key[klen] = '\0';
    memcpy(val, eq + 1, vlen);
    val[vlen] = '\0';
    return 1;
}

/* Strict base-10 signed 32-bit integer parser (rejects trailing garbage / overflow). */
SIM_MAYBE_UNUSED static int sim_wire_parse_i32(const char *s, int *out)
{
    if (!s || !*s || !out) return -1;
    char *end = NULL;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (end == s || *end != '\0' || errno == ERANGE) return -1;
    if (v < INT32_MIN || v > INT32_MAX) return -1;
    *out = (int)v;
    return 0;
}

static int sim_transport_fd = -1;
static pthread_mutex_t sim_tline_mtx = PTHREAD_MUTEX_INITIALIZER;

static inline long sim_gettid(void)
{
#ifdef SYS_gettid
    return (long)syscall(SYS_gettid);
#else
    return (long)syscall(224);
#endif
}

static inline int sim_open_raw(const char *path, int flags, mode_t mode)
{
#if defined(SYS_open)
    return (int)syscall(SYS_open, path, flags, (unsigned int)mode);
#else
    return (int)syscall(SYS_openat, AT_FDCWD, path, flags, (unsigned int)mode);
#endif
}

static inline uint64_t sim_mono_ms(void)
{
    struct timespec ts;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &ts) == 0) {
        return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull;
    }
    return 0;
}

SIM_MAYBE_UNUSED static int sim_tline(const char *fmt, ...)
{
    char line[4096];
    va_list ap;
    va_start(ap, fmt);
    int len = vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (len <= 0 || (size_t)len >= sizeof line) return -1;
    int fd = __sync_fetch_and_add(&sim_transport_fd, 0);
    if (fd < 0) fd = 2;
    pthread_mutex_lock(&sim_tline_mtx);
    for (size_t off = 0; off < (size_t)len;) {
        ssize_t w = write(fd, line + off, (size_t)len - off);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) {
            pthread_mutex_unlock(&sim_tline_mtx);
            return -1;
        }
        off += (size_t)w;
    }
    pthread_mutex_unlock(&sim_tline_mtx);
    return 0;
}

SIM_MAYBE_UNUSED static int sim_tioctl(int fd, unsigned long req, void *val)
{
    int rc;
    do { rc = ioctl(fd, req, val); } while (rc < 0 && errno == EINTR);
    return rc;
}

/* Stateful line reader: discards overlong lines up to '\n' and returns
 * SIM_READLINE_TOO_LONG (1) instead of killing the transport loop. */
SIM_MAYBE_UNUSED static int sim_treadline(struct sim_line_reader *rd, int fd, char *buf, size_t cap)
{
    if (!rd || !buf || cap == 0) return SIM_READLINE_EOF;
    size_t n = 0;
    int overflow = 0;
    for (;;) {
        while (rd->rpos < rd->rlen) {
            char ch = rd->rbuf[rd->rpos++];
            if (ch == '\r') continue;
            if (ch == '\n') {
                if (overflow) {
                    buf[0] = '\0';
                    return SIM_READLINE_TOO_LONG;
                }
                buf[n] = '\0';
                return SIM_READLINE_OK;
            }
            if (!overflow) {
                if (n + 1 >= cap) {
                    overflow = 1;
                } else {
                    buf[n++] = ch;
                }
            }
        }
        rd->rpos = 0;
        rd->rlen = 0;
        ssize_t r = read(fd, rd->rbuf, sizeof rd->rbuf);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return SIM_READLINE_EOF;
        rd->rlen = (size_t)r;
    }
}

#endif
