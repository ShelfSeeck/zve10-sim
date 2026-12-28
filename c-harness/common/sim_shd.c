/* Standalone clean-environment shell runner daemon (+ safe pidof/ps applets).
 * Portable across ARMv7 (GLIBC <= 2.11), AArch64 (GLIBC <= 2.17), and Linux hosts.
 *
 * 1. Daemon mode ("sim-shd"):
 *    Launched from /init without LD_PRELOAD so SH_EXEC never forks inside guest UI.
 *    Listens on /tmp/.sim_shd.sock, accepts "<id> <timeout_s>\n", executes
 *    "/bin/sh /tmp/.sim_sh_<id>.sh </dev/null >/tmp/.sim_sh_<id>.out 2>/tmp/.sim_sh_<id>.err"
 *    with PATH prepending /tmp/.sim_bin, enforces CLOCK_MONOTONIC timeout via
 *    kill(-pid, SIGKILL), and replies "<rc>\n".
 *
 * 2. Safe "pidof" / "ps" applets (symlinked into /tmp/.sim_bin/):
 *    Probe /proc/<pid>/{status,cmdline} directly by numeric PID (zero opendir("/proc") /
 *    getdents64("/proc") calls), avoiding stale proc_dir_entry Oopses on older kernels.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef SIM_SHD_SOCK_PATH
#define SIM_SHD_SOCK_PATH "/tmp/.sim_shd.sock"
#endif

#ifndef SIM_SHD_BIN_DIR
#define SIM_SHD_BIN_DIR "/tmp/.sim_bin"
#endif

#ifndef SIM_SHD_TMP_DIR
#define SIM_SHD_TMP_DIR "/tmp"
#endif

#ifndef SIM_SHD_UNUSED
#if defined(__GNUC__) || defined(__clang__)
#define SIM_SHD_UNUSED __attribute__((unused))
#else
#define SIM_SHD_UNUSED
#endif
#endif

static uint64_t shd_mono_ms(void)
{
    struct timespec ts;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &ts) == 0) {
        return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull;
    }
    return 0;
}

static ssize_t shd_read_file(const char *path, char *buf, size_t cap)
{
    if (!path || !buf || cap == 0) return -1;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t total = 0;
    while (total + 1u < cap) {
        ssize_t r = read(fd, buf + total, cap - 1u - total);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        total += (size_t)r;
    }
    close(fd);
    buf[total] = '\0';
    return (ssize_t)total;
}

static const char *shd_basename(const char *p)
{
    if (!p) return "";
    const char *s = strrchr(p, '/');
    return s ? (s + 1) : p;
}

static void shd_compute_pid_range(int self, int last_pid, int *out_min, int *out_max)
{
    int clamped_self = (self <= 0) ? 1 : self;
    int top = clamped_self;
    if (last_pid > top) top = last_pid;

    if (top <= 32768) {
        int max_p = top + 128;
        if (max_p < 512) max_p = 512;
        if (max_p > 32768) max_p = 32768;
        *out_min = 1;
        *out_max = max_p;
        return;
    }

    /* 64-bit / high pid_max hosts: keep a bounded 32K window around recent PIDs. */
    int max_p = (top > 4194304 - 128) ? 4194304 : (top + 128);
    int min_p = max_p - 32767;
    if (min_p < 1) min_p = 1;
    *out_min = min_p;
    *out_max = max_p;
}

SIM_SHD_UNUSED static void shd_pid_scan_range(int *out_min, int *out_max)
{
    int self = (int)getpid();
    int last_pid = 0;
    char lbuf[128];
    if (shd_read_file("/proc/loadavg", lbuf, sizeof lbuf) > 0) {
        char *sp = strrchr(lbuf, ' ');
        if (sp) last_pid = atoi(sp + 1);
    }
    shd_compute_pid_range(self, last_pid, out_min, out_max);
}

