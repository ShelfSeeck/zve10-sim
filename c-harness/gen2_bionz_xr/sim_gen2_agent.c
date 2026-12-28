/* Gen2 BIONZ XR (AArch64) guest agent daemon & CLI.
 * Bridges Fast SHM SPSC key ring, UART command framing, and sim-shd device RPC.
 * Host-testable under #ifdef SIM_GEN2_HOST_TEST.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "../common/sim_wire.h"
#include "../common/sim_b64.h"
#include "../common/sim_device_rpc.h"
#include "sim_gen2_bridge.h"

struct sim_gen2_agent_state {
    struct fast_shm_ctrl *shm;
    uint32_t mode_dial_status;
    uint32_t shoot_switch_status;
    uint32_t event_seq;
    uint32_t processed_cmds;
    struct sim_gen2_app32_event   last_app32;
    struct sim_gen2_infra20_event last_infra20;
    struct sim_gen2_fx30_event    last_fx30;
    int running;
};

static struct sim_gen2_agent_state gen2_state = {
    .shm = NULL,
    .mode_dial_status = SIM_GEN2_MODE_P,
    .shoot_switch_status = SIM_GEN2_SHOOT_STILL,
    .event_seq = 0,
    .processed_cmds = 0,
    .running = 1,
};

SIM_MAYBE_UNUSED static void sim_gen2_agent_reset(void)
{
    memset(&gen2_state, 0, sizeof gen2_state);
    gen2_state.mode_dial_status = SIM_GEN2_MODE_P;
    gen2_state.shoot_switch_status = SIM_GEN2_SHOOT_STILL;
    gen2_state.running = 1;
}

SIM_MAYBE_UNUSED static void sim_gen2_agent_attach_shm(struct fast_shm_ctrl *ctrl)
{
    gen2_state.shm = ctrl;
    if (ctrl && fast_shm_ctrl_valid(ctrl)) {
        gen2_state.mode_dial_status = ctrl->mode_dial_status;
        gen2_state.shoot_switch_status = ctrl->shoot_switch_status;
    }
}

static void sim_gen2_apply_key_cmd(const struct fast_shm_key_cmd *cmd)
{
    if (!cmd) return;
    uint32_t seq = ++gen2_state.event_seq;
    uint64_t ts_us = sim_mono_ms() * 1000ull;

    switch (cmd->event_type) {
    case FAST_SHM_EV_KEY:
        sim_gen2_pack_app32_key(&gen2_state.last_app32, cmd->code, cmd->value, seq, ts_us);
        sim_gen2_pack_infra20_key(&gen2_state.last_infra20, cmd->code, cmd->value);
        sim_gen2_pack_fx30(&gen2_state.last_fx30, 0u, cmd->code, cmd->value ? 1u : 0u, 0, 0, seq);
        break;
    case FAST_SHM_EV_DIAL: {
        int dir = (cmd->value == SIM_GEN2_DIAL_CCW || (int32_t)cmd->value < 0) ? -1 : 1;
        sim_gen2_pack_app32_dial(&gen2_state.last_app32, cmd->code, dir, seq, ts_us);
        sim_gen2_pack_infra20_dial(&gen2_state.last_infra20, cmd->code, dir);
        sim_gen2_pack_fx30(&gen2_state.last_fx30, 1u, cmd->code, sim_gen2_dial_delta_word(dir), 0, 0, seq);
        break;
    }
    case FAST_SHM_EV_TOUCH:
        sim_gen2_pack_app32_touch(&gen2_state.last_app32, cmd->value, cmd->x, cmd->y, seq, ts_us);
        sim_gen2_pack_fx30(&gen2_state.last_fx30, 4u, cmd->code, cmd->value, cmd->x, cmd->y, seq);
        break;
    case FAST_SHM_EV_MODE_DIAL:
        if (sim_gen2_mode_name(cmd->value) != NULL) {
            gen2_state.mode_dial_status = cmd->value;
            if (gen2_state.shm) gen2_state.shm->mode_dial_status = cmd->value;
            sim_gen2_pack_app32_mode(&gen2_state.last_app32, cmd->value, seq, ts_us);
            sim_gen2_pack_fx30(&gen2_state.last_fx30, 2u, 0u, cmd->value, 0, 0, seq);
        }
        break;
    case FAST_SHM_EV_SHOOT_SWITCH:
        if (cmd->value >= SIM_GEN2_SHOOT_STILL && cmd->value <= SIM_GEN2_SHOOT_SQ) {
            gen2_state.shoot_switch_status = cmd->value;
            if (gen2_state.shm) gen2_state.shm->shoot_switch_status = cmd->value;
            sim_gen2_pack_fx30(&gen2_state.last_fx30, 3u, 0u, cmd->value, 0, 0, seq);
        }
        break;
    default:
        break;
    }
    gen2_state.processed_cmds++;
}

SIM_MAYBE_UNUSED static int sim_gen2_agent_poll_ring(void)
{
    if (!gen2_state.shm || !fast_shm_ctrl_valid(gen2_state.shm)) return 0;
    int count = 0;
    struct fast_shm_key_cmd cmd;
    while (fast_shm_ring_pop(gen2_state.shm, &cmd) == 1) {
        sim_gen2_apply_key_cmd(&cmd);
        count++;
    }
    return count;
}

static void sim_gen2_cmd_ping(const char *arg)
{
    (void)arg;
    sim_tline("SIM_PONG\n");
}

static void sim_gen2_cmd_keyin(const char *arg)
{
    char *end = NULL;
    uint32_t code = (uint32_t)strtoul(arg, &end, 16);
    if (end == arg) { sim_tline("SIM_ERR bad_keyin\n"); return; }
    while (*end == ' ') ++end;
    int do_press = 1, do_rel = 1;
    if (!strcmp(end, "press")) { do_press = 1; do_rel = 0; }
    else if (!strcmp(end, "release")) { do_press = 0; do_rel = 1; }
    else if (!strcmp(end, "click") || !*end) { do_press = 1; do_rel = 1; }
    else { sim_tline("SIM_ERR bad_keyin_mode\n"); return; }

    struct fast_shm_key_cmd cmd;
    if (do_press) {
        memset(&cmd, 0, sizeof cmd);
        cmd.seq = gen2_state.event_seq + 1u;
        cmd.event_type = FAST_SHM_EV_KEY;
        cmd.code = code;
        cmd.value = 1u;
        sim_gen2_apply_key_cmd(&cmd);
    }
    if (do_rel) {
        memset(&cmd, 0, sizeof cmd);
        cmd.seq = gen2_state.event_seq + 1u;
        cmd.event_type = FAST_SHM_EV_KEY;
        cmd.code = code;
        cmd.value = 0u;
        sim_gen2_apply_key_cmd(&cmd);
    }
    sim_tline("SIM_KEYIN_OK 0x%08x\n", (unsigned)code);
}

static void sim_gen2_cmd_dial(const char *arg)
{
    char which[16] = {0};
    int delta = 0;
    if (sscanf(arg, "%15s %d", which, &delta) != 2 || delta == 0) {
        sim_tline("SIM_ERR bad_dial\n");
        return;
    }
    if (delta > 32) delta = 32;
    else if (delta < -32) delta = -32;
    uint32_t code = 0x15070040u;
    if (!strcmp(which, "front") || !strcmp(which, "top")) code = 0x15070030u;
    else if (!strcmp(which, "rear")) code = 0x15070050u;
    else if (!strcmp(which, "exp")) code = 0x15070060u;

    int steps = delta < 0 ? -delta : delta;
    for (int i = 0; i < steps; ++i) {
        struct fast_shm_key_cmd cmd;
        memset(&cmd, 0, sizeof cmd);
        cmd.seq = gen2_state.event_seq + 1u;
        cmd.event_type = FAST_SHM_EV_DIAL;
        cmd.code = code;
        cmd.value = sim_gen2_dial_delta_word(delta);
        sim_gen2_apply_key_cmd(&cmd);
    }
    sim_tline("SIM_DIAL_OK %s %d\n", which, delta);
}

static void sim_gen2_cmd_mode(const char *arg)
{
    char tok[16] = {0};
    if (sscanf(arg, "%15s", tok) != 1) {
        sim_tline("SIM_ERR bad_mode\n");
        return;
    }
    uint32_t status = sim_gen2_mode_from_name(tok);
    if (!status) {
        char *ep = NULL;
        unsigned long raw = strtoul(tok, &ep, 10);
        if (ep != tok && !*ep && sim_gen2_mode_name((uint32_t)raw)) {
            status = (uint32_t)raw;
        }
    }
    if (!status) {
        sim_tline("SIM_ERR bad_mode\n");
        return;
    }
    struct fast_shm_key_cmd cmd;
    memset(&cmd, 0, sizeof cmd);
    cmd.seq = gen2_state.event_seq + 1u;
    cmd.event_type = FAST_SHM_EV_MODE_DIAL;
    cmd.value = status;
    sim_gen2_apply_key_cmd(&cmd);
    sim_tline("SIM_MODE_OK %s %u\n", sim_gen2_mode_name(status), (unsigned)status);
}

static void sim_gen2_cmd_shootmode(const char *arg)
{
    char tok[16] = {0};
    if (sscanf(arg, "%15s", tok) != 1) {
        sim_tline("SIM_ERR bad_shootmode\n");
        return;
    }
    uint32_t sw = sim_gen2_shoot_switch_from_name(tok);
    if (!sw) {
        sim_tline("SIM_ERR bad_shootmode\n");
        return;
    }
    struct fast_shm_key_cmd cmd;
    memset(&cmd, 0, sizeof cmd);
    cmd.seq = gen2_state.event_seq + 1u;
    cmd.event_type = FAST_SHM_EV_SHOOT_SWITCH;
    cmd.value = sw;
    sim_gen2_apply_key_cmd(&cmd);
    sim_tline("SIM_SHOOTMODE_OK %s %u\n", tok, (unsigned)sw);
}

static void sim_gen2_cmd_shm_info(const char *arg)
{
    (void)arg;
    const struct fast_shm_ctrl *c = gen2_state.shm;
    if (!c || !fast_shm_ctrl_valid(c)) {
        sim_tline("SIM_SHM_INFO attached=0 mode=%u switch=%u\n",
                  (unsigned)gen2_state.mode_dial_status,
                  (unsigned)gen2_state.shoot_switch_status);
        return;
    }
    sim_tline("SIM_SHM_INFO attached=1 magic=0x%08x osd=%ux%u fmt=%u slot=%u seq=%u mode=%u switch=%u\n",
              (unsigned)c->magic, (unsigned)c->osd_width, (unsigned)c->osd_height,
              (unsigned)c->osd_format, (unsigned)c->osd_active_slot, (unsigned)c->osd_seq,
              (unsigned)c->mode_dial_status, (unsigned)c->shoot_switch_status);
}

struct sim_gen2_cmd_entry {
    const char *name;
    uint8_t len;
    uint8_t has_arg;
    void (*fn)(const char *);
};

#define GEN2_CMD_ARG(lit, handler)   { lit, (uint8_t)(sizeof(lit) - 1u), 1u, handler }
#define GEN2_CMD_EXACT(lit, handler) { lit, (uint8_t)(sizeof(lit) - 1u), 0u, handler }

static const struct sim_gen2_cmd_entry sim_gen2_cmds[] = {
    GEN2_CMD_EXACT("PING",             sim_gen2_cmd_ping),
    GEN2_CMD_ARG("KEYIN ",             sim_gen2_cmd_keyin),
    GEN2_CMD_ARG("DIAL ",              sim_gen2_cmd_dial),
    GEN2_CMD_ARG("MODE ",              sim_gen2_cmd_mode),
    GEN2_CMD_ARG("SHOOTMODE ",         sim_gen2_cmd_shootmode),
    GEN2_CMD_EXACT("SHM_INFO",         sim_gen2_cmd_shm_info),
    GEN2_CMD_ARG("SET_TEMP ",          sim_handle_set_temp),
    GEN2_CMD_ARG("CAT_LOG ",           sim_handle_cat_log),
    GEN2_CMD_ARG("SH_EXEC ",           sim_handle_sh_exec),
    GEN2_CMD_ARG("FILE_PUT_BEGIN ",    sim_handle_put_begin),
    GEN2_CMD_ARG("FILE_PUT_CHUNK ",    sim_handle_put_chunk),
    GEN2_CMD_ARG("FILE_PUT_END ",      sim_handle_put_end),
    GEN2_CMD_ARG("FILE_GET ",          sim_handle_file_get),
    GEN2_CMD_EXACT("SYNC_FS",          sim_handle_sync_fs),
    GEN2_CMD_EXACT("PREPARE_SHUTDOWN", sim_handle_prepare_shutdown),
};

SIM_MAYBE_UNUSED static void sim_gen2_agent_dispatch_line(const char *line)
{
    if (!line) return;
    if (strcmp(line, "STOP") == 0) {
        gen2_state.running = 0;
        sim_tline("SIM_STOPPED\n");
        return;
    }
    for (size_t i = 0; i < sizeof sim_gen2_cmds / sizeof sim_gen2_cmds[0]; ++i) {
        const struct sim_gen2_cmd_entry *e = &sim_gen2_cmds[i];
        if (e->has_arg) {
            if (strncmp(line, e->name, e->len) == 0) {
                e->fn(line + e->len);
                return;
            }
        } else if (strcmp(line, e->name) == 0) {
            e->fn("");
            return;
        }
    }
    sim_tline("SIM_ERR unknown_cmd\n");
}

#ifndef SIM_GEN2_HOST_TEST
static struct fast_shm_ctrl *sim_gen2_map_shm(const char *path, int *out_fd)
{
    int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return NULL;
    void *p = mmap(NULL, FAST_SHM_CTRL_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) {
        close(fd);
        return NULL;
    }
    if (out_fd) *out_fd = fd;
    return (struct fast_shm_ctrl *)p;
}

int main(int argc, char **argv)
{
    const char *uart_dev = "/dev/ttyAMA0";
    const char *shm_path = "/dev/shm/sony_sim_fast_shm.bin";
    int one_shot = 0;
    const char *cli_mode = NULL;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--uart") == 0 && i + 1 < argc) {
            uart_dev = argv[++i];
        } else if (strcmp(argv[i], "--shm") == 0 && i + 1 < argc) {
            shm_path = argv[++i];
        } else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) {
            cli_mode = argv[++i];
            one_shot = 1;
        } else if (strcmp(argv[i], "--once") == 0) {
            one_shot = 1;
        }
    }

    int shm_fd = -1;
    struct fast_shm_ctrl *ctrl = sim_gen2_map_shm(shm_path, &shm_fd);
    if (ctrl) sim_gen2_agent_attach_shm(ctrl);

    if (one_shot) {
        __sync_lock_test_and_set(&sim_transport_fd, 1);
        if (cli_mode) sim_gen2_cmd_mode(cli_mode);
        else {
            (void)sim_gen2_agent_poll_ring();
            sim_gen2_cmd_shm_info("");
        }
        if (ctrl) munmap(ctrl, FAST_SHM_CTRL_SIZE);
        if (shm_fd >= 0) close(shm_fd);
        return 0;
    }

    int fd = sim_open_raw(uart_dev, O_RDWR | O_NOCTTY | O_CLOEXEC, 0);
    if (fd < 0) fd = 0;
    __sync_lock_test_and_set(&sim_transport_fd, (fd == 0) ? 1 : fd);
    sim_tline("\nSIM_HARNESS_READY gen2\n");

    static struct sim_line_reader reader;
    static char line[16384];
    memset(&reader, 0, sizeof reader);
    while (gen2_state.running) {
        (void)sim_gen2_agent_poll_ring();
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, 20);
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (pr == 0) continue;
        int trc = sim_treadline(&reader, fd, line, sizeof line);
        if (trc == SIM_READLINE_TOO_LONG) {
            sim_tline("SIM_ERR line_too_long\n");
            continue;
        }
        if (trc < 0) break;
        sim_gen2_agent_dispatch_line(line);
    }

    __sync_lock_test_and_set(&sim_transport_fd, -1);
    if (fd > 2) close(fd);
    if (ctrl) munmap(ctrl, FAST_SHM_CTRL_SIZE);
    if (shm_fd >= 0) close(shm_fd);
    return 0;
}
#endif
