/* Device shell, file transfer RPC, diagnostics, and clean-shutdown handlers. */
#ifndef SIM_DEVICE_RPC_H
#define SIM_DEVICE_RPC_H

#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>

#define SIM_FILE_GET_MAX_BYTES (32u * 1024u * 1024u)
#define SIM_CAT_LOG_MAX_BYTES  (2u * 1024u * 1024u)
#define SIM_SHD_SOCK_PATH      "/tmp/.sim_shd.sock"

static ssize_t sim_read_eintr(int fd, void *buf, size_t len)
{
    ssize_t r;
    do { r = read(fd, buf, len); } while (r < 0 && errno == EINTR);
    return r;
}

static void sim_mkdir_parents(const char *path)
{
    char tmp[512];
    int n = snprintf(tmp, sizeof tmp, "%s", path);
    if (n <= 1 || (size_t)n >= sizeof tmp) return;
    for (char *p = tmp + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            (void)mkdir(tmp, 0755);
            *p = '/';
        }
    }
}

static void sim_fsync_parent_dir(const char *path)
{
    char dir[512];
    int n = snprintf(dir, sizeof dir, "%s", path);
    if (n <= 0 || (size_t)n >= sizeof dir) return;
    char *slash = strrchr(dir, '/');
    if (!slash) return;
    if (slash == dir) {
        dir[1] = '\0';
    } else {
        *slash = '\0';
    }
    int dfd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dfd >= 0) {
        (void)fsync(dfd);
        close(dfd);
    }
}