/* Read /proc/<pid>/status to verify thread-group leader (Tgid == pid) and extract Name.
 * Returns 0 iff pid is a thread-group leader (real process, not a worker thread TID). */
static int shd_read_proc_leader(int pid, char *comm, size_t cap)
{
    if (pid <= 0 || !comm || cap < 2u) return -1;
    char spath[64], sbuf[512];
    snprintf(spath, sizeof spath, "/proc/%d/status", pid);
    if (shd_read_file(spath, sbuf, sizeof sbuf) <= 0) return -1;

    int tgid = -1;
    comm[0] = '\0';
    const char *p = sbuf;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len > 5u && memcmp(p, "Name:", 5) == 0) {
            const char *v = p + 5;
            const char *end = p + len;
            while (v < end && (*v == ' ' || *v == '\t')) ++v;
            size_t n = (size_t)(end - v);
            if (n >= cap) n = cap - 1u;
            memcpy(comm, v, n);
            comm[n] = '\0';
        } else if (len > 5u && memcmp(p, "Tgid:", 5) == 0) {
            tgid = atoi(p + 5);
            break;
        }
        if (!nl) break;
        p = nl + 1;
    }
    if (tgid != pid || !comm[0]) return -1;
    return 0;
}

SIM_SHD_UNUSED static int applet_pidof(int argc, char **argv)
{
    int single = 0;
    int first_arg = 1;
    while (first_arg < argc && argv[first_arg][0] == '-') {
        if (strcmp(argv[first_arg], "-s") == 0) single = 1;
        first_arg++;
    }
    if (first_arg >= argc) return 1;

    int self_pid = (int)getpid();
    int min_p = 1, max_p = 512;
    shd_pid_scan_range(&min_p, &max_p);
    int found = 0;

    for (int pid = max_p; pid >= min_p; --pid) {
        if (pid == self_pid) continue;
        char comm[64];
        if (shd_read_proc_leader(pid, comm, sizeof comm) != 0) continue;

        char cpath[64], cbuf[256];
        const char *arg0_base = "";
        snprintf(cpath, sizeof cpath, "/proc/%d/cmdline", pid);
        ssize_t clen = shd_read_file(cpath, cbuf, sizeof cbuf);
        if (clen > 0 && cbuf[0]) {
            arg0_base = shd_basename(cbuf);
        }

        int matched = 0;
        for (int a = first_arg; a < argc; ++a) {
            const char *want = shd_basename(argv[a]);
            if (strcmp(comm, want) == 0 ||
                (arg0_base[0] && strcmp(arg0_base, want) == 0) ||
                (clen > 0 && strcmp(cbuf, argv[a]) == 0)) {
                matched = 1;
                break;
            }
        }
        if (matched) {
            if (found) fputc(' ', stdout);
            fprintf(stdout, "%d", pid);
            found = 1;
            if (single) break;
        }
    }
    if (found) {
        fputc('\n', stdout);
        fflush(stdout);
        return 0;
    }
    return 1;
}

SIM_SHD_UNUSED static int applet_ps(void)
{
    int min_p = 1, max_p = 512;
    shd_pid_scan_range(&min_p, &max_p);
    fputs("  PID TTY          TIME CMD\n", stdout);
    for (int pid = min_p; pid <= max_p; ++pid) {
        char comm[64];
        if (shd_read_proc_leader(pid, comm, sizeof comm) != 0) continue;

        char cpath[64], cbuf[256];
        snprintf(cpath, sizeof cpath, "/proc/%d/cmdline", pid);
        ssize_t clen = shd_read_file(cpath, cbuf, sizeof cbuf);
        if (clen > 0 && cbuf[0]) {
            for (ssize_t i = 0; i < clen; ++i) {
                if (cbuf[i] == '\0') cbuf[i] = ' ';
            }
            while (clen > 0 && cbuf[clen - 1] == ' ') cbuf[--clen] = '\0';
            fprintf(stdout, "%5d ?        00:00:00 %s\n", pid, cbuf);
        } else {
            fprintf(stdout, "%5d ?        00:00:00 [%s]\n", pid, comm);
        }
    }
    fflush(stdout);
    return 0;
}

