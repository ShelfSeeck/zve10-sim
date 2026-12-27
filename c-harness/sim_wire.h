/* Low-level UART transport primitives, symbol lookup, and Sony ViewRoot helper. */
#ifndef SIM_WIRE_H
#define SIM_WIRE_H

#include <dlfcn.h>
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

static inline uint64_t sim_mono_ms(void)
{
    struct timespec ts;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &ts) == 0) {
        return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull;
    }
    return 0;
}

static int sim_tline(const char *fmt, ...)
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

static int sim_tioctl(int fd, unsigned long req, void *val)
{
    int rc;
    do { rc = ioctl(fd, req, val); } while (rc < 0 && errno == EINTR);
    return rc;
}

/* Stateful line reader: discards overlong lines up to '\n' and returns
 * SIM_READLINE_TOO_LONG (1) instead of killing the transport loop. */
static int sim_treadline(struct sim_line_reader *rd, int fd, char *buf, size_t cap)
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

static void *sim_resolve_sym(const char *sym)
{
    void *p = dlsym(RTLD_DEFAULT, sym);
    if (!p) {
        void *h = dlopen("/usr/lib/libObj.so", RTLD_NOLOAD | RTLD_LAZY);
        if (h) p = dlsym(h, sym);
    }
    if (!p && views_base) {
        void *h = dlopen("/usr/lib/viewUnified2.so", RTLD_NOLOAD | RTLD_LAZY);
        if (h) p = dlsym(h, sym);
    }
    return p;
}

/* Shared 43-slot Sony ViewManager lookup for root view (0xa3).
 * Special check_id == 0xFFFFFFFFu checks for any native menu view (0x11/0x5a/0xba). */
#define SIM_VIEW_CHECK_ANY_MENU 0xFFFFFFFFu

static uintptr_t sim_find_view_root(uintptr_t obj_b, uintptr_t *out_mgr,
                                    unsigned check_id, int *has_check)
{
    if (out_mgr) *out_mgr = 0;
    if (has_check) *has_check = 0;
    if (!obj_b) return 0;
    uintptr_t manager = *(uint32_t *)(obj_b + 0x149221c);
    if (!manager || *(uint32_t *)manager != 43u) return 0;
    const uint32_t *slots = (const uint32_t *)(uintptr_t)*(uint32_t *)(manager + 32);
    if (!slots) return 0;
    if (out_mgr) *out_mgr = manager;
    uintptr_t root = 0;
    for (unsigned i = 0; i < 43u; ++i) {
        uintptr_t entry = slots[i * 4u + 1u];
        if (!entry) continue;
        unsigned id = slots[i * 4u + 2u];
        if (has_check && check_id) {
            if (check_id == SIM_VIEW_CHECK_ANY_MENU) {
                if (id == 0x11u || id == 0x5au || id == 0xbau) *has_check = 1;
            } else if (id == check_id) {
                *has_check = 1;
            }
        }
        if (id == 0xa3u) root = entry;
    }
    return root;
}

#endif
