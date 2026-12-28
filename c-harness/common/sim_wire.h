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