SIM_SHD_UNUSED static void shd_setup_safe_applets(const char *bin_dir)
{
    char self_exe[256];
    ssize_t n = readlink("/proc/self/exe", self_exe, sizeof self_exe - 1u);
    if (n <= 0) {
        snprintf(self_exe, sizeof self_exe, "/usr/bin/sim-shd");
    } else {
        self_exe[n] = '\0';
    }
    (void)mkdir(bin_dir, 0755);
    static const char *const names[] = {"pidof", "ps"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i) {
        char linkp[320];
        int ln = snprintf(linkp, sizeof linkp, "%s/%s", bin_dir, names[i]);
        if (ln > 0 && (size_t)ln < sizeof linkp) {
            (void)unlink(linkp);
            (void)symlink(self_exe, linkp);
        }
    }
    const char *old_path = getenv("PATH");
    char new_path[1024];
    int pn;
    if (old_path && *old_path) {
        pn = snprintf(new_path, sizeof new_path, "%s:%s", bin_dir, old_path);
    } else {
        pn = snprintf(new_path, sizeof new_path, "%s:/bin:/sbin:/usr/bin:/usr/sbin", bin_dir);
    }
    if (pn > 0 && (size_t)pn < sizeof new_path) {
        (void)setenv("PATH", new_path, 1);
    }
}

static int shd_write_all(int fd, const void *buf, size_t len)
{
    const unsigned char *p = (const unsigned char *)buf;
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, p + off, len - off);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return -1;
        off += (size_t)w;
    }
    return 0;
}

static int shd_read_line(int fd, char *buf, size_t cap, int timeout_ms)
{
    if (!buf || cap == 0) return -1;
    size_t n = 0;
    uint64_t deadline = shd_mono_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 1);
    while (n + 1u < cap) {
        uint64_t now = shd_mono_ms();
        if (now >= deadline) return -1;
        uint64_t rem = deadline - now;
        int wait_ms = (rem > 200ull) ? 200 : (int)rem;
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, wait_ms);
        if (pr < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (pr == 0) continue;
        char ch = 0;
        ssize_t r = read(fd, &ch, 1);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        if (ch == '\r') continue;
        if (ch == '\n') {
            buf[n] = '\0';
            return (int)n;
        }
        buf[n++] = ch;
    }
    buf[n] = '\0';
    return (n > 0) ? (int)n : -1;
}

static int shd_run_script_in_dir(const char *tmp_dir, unsigned int id, int timeout_s)
{
    if (!tmp_dir || !*tmp_dir) return 127;
    if (timeout_s < 1) timeout_s = 1;
    if (timeout_s > 120) timeout_s = 120;

    char sh_p[320], out_p[320], err_p[320];
    int sn = snprintf(sh_p, sizeof sh_p, "%s/.sim_sh_%u.sh", tmp_dir, id);
    int on = snprintf(out_p, sizeof out_p, "%s/.sim_sh_%u.out", tmp_dir, id);
    int en = snprintf(err_p, sizeof err_p, "%s/.sim_sh_%u.err", tmp_dir, id);
    if (sn <= 0 || (size_t)sn >= sizeof sh_p ||
        on <= 0 || (size_t)on >= sizeof out_p ||
        en <= 0 || (size_t)en >= sizeof err_p) {
        return 127;
    }

    long max_fd = sysconf(_SC_OPEN_MAX);
    if (max_fd < 64) max_fd = 256;
    else if (max_fd > 1024) max_fd = 1024;

    pid_t pid = fork();
    if (pid < 0) return 127;
    if (pid == 0) {
        (void)setsid();
        int fd_in = open("/dev/null", O_RDONLY);
        int fd_out = open(out_p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        int fd_err = open(err_p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd_in < 0 || fd_out < 0 || fd_err < 0) _exit(126);
        if (dup2(fd_in, 0) < 0 || dup2(fd_out, 1) < 0 || dup2(fd_err, 2) < 0) _exit(126);
        for (int cfd = 3; cfd < (int)max_fd; ++cfd) (void)close(cfd);
        execl("/bin/sh", "sh", sh_p, (char *)NULL);
        _exit(127);
    }

    int status = 0;
    int rc = 124;
    uint64_t deadline = shd_mono_ms() + (uint64_t)timeout_s * 1000ull;
    for (;;) {
        pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) {
            rc = WIFEXITED(status) ? WEXITSTATUS(status)
                 : (WIFSIGNALED(status) ? (128 + WTERMSIG(status)) : 1);
            break;
        }
        if (w < 0) {
            if (errno == EINTR) continue;
            rc = 127;
            break;
        }
        if (shd_mono_ms() >= deadline) {
            (void)kill(-pid, SIGKILL);
            (void)kill(pid, SIGKILL);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
            rc = 124;
            break;
        }
        usleep(5000);
    }
    return rc;
}

