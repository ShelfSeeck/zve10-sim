/* Thin Gen3 BIONZ XR2 (AArch64 CXD90201 / A7M5) guest UART & sim-shd RPC agent.
 * Reuses common/sim_wire.h, common/sim_b64.h, and common/sim_device_rpc.h.
 * Host-testable under #ifdef SIM_GEN3_HOST_TEST.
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
#include "sim_gen3_bridge.h"

struct sim_gen3_agent_state {
    uint64_t lcd_phys;
    uint64_t frame_seq;
    uint64_t last_hash;
    int has_hash;
    const uint8_t *test_lcd_buf;
    size_t test_lcd_len;
    uint32_t last_key_code;
    int last_dial_delta;
    int running;
};

static struct sim_gen3_agent_state gen3_state = {
    .lcd_phys = SIM_GEN3_LCD_PHYS_START,
    .frame_seq = 0,
    .last_hash = 0,
    .has_hash = 0,
    .test_lcd_buf = NULL,
    .test_lcd_len = 0,
    .last_key_code = 0,
    .last_dial_delta = 0,
    .running = 1,
};

SIM_MAYBE_UNUSED static void sim_gen3_agent_reset(void)
{
    memset(&gen3_state, 0, sizeof gen3_state);
    gen3_state.lcd_phys = SIM_GEN3_LCD_PHYS_START;
    gen3_state.running = 1;
}

SIM_MAYBE_UNUSED static void sim_gen3_agent_attach_test_lcd(const uint8_t *buf, size_t len)
{
    gen3_state.test_lcd_buf = buf;
    gen3_state.test_lcd_len = len;
}

static int sim_gen3_poll_lcd_frame(uint32_t draw_us)
{
    if (!sim_gen3_lcd_phys_valid(gen3_state.lcd_phys, SIM_GEN3_LCD_BYTES)) {
        return -1;
    }
    uint64_t h = 0;
    if (gen3_state.test_lcd_buf && gen3_state.test_lcd_len >= SIM_GEN3_LCD_BYTES) {
        h = sim_gen3_fnv1a64(gen3_state.test_lcd_buf, SIM_GEN3_LCD_BYTES);
    } else {
        int fd = open("/dev/mem", O_RDONLY | O_CLOEXEC);
        if (fd < 0) return -1;
        void *map = mmap(NULL, SIM_GEN3_LCD_BYTES, PROT_READ, MAP_SHARED,
                         fd, (off_t)gen3_state.lcd_phys);
        close(fd);
        if (map == MAP_FAILED) return -1;
        h = sim_gen3_fnv1a64((const uint8_t *)map, SIM_GEN3_LCD_BYTES);
        munmap(map, SIM_GEN3_LCD_BYTES);
    }
    if (gen3_state.has_hash && h == gen3_state.last_hash) {
        return 0;
    }
    gen3_state.last_hash = h;
    gen3_state.has_hash = 1;
    gen3_state.frame_seq++;
    char fline[128];
    if (sim_gen3_format_frame_line(fline, sizeof fline, gen3_state.frame_seq,
                                   gen3_state.lcd_phys, draw_us) > 0) {
        sim_tline("%s", fline);
    }
    return 1;
}

static void sim_gen3_cmd_ping(const char *arg)
{
    (void)arg;
    sim_tline("SIM_PONG\n");
}

static void sim_gen3_cmd_frames(const char *arg)
{
    (void)arg;
    sim_tline("SIM_FRAMES %" PRIu64 "\n", gen3_state.frame_seq);
}

static void sim_gen3_cmd_lcd_info(const char *arg)
{
    (void)arg;
    sim_tline("SIM_LCD_INFO phys=0x%" PRIx64 " width=%u height=%u bpp=%u bytes=%u range=0x%" PRIx64 "..0x%" PRIx64 "\n",
              gen3_state.lcd_phys, SIM_GEN3_LCD_WIDTH, SIM_GEN3_LCD_HEIGHT,
              SIM_GEN3_LCD_BPP, SIM_GEN3_LCD_BYTES,
              SIM_GEN3_LCD_PHYS_START, SIM_GEN3_LCD_PHYS_END);
}

static void sim_gen3_cmd_lcd_set_phys(const char *arg)
{
    char *end = NULL;
    unsigned long long phys = strtoull(arg, &end, 16);
    if (end == arg || !sim_gen3_lcd_phys_valid((uint64_t)phys, SIM_GEN3_LCD_BYTES)) {
        sim_tline("SIM_ERR bad_lcd_phys\n");
        return;
    }
    gen3_state.lcd_phys = (uint64_t)phys;
    gen3_state.has_hash = 0;
    sim_tline("SIM_LCD_PHYS_OK 0x%" PRIx64 "\n", gen3_state.lcd_phys);
}

static void sim_gen3_cmd_lcd_poll(const char *arg)
{
    (void)arg;
    int rc = sim_gen3_poll_lcd_frame(0u);
    if (rc < 0) sim_tline("SIM_ERR lcd_read\n");
    else if (rc == 0) sim_tline("SIM_LCD_UNCHANGED %" PRIu64 "\n", gen3_state.frame_seq);
}

static void sim_gen3_cmd_keyin(const char *arg)
{
    char *end = NULL;
    uint32_t code = (uint32_t)strtoul(arg, &end, 16);
    if (end == arg) { sim_tline("SIM_ERR bad_keyin\n"); return; }
    gen3_state.last_key_code = code;
    sim_tline("SIM_KEYIN_OK 0x%08x\n", (unsigned)code);
}

static void sim_gen3_cmd_dial(const char *arg)
{
    char which[16] = {0};
    int delta = 0;
    if (sscanf(arg, "%15s %d", which, &delta) != 2 || delta == 0) {
        sim_tline("SIM_ERR bad_dial\n");
        return;
    }
    if (delta > 32) delta = 32;
    else if (delta < -32) delta = -32;
    gen3_state.last_dial_delta = delta;
    sim_tline("SIM_DIAL_OK %s %d\n", which, delta);
}

struct sim_gen3_cmd_entry {
    const char *name;
    uint8_t len;
    uint8_t has_arg;
    void (*fn)(const char *);
};

#define GEN3_CMD_ARG(lit, handler)   { lit, (uint8_t)(sizeof(lit) - 1u), 1u, handler }
#define GEN3_CMD_EXACT(lit, handler) { lit, (uint8_t)(sizeof(lit) - 1u), 0u, handler }

static const struct sim_gen3_cmd_entry sim_gen3_cmds[] = {
    GEN3_CMD_EXACT("PING",             sim_gen3_cmd_ping),
    GEN3_CMD_EXACT("FRAMES",           sim_gen3_cmd_frames),
    GEN3_CMD_EXACT("LCD_INFO",         sim_gen3_cmd_lcd_info),
    GEN3_CMD_ARG("LCD_SET_PHYS ",      sim_gen3_cmd_lcd_set_phys),
    GEN3_CMD_EXACT("LCD_POLL",         sim_gen3_cmd_lcd_poll),
    GEN3_CMD_ARG("KEYIN ",             sim_gen3_cmd_keyin),
    GEN3_CMD_ARG("DIAL ",              sim_gen3_cmd_dial),
    GEN3_CMD_ARG("SET_TEMP ",          sim_handle_set_temp),
    GEN3_CMD_ARG("CAT_LOG ",           sim_handle_cat_log),
    GEN3_CMD_ARG("SH_EXEC ",           sim_handle_sh_exec),
    GEN3_CMD_ARG("FILE_PUT_BEGIN ",    sim_handle_put_begin),
    GEN3_CMD_ARG("FILE_PUT_CHUNK ",    sim_handle_put_chunk),
    GEN3_CMD_ARG("FILE_PUT_END ",      sim_handle_put_end),
    GEN3_CMD_ARG("FILE_GET ",          sim_handle_file_get),
    GEN3_CMD_EXACT("SYNC_FS",          sim_handle_sync_fs),
    GEN3_CMD_EXACT("PREPARE_SHUTDOWN", sim_handle_prepare_shutdown),
};

SIM_MAYBE_UNUSED static void sim_gen3_agent_dispatch_line(const char *line)
{
    if (!line) return;
    if (strcmp(line, "STOP") == 0) {
        gen3_state.running = 0;
        sim_tline("SIM_STOPPED\n");
        return;
    }
    for (size_t i = 0; i < sizeof sim_gen3_cmds / sizeof sim_gen3_cmds[0]; ++i) {
        const struct sim_gen3_cmd_entry *e = &sim_gen3_cmds[i];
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

#ifndef SIM_GEN3_HOST_TEST
int main(int argc, char **argv)
{
    const char *uart_dev = "/dev/ttyS0";
    const char *model_id = SIM_GEN3_MODEL_DEFAULT;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--uart") == 0 && i + 1 < argc) {
            uart_dev = argv[++i];
        } else if (strcmp(argv[i], "--model") == 0 && i + 1 < argc) {
            model_id = argv[++i];
        }
    }

    int fd = sim_open_raw(uart_dev, O_RDWR | O_NOCTTY | O_CLOEXEC, 0);
    if (fd < 0) fd = 0;
    __sync_lock_test_and_set(&sim_transport_fd, (fd == 0) ? 1 : fd);

    char ready[192];
    if (sim_gen3_format_ready_line(ready, sizeof ready, model_id) > 0) {
        sim_tline("\n%s", ready);
    }

    static struct sim_line_reader reader;
    static char line[16384];
    memset(&reader, 0, sizeof reader);
    while (gen3_state.running) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, 50);
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (pr == 0) {
            (void)sim_gen3_poll_lcd_frame(0u);
            continue;
        }
        int trc = sim_treadline(&reader, fd, line, sizeof line);
        if (trc == SIM_READLINE_TOO_LONG) {
            sim_tline("SIM_ERR line_too_long\n");
            continue;
        }
        if (trc < 0) break;
        sim_gen3_agent_dispatch_line(line);
    }

    __sync_lock_test_and_set(&sim_transport_fd, -1);
    if (fd > 2) close(fd);
    return 0;
}
#endif
