/* Gen1 Astra UART transport aggregator and table-driven command dispatcher.
 * Include DAG (single translation unit, zero cross-TU PLT/GOT overhead):
 *   ui-observe-gen1.c -> sim_transport.h
 *     -> ../common/sim_wire.h       (UART primitives, clock, gettid)
 *     -> ../common/sim_b64.h        (standalone strict Base64 LUT codec)
 *     -> sim_cam_stack.h            (virtual camera state, wire commands, key events)
 *     -> cam_sim.h                  (camera hardware/FSYS/VDF stubs)
 *     -> sim_input.h                (hardware input queue, self-pipe wakeup, views)
 *     -> sim_model_bridge.h         (unified ModelManager, DataService, Playback bridge)
 *     -> ../common/sim_device_rpc.h (SH_EXEC via sim-shd, FILE_PUT/GET, SYNC_FS)
 *     -> sim_capture.h              (UI_FRAME hot path, pagemap fallback, capture table)
 */
#ifndef SIM_TRANSPORT_H
#define SIM_TRANSPORT_H

#include <poll.h>
#include "../common/sim_wire.h"
#include "../common/sim_b64.h"
#include "sim_cam_stack.h"
#include "cam_sim.h"
#include "sim_input.h"
#include "sim_model_bridge.h"
#ifndef SIM_MODEL_BRIDGE_WATCHDOG_DEFINED
static int sim_model_bridge_needs_watchdog(void) { return 0; }
#endif
#include "../common/sim_device_rpc.h"
#include "sim_capture.h"

static void sim_handle_ping(const char *arg)
{
    (void)arg;
    sim_tline("SIM_PONG\n");
}

struct sim_cmd_entry {
    const char *name;
    uint8_t len;
    uint8_t has_arg;
    void (*fn)(const char *);
};

#define SIM_CMD_ARG(lit, handler)   { lit, (uint8_t)(sizeof(lit) - 1u), 1u, handler }
#define SIM_CMD_EXACT(lit, handler) { lit, (uint8_t)(sizeof(lit) - 1u), 0u, handler }

static const struct sim_cmd_entry sim_cmd_table[] = {
    SIM_CMD_EXACT("PING",             sim_handle_ping),
    SIM_CMD_ARG("KEYIN ",             sim_handle_keyin),
    SIM_CMD_ARG("DIAL ",              sim_handle_dial),
    SIM_CMD_ARG("TOUCH ",             sim_handle_touch),
    SIM_CMD_ARG("FLIP ",              sim_handle_flip),
    SIM_CMD_ARG("OPENVIEW ",          sim_handle_openview),
    SIM_CMD_EXACT("OPEN_MENU",        sim_handle_open_menu),
    SIM_CMD_ARG("SET_EXP_MODE ",      sim_handle_set_exp_mode),
    SIM_CMD_ARG("SET_REC ",           sim_handle_set_rec),
    SIM_CMD_ARG("SHOOTMODE ",         sim_handle_shootmode),
    SIM_CMD_EXACT("REPAINT",          sim_handle_repaint),
    SIM_CMD_EXACT("LOG_STATUS",       sim_handle_log_status),
    SIM_CMD_EXACT("FRAMES",           sim_handle_frames),
    SIM_CMD_ARG("SET_TEMP ",          sim_handle_set_temp),
    SIM_CMD_ARG("CAT_LOG ",           sim_handle_cat_log),
    SIM_CMD_ARG("SH_EXEC ",           sim_handle_sh_exec),
    SIM_CMD_ARG("FILE_PUT_BEGIN ",    sim_handle_put_begin),
    SIM_CMD_ARG("FILE_PUT_CHUNK ",    sim_handle_put_chunk),
    SIM_CMD_ARG("FILE_PUT_END ",      sim_handle_put_end),
    SIM_CMD_ARG("FILE_GET ",          sim_handle_file_get),
    SIM_CMD_EXACT("SYNC_FS",          sim_handle_sync_fs),
    SIM_CMD_EXACT("PREPARE_SHUTDOWN", sim_handle_prepare_shutdown),
    SIM_CMD_ARG(SIM_WIRE_CMD_CAM_SET,       sim_cam_handle_set),
    SIM_CMD_ARG(SIM_WIRE_CMD_CAM_FLASH,     sim_cam_handle_flash),
    SIM_CMD_EXACT(SIM_WIRE_CMD_CAM_QUERY,   sim_cam_handle_query),
    SIM_CMD_ARG(SIM_WIRE_CMD_CAM_SHOT_SYNC, sim_cam_handle_shot_sync),
    SIM_CMD_EXACT(SIM_WIRE_CMD_SD_RESCAN,   sim_handle_sd_rescan),
    SIM_CMD_ARG("CAPTURE ",           sim_handle_capture),
    SIM_CMD_ARG("ACK ",               sim_handle_ack),
};