SIM_SHD_UNUSED static int shd_run_script(unsigned int id, int timeout_s)
{
    return shd_run_script_in_dir(SIM_SHD_TMP_DIR, id, timeout_s);
}

#ifndef SIM_SHD_HOST_TEST
int main(int argc, char **argv)
{
    if (argc > 0 && argv[0]) {
        const char *prog = shd_basename(argv[0]);
        if (strcmp(prog, "pidof") == 0) return applet_pidof(argc, argv);
        if (strcmp(prog, "ps") == 0) return applet_ps();
    }

    const char *sock_path = getenv("SIM_SHD_SOCK");
    if (!sock_path || !*sock_path) sock_path = SIM_SHD_SOCK_PATH;
    const char *bin_dir = getenv("SIM_SHD_BIN");
    if (!bin_dir || !*bin_dir) bin_dir = SIM_SHD_BIN_DIR;
    const char *tmp_dir = getenv("SIM_SHD_TMP");
    if (!tmp_dir || !*tmp_dir) tmp_dir = SIM_SHD_TMP_DIR;

    (void)unsetenv("LD_PRELOAD");
    (void)signal(SIGPIPE, SIG_IGN);
    (void)signal(SIGCHLD, SIG_DFL);
    shd_setup_safe_applets(bin_dir);

    int srv = socket(AF_UNIX, SOCK_STREAM, 0);
    if (srv < 0) return 1;

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    int pn = snprintf(addr.sun_path, sizeof addr.sun_path, "%s", sock_path);
    if (pn <= 0 || (size_t)pn >= sizeof addr.sun_path) {
        close(srv);
        return 1;
    }
    (void)unlink(sock_path);

    if (bind(srv, (struct sockaddr *)&addr, sizeof addr) != 0) {
        close(srv);
        return 1;
    }
    (void)chmod(sock_path, 0666);
    if (listen(srv, 16) != 0) {
        close(srv);
        (void)unlink(sock_path);
        return 1;
    }

    for (;;) {
        int cfd = accept(srv, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            usleep(10000);
            continue;
        }
        char req[128];
        int n = shd_read_line(cfd, req, sizeof req, 2000);
        int rc = 127;
        unsigned int id = 0;
        int timeout_s = 15;
        if (n > 0 && sscanf(req, "%u %d", &id, &timeout_s) == 2) {
            rc = shd_run_script_in_dir(tmp_dir, id, timeout_s);
        }
        char resp[32];
        int rn = snprintf(resp, sizeof resp, "%d\n", rc);
        if (rn > 0 && (size_t)rn < sizeof resp) {
            (void)shd_write_all(cfd, resp, (size_t)rn);
        }
        close(cfd);
    }
}
#endif