static void sim_emit_file_b64(const char *tag, uint32_t id, const char *fpath)
{
    int fd = open(fpath, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    unsigned char raw[1536];
    char b64[2100];
    ssize_t n;
    while ((n = sim_read_eintr(fd, raw, sizeof raw)) > 0) {
        sim_b64_encode(raw, (size_t)n, b64, sizeof b64);
        sim_tline("%s %u %s\n", tag, (unsigned)id, b64);
    }
    close(fd);
}

static void sim_handle_log_status(const char *arg)
{
    (void)arg;
    typedef int (*fn_bool_t)(void);
    static fn_bool_t f_menu, f_fn, f_qn, f_caut, f_ufb, f_init, f_idn, f_wb, f_pb;
    static int resolved = 0;
    if (!resolved && views_base) {
        f_menu = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus22getMenuExistenceStatusEv");
        f_fn   = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus24getFnMenuExistenceStatusEv");
        f_qn   = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus27getQNaviMenuExistenceStatusEv");
        f_caut = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus20getCautionModeStatusEv");
        f_ufb  = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus28getUserFeedBackCautionStatusEv");
        f_init = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus16getInitialStatusEv");
        f_idn  = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus15isSetInitDoneEv");
        f_wb   = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus20getWBExistenceStatusEv");
        f_pb   = (fn_bool_t)sim_resolve_sym("_ZN27CmnForUseMultipleViewStatus20getPbExistenceStatusEv");
        resolved = 1;
    }
    sim_tline("SIM_LOG_STATUS menu=%d fn=%d qn=%d caut=%d ufb=%d init=%d initdone=%d wb=%d pb=%d frames=%" PRIu64 "\n",
              f_menu ? f_menu() : -1,
              f_fn ? f_fn() : -1,
              f_qn ? f_qn() : -1,
              f_caut ? f_caut() : -1,
              f_ufb ? f_ufb() : -1,
              f_init ? f_init() : -1,
              f_idn ? f_idn() : -1,
              f_wb ? f_wb() : -1,
              f_pb ? f_pb() : -1,
              sim_present_seq);
}

static void sim_handle_set_temp(const char *arg)
{
    int rb = 650, df = 95;
    if (sscanf(arg, "%d %d", &rb, &df) != 2) {
        sim_tline("SIM_ERR bad_temp\n");
        return;
    }
    int fd = open("/tmp/sim_temp", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) {
        char tbuf[64];
        int tn = snprintf(tbuf, sizeof tbuf, "%d %d\n", rb, df);
        if (tn > 0 && (size_t)tn < sizeof tbuf) {
            size_t off = 0;
            while (off < (size_t)tn) {
                ssize_t w = write(fd, tbuf + off, (size_t)tn - off);
                if (w < 0 && errno == EINTR) continue;
                if (w <= 0) break;
                off += (size_t)w;
            }
        }
        close(fd);
    }
    sim_tline("SIM_TEMP_SET %d %d\n", rb, df);
}

static void sim_handle_cat_log(const char *arg)
{
    while (*arg == ' ') arg++;
    if (*arg != '/') {
        sim_tline("SIM_ERR bad_log_path\n");
        sim_tline("SIM_PLUGIN_LOG_EOF errno=%d\n", EINVAL);
        return;
    }
    int fd = open(arg, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) {
        sim_tline("SIM_PLUGIN_LOG_EOF errno=%d\n", errno);
        return;
    }
    struct stat st;
    if (fstat(fd, &st) != 0) {
        int e = errno;
        close(fd);
        sim_tline("SIM_PLUGIN_LOG_EOF errno=%d\n", e);
        return;
    }
    if (!S_ISREG(st.st_mode)) {
        int e = S_ISDIR(st.st_mode) ? EISDIR : EINVAL;
        close(fd);
        sim_tline("SIM_PLUGIN_LOG_EOF errno=%d\n", e);
        return;
    }
    unsigned char buf[2048];
    char lbuf[256];
    size_t llen = 0;
    size_t total = 0;
    int truncated = 0;
    int r_err = 0;
    for (;;) {
        if (total >= SIM_CAT_LOG_MAX_BYTES) {
            truncated = 1;
            break;
        }
        size_t want = sizeof buf;
        if (want > SIM_CAT_LOG_MAX_BYTES - total) want = SIM_CAT_LOG_MAX_BYTES - total;
        ssize_t n = sim_read_eintr(fd, buf, want);
        if (n == 0) break;
        if (n < 0) {
            r_err = errno;
            break;
        }
        total += (size_t)n;
        for (ssize_t i = 0; i < n; ++i) {
            char ch = (char)buf[i];
            if (ch == '\r') continue;
            if (ch == '\n') {
                lbuf[llen] = '\0';
                sim_tline("SIM_PLUGIN_LOG: %s\n", lbuf);
                llen = 0;
            } else if (llen + 1 < sizeof lbuf) {
                lbuf[llen++] = ch;
            } else {
                lbuf[llen] = '\0';
                sim_tline("SIM_PLUGIN_LOG: %s\n", lbuf);
                llen = 0;
                lbuf[llen++] = ch;
            }
        }
    }
    if (llen > 0) {
        lbuf[llen] = '\0';
        sim_tline("SIM_PLUGIN_LOG: %s\n", lbuf);
    }
    close(fd);
    if (r_err) sim_tline("SIM_PLUGIN_LOG_EOF errno=%d\n", r_err);
    else if (truncated) sim_tline("SIM_PLUGIN_LOG_EOF truncated=1\n");
    else sim_tline("SIM_PLUGIN_LOG_EOF ok\n");
}

static int sim_shd_write_all(int fd, const void *buf, size_t len)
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

static void sim_handle_sh_exec(const char *arg)
{
    char *p1 = NULL, *p2 = NULL;
    unsigned long id_ul = strtoul(arg, &p1, 10);
    if (p1 == arg || (*p1 != ' ' && *p1 != '\t')) {
        sim_tline("SIM_SH_DONE 0 127\n");
        return;
    }
    uint32_t id = (uint32_t)id_ul;
    long tmo_l = strtol(p1, &p2, 10);
    if (p2 == p1 || (*p2 != ' ' && *p2 != '\t')) {
        sim_tline("SIM_SH_DONE %u 127\n", (unsigned)id);
        return;
    }
    while (*p2 == ' ' || *p2 == '\t') ++p2;
    if (!*p2) {
        sim_tline("SIM_SH_DONE %u 127\n", (unsigned)id);
        return;
    }

    int timeout_s = (int)tmo_l;
    if (timeout_s < 1) timeout_s = 1;
    if (timeout_s > 120) timeout_s = 120;

    static unsigned char cmd[12288];
    ssize_t cmd_len = sim_b64_decode(p2, cmd, sizeof cmd - 2);
    if (cmd_len < 0) {
        sim_tline("SIM_SH_DONE %u 127\n", (unsigned)id);
        return;
    }
    if (cmd_len == 0 || cmd[cmd_len - 1] != '\n') {
        cmd[cmd_len++] = '\n';
    }
    cmd[cmd_len] = '\0';

    char sh_p[96], out_p[96], err_p[96];
    snprintf(sh_p, sizeof sh_p, "/tmp/.sim_sh_%u.sh", (unsigned)id);
    snprintf(out_p, sizeof out_p, "/tmp/.sim_sh_%u.out", (unsigned)id);
    snprintf(err_p, sizeof err_p, "/tmp/.sim_sh_%u.err", (unsigned)id);

    int sfd_script = open(sh_p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (sfd_script < 0) {
        sim_tline("SIM_SH_DONE %u 127\n", (unsigned)id);
        return;
    }
    int wrc = sim_shd_write_all(sfd_script, cmd, (size_t)cmd_len);
    close(sfd_script);
    if (wrc != 0) {
        unlink(sh_p);
        sim_tline("SIM_SH_DONE %u 127\n", (unsigned)id);
        return;
    }

    /* Delegate execution to standalone LD_PRELOAD-free /usr/bin/sim-shd daemon
     * over /tmp/.sim_shd.sock so im.elf never calls fork() or malloc() here. */
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof addr.sun_path, "%s", SIM_SHD_SOCK_PATH);

    int sock = -1;
    for (int attempt = 0; attempt < 20; ++attempt) {
        int cand = socket(AF_UNIX, SOCK_STREAM, 0);
        if (cand < 0) break;
        (void)syscall(SYS_fcntl, cand, F_SETFD, FD_CLOEXEC);
        int cres;
        do {
            cres = connect(cand, (struct sockaddr *)&addr, sizeof addr);
        } while (cres < 0 && errno == EINTR);
        if (cres == 0) {
            sock = cand;
            break;
        }
        int ce = errno;
        close(cand);
        if (ce != ENOENT && ce != ECONNREFUSED) break;
        usleep(10000);
    }

    int rc = 127;
    if (sock >= 0) {
        char req[64];
        int req_n = snprintf(req, sizeof req, "%u %d\n", (unsigned)id, timeout_s);
        if (req_n > 0 && (size_t)req_n < sizeof req &&
            sim_shd_write_all(sock, req, (size_t)req_n) == 0) {
            char rbuf[64];
            size_t rlen = 0;
            uint64_t deadline_ms = sim_mono_ms() + (uint64_t)(timeout_s + 3) * 1000ull;
            rc = 124;
            for (;;) {
                uint64_t now_ms = sim_mono_ms();
                if (now_ms >= deadline_ms) {
                    rc = 124;
                    break;
                }
                uint64_t rem_ms = deadline_ms - now_ms;
                int wait_ms = (rem_ms > 200ull) ? 200 : (int)rem_ms;
                struct pollfd pfd;
                pfd.fd = sock;
                pfd.events = POLLIN;
                pfd.revents = 0;
                int pr = poll(&pfd, 1, wait_ms);
                if (pr < 0) {
                    if (errno == EINTR) continue;
                    rc = 127;
                    break;
                }
                if (pr == 0) continue;
                ssize_t r = sim_read_eintr(sock, rbuf + rlen, sizeof rbuf - 1u - rlen);
                if (r > 0) {
                    rlen += (size_t)r;
                    rbuf[rlen] = '\0';
                    if (strchr(rbuf, '\n') != NULL || rlen + 1u >= sizeof rbuf) {
                        char *ep = NULL;
                        long parsed = strtol(rbuf, &ep, 10);
                        rc = (ep != rbuf) ? (int)parsed : 127;
                        break;
                    }
                } else if (r == 0) {
                    if (rlen > 0) {
                        rbuf[rlen] = '\0';
                        char *ep = NULL;
                        long parsed = strtol(rbuf, &ep, 10);
                        rc = (ep != rbuf) ? (int)parsed : 127;
                    } else {
                        rc = 127;
                    }
                    break;
                } else {
                    rc = 127;
                    break;
                }
            }
        }
        close(sock);
    }

    sim_emit_file_b64("SIM_SH_OUT", id, out_p);
    sim_emit_file_b64("SIM_SH_ERR", id, err_p);
    unlink(sh_p);
    unlink(out_p);
    unlink(err_p);
    sim_tline("SIM_SH_DONE %u %d\n", (unsigned)id, rc);
}

static struct {
    int active;
    uint32_t id;
    uint32_t next_seq;
    int fd;
    unsigned int mode;
    size_t total;
    char remote[512];
    char tmp[528];
} sim_put_state = {0, 0, 1, -1, 0644, 0, {0}, {0}};

static void sim_put_abort(void)
{
    if (sim_put_state.fd >= 0) {
        close(sim_put_state.fd);
        sim_put_state.fd = -1;
    }
    if (sim_put_state.tmp[0]) {
        unlink(sim_put_state.tmp);
        sim_put_state.tmp[0] = '\0';
    }
    sim_put_state.active = 0;
    sim_put_state.next_seq = 1;
    sim_put_state.total = 0;
}

static void sim_handle_put_begin(const char *arg)
{
    uint32_t id = 0;
    unsigned int mode_oct = 0644;
    char rpath[512] = {0};
    char extra[4] = {0};
    if (sscanf(arg, "%u %o %511s %3s", &id, &mode_oct, rpath, extra) != 3 || rpath[0] != '/') {
        sim_tline("SIM_PUT_ERR %u %d\n", (unsigned)id, EINVAL);
        return;
    }
    if (sim_put_state.active) sim_put_abort();
    sim_mkdir_parents(rpath);
    int rn = snprintf(sim_put_state.remote, sizeof sim_put_state.remote, "%s", rpath);
    int tn = snprintf(sim_put_state.tmp, sizeof sim_put_state.tmp, "%s.simtmp", rpath);
    if (rn <= 0 || (size_t)rn >= sizeof sim_put_state.remote ||
        tn <= 0 || (size_t)tn >= sizeof sim_put_state.tmp) {
        sim_put_state.tmp[0] = '\0';
        sim_tline("SIM_PUT_ERR %u %d\n", (unsigned)id, ENAMETOOLONG);
        return;
    }
    int fd = open(sim_put_state.tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
        int e = errno;
        sim_put_state.tmp[0] = '\0';
        sim_tline("SIM_PUT_ERR %u %d\n", (unsigned)id, e);
        return;
    }
    sim_put_state.active = 1;
    sim_put_state.id = id;
    sim_put_state.next_seq = 1;
    sim_put_state.fd = fd;
    sim_put_state.mode = mode_oct & 07777u;
    sim_put_state.total = 0;
    sim_tline("SIM_PUT_ACK %u 0\n", (unsigned)id);
}

static void sim_handle_put_chunk(const char *arg)
{
    uint32_t id = 0, seq = 0;
    char b64[3600] = {0};
    if (sscanf(arg, "%u %u %3599s", &id, &seq, b64) != 3 ||
        !sim_put_state.active || sim_put_state.id != id) {
        if (sim_put_state.active && sim_put_state.id == id) sim_put_abort();
        sim_tline("SIM_PUT_ERR %u %d\n", (unsigned)id, EINVAL);
        return;
    }
    if (seq > 0u && sim_put_state.next_seq > 1u && seq == sim_put_state.next_seq - 1u) {
        /* Idempotent retransmit: previous chunk already written, re-emit lost ACK. */
        sim_tline("SIM_PUT_ACK %u %u\n", (unsigned)id, (unsigned)seq);
        return;
    }
    if (seq != sim_put_state.next_seq) {
        sim_put_abort();
        sim_tline("SIM_PUT_ERR %u %d\n", (unsigned)id, EINVAL);
        return;
    }
    unsigned char raw[2700];
    ssize_t n = sim_b64_decode(b64, raw, sizeof raw);
    if (n < 0) {
        sim_put_abort();
        sim_tline("SIM_PUT_ERR %u %d\n", (unsigned)id, EINVAL);
        return;
    }
    size_t off = 0;
    while (off < (size_t)n) {
        ssize_t w = write(sim_put_state.fd, raw + off, (size_t)n - off);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) {
            int e = (w < 0) ? errno : EIO;
            sim_put_abort();
            sim_tline("SIM_PUT_ERR %u %d\n", (unsigned)id, e);
            return;
        }
        off += (size_t)w;
    }
    sim_put_state.next_seq++;
    sim_put_state.total += (size_t)n;
    sim_tline("SIM_PUT_ACK %u %u\n", (unsigned)id, (unsigned)seq);
}