static void sim_dispatch_cmd(const char *line)
{
    for (size_t i = 0; i < sizeof sim_cmd_table / sizeof sim_cmd_table[0]; ++i) {
        const struct sim_cmd_entry *e = &sim_cmd_table[i];
        if (e->has_arg) {
            if (strncmp(line, e->name, e->len) == 0) {
                e->fn(line + e->len);
                return;
            }
        } else {
            if (strcmp(line, e->name) == 0) {
                e->fn("");
                return;
            }
        }
    }
    sim_tline("SIM_ERR unknown_cmd\n");
}

static int sim_transport_started = 0;

static void *sim_transport_main(void *unused)
{
    (void)unused;
    int fd = sim_open_raw("/dev/ttyAM0", O_RDWR | O_NOCTTY | O_CLOEXEC, 0);
    if (fd < 0) return NULL;
    uint32_t mode = 1;
    (void)sim_tioctl(fd, _IOW('u', 2, uint32_t), &mode);
    struct sim_kernel_termios t;
    if (!sim_tioctl(fd, 0x5401u, &t)) {
        t.iflag = 0; t.oflag = 0; t.lflag = 0;
        t.cflag = (t.cflag & ~UINT32_C(0x130)) | UINT32_C(0x8b0);
        memset(t.cc, 0, sizeof t.cc);
        t.cc[6] = 1;
        (void)sim_tioctl(fd, 0x5402u, &t);
    }
    (void)sim_tioctl(fd, 0x540Bu, (void *)0); /* TCFLSH / TCIFLUSH: drop stale pre-boot RX bytes */
    __sync_lock_test_and_set(&sim_transport_fd, fd);
    sim_tline("\nSIM_HARNESS_READY\n");
    sim_emit_fb_layout_if_needed();
    sim_wake_ui_repaint();

    static struct sim_line_reader reader;
    static char line[16384];
    memset(&reader, 0, sizeof reader);
    for (;;) {
        if (reader.rpos >= reader.rlen) {
            int key_tmo = sim_held_key_timeout_ms();
            int wd_tmo = sim_watchdog_poll_timeout_ms();
            int poll_tmo = sim_transport_poll_timeout_ms(key_tmo, wd_tmo);
            struct pollfd pfd;
            pfd.fd = fd;
            pfd.events = POLLIN;
            pfd.revents = 0;
            int prc = poll(&pfd, 1, poll_tmo);
            if (prc == 0) {
                if (sim_held_key_timeout_ms() == 0) sim_held_key_fire_repeat();
                if (sim_watchdog_poll_timeout_ms() >= 0) sim_wake_ui_repaint();
                continue;
            }
            if (prc < 0) {
                if (errno == EINTR) continue;
                sim_tline("SIM_TRANSPORT_EXIT rc=%d errno=%d\n", prc, errno);
                break;
            }
        }
        int trc = sim_treadline(&reader, fd, line, sizeof line);
        if (trc == SIM_READLINE_TOO_LONG) {
            sim_tline("SIM_ERR line_too_long\n");
            continue;
        }
        if (trc < 0) {
            sim_tline("SIM_TRANSPORT_EXIT rc=%d errno=%d\n", trc, errno);
            break;
        }
        if (!line[0]) continue;
        if (!strcmp(line, "STOP")) {
            sim_tline("SIM_STOPPED\n");
            break;
        }
        sim_dispatch_cmd(line);
    }
    __sync_lock_test_and_set(&sim_transport_fd, -1);
    close(fd);
    return NULL;
}

static void sim_start_transport(void)
{
    if (__sync_lock_test_and_set(&sim_transport_started, 1)) return;
    pthread_t th;
    pthread_attr_t attr;
    if (pthread_attr_init(&attr) == 0) {
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        pthread_create(&th, &attr, sim_transport_main, NULL);
        pthread_attr_destroy(&attr);
    }
}

#endif