static void sim_handle_put_end(const char *arg)
{
    uint32_t id = (uint32_t)strtoul(arg, NULL, 10);
    if (!sim_put_state.active || sim_put_state.id != id || sim_put_state.fd < 0) {
        sim_tline("SIM_PUT_ERR %u %d\n", (unsigned)id, EINVAL);
        return;
    }
    int ferr = 0;
    if (fsync(sim_put_state.fd) != 0) ferr = errno;
    if (close(sim_put_state.fd) != 0 && !ferr) ferr = errno;
    sim_put_state.fd = -1;
    if (ferr) {
        sim_put_abort();
        sim_tline("SIM_PUT_ERR %u %d\n", (unsigned)id, ferr);
        return;
    }
    if (chmod(sim_put_state.tmp, (mode_t)sim_put_state.mode) != 0) {
        int e = errno;
        sim_put_abort();
        sim_tline("SIM_PUT_ERR %u %d\n", (unsigned)id, e);
        return;
    }
    if (rename(sim_put_state.tmp, sim_put_state.remote) != 0) {
        int e = errno;
        sim_put_abort();
        sim_tline("SIM_PUT_ERR %u %d\n", (unsigned)id, e);
        return;
    }
    sim_fsync_parent_dir(sim_put_state.remote);
    size_t total = sim_put_state.total;
    sim_put_state.tmp[0] = '\0';
    sim_put_state.active = 0;
    sim_put_state.next_seq = 1;
    sim_tline("SIM_PUT_DONE %u %zu\n", (unsigned)id, total);
}

static void sim_handle_file_get(const char *arg)
{
    uint32_t id = 0;
    char rpath[512] = {0};
    char extra[4] = {0};
    if (sscanf(arg, "%u %511s %3s", &id, rpath, extra) != 2 || rpath[0] != '/') {
        sim_tline("SIM_GET_ERR %u %d\n", (unsigned)id, EINVAL);
        return;
    }
    int fd = open(rpath, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) {
        sim_tline("SIM_GET_ERR %u %d\n", (unsigned)id, errno);
        return;
    }
    struct stat st;
    if (fstat(fd, &st) != 0) {
        int e = errno;
        close(fd);
        sim_tline("SIM_GET_ERR %u %d\n", (unsigned)id, e);
        return;
    }
    if (!S_ISREG(st.st_mode)) {
        int e = S_ISDIR(st.st_mode) ? EISDIR : EINVAL;
        close(fd);
        sim_tline("SIM_GET_ERR %u %d\n", (unsigned)id, e);
        return;
    }
    if (st.st_size < 0 || (uint64_t)st.st_size > SIM_FILE_GET_MAX_BYTES) {
        close(fd);
        sim_tline("SIM_GET_ERR %u %d\n", (unsigned)id, EFBIG);
        return;
    }

    unsigned char raw[1536];
    char b64[2100];
    size_t total = 0;
    int r_err = 0;
    for (;;) {
        ssize_t n = sim_read_eintr(fd, raw, sizeof raw);
        if (n == 0) break;
        if (n < 0) { r_err = errno; break; }
        if (total + (size_t)n > SIM_FILE_GET_MAX_BYTES) { r_err = EFBIG; break; }
        sim_b64_encode(raw, (size_t)n, b64, sizeof b64);
        sim_tline("SIM_GET_DATA %u %s\n", (unsigned)id, b64);
        total += (size_t)n;
    }
    close(fd);
    if (r_err) sim_tline("SIM_GET_ERR %u %d\n", (unsigned)id, r_err);
    else sim_tline("SIM_GET_DONE %u %zu\n", (unsigned)id, total);
}

static void sim_handle_sync_fs(const char *arg)
{
    (void)arg;
    sync();
    sim_tline("SIM_SYNC_OK\n");
}

static void sim_handle_prepare_shutdown(const char *arg)
{
    sim_handle_sync_fs(arg);
}

#endif
