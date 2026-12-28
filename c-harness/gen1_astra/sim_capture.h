/* Frame present notifications, pagemap pinning fallback, and Capture Table proxy (Gen1 Astra). */
#ifndef SIM_CAPTURE_H
#define SIM_CAPTURE_H

#include <sys/mman.h>

#ifndef SIM_GEN1_RAM_SIZE
#define SIM_GEN1_RAM_SIZE 0x40000000u
#endif

static pthread_mutex_t sim_cap_mutex = PTHREAD_MUTEX_INITIALIZER;
static struct headless_snapshot sim_latest;
static int sim_latest_valid = 0;
static struct headless_snapshot sim_retained;
static uint32_t sim_capture_id = 0;
static struct headless_snapshot sim_persist;
static int sim_persist_ready = 0;
static int sim_layout_sent = 0;

static int sim_fill_pages(struct headless_snapshot *s)
{
    if (!s->pixels || sysconf(_SC_PAGESIZE) != 4096) return -1;
    int fd = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    s->segments = 0;
    int err = 0;
    for (size_t off = 0; off < HEADLESS_BYTES;) {
        uintptr_t addr = (uintptr_t)s->pixels + off;
        uint64_t entry = 0;
        size_t got = 0;
        off_t pos = (off_t)((addr / 4096) * 8);
        while (got < sizeof entry) {
            ssize_t r = pread(fd, (unsigned char *)&entry + got, sizeof entry - got, pos + (off_t)got);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) { err = -1; goto done; }
            got += (size_t)r;
        }
        uint64_t pfn = entry & ((UINT64_C(1) << 55) - 1);
        uint64_t phys = pfn * 4096 + (addr & 4095);
        size_t seg_len = 4096 - (addr & 4095);
        if (seg_len > HEADLESS_BYTES - off) seg_len = HEADLESS_BYTES - off;
        if (!(entry & (UINT64_C(1) << 63)) || (entry & (UINT64_C(1) << 62)) ||
            !pfn || pfn >= 0x40000u || phys > SIM_GEN1_RAM_SIZE - seg_len ||
            s->segments >= HEADLESS_MAX_PAGES) {
            err = -1;
            goto done;
        }
        s->page[s->segments++] = (struct headless_segment){phys, off, seg_len};
        off += seg_len;
    }
done:
    close(fd);
    return err;
}

static void sim_emit_fb_layout_if_needed(void)
{
    if (sim_layout_sent || !sim_persist_ready) return;
    if (__sync_fetch_and_add(&sim_transport_fd, 0) < 0) return;
    sim_layout_sent = 1;
    sim_tline("UI_FB_LAYOUT {\"width\":640,\"height\":480,\"byte_length\":%u,\"segments\":%u}\n",
              (unsigned)HEADLESS_BYTES, sim_persist.segments);
    for (unsigned i = 0; i < sim_persist.segments; ++i) {
        sim_tline("UI_FB_PAGE {\"index\":%u,\"physical\":%" PRIu64 ",\"offset\":%zu,\"length\":%zu}\n",
                  i, sim_persist.page[i].physical, sim_persist.page[i].offset, sim_persist.page[i].length);
    }
    sim_tline("UI_FB_LAYOUT_DONE\n");
}

/* Hot path: emit minimal UI_FRAME line directly when phys is valid. */
static void sim_on_present_pixels(const unsigned char *pixels, uint32_t phys, uint64_t frame_num)
{
    uint32_t draw_us = sim_draw_elapsed_us();
    if (phys > 0u && phys <= SIM_GEN1_RAM_SIZE - HEADLESS_BYTES) {
        if (__sync_fetch_and_add(&sim_transport_fd, 0) >= 0) {
            sim_tline("UI_FRAME %" PRIu64 " %08" PRIx32 " %u\n", frame_num, phys, draw_us);
        }
        return;
    }
    if (!pixels) return;
    unsigned char *copy = (unsigned char *)malloc(HEADLESS_BYTES);
    if (!copy) return;
    memcpy(copy, pixels, HEADLESS_BYTES);
    uint64_t fp = headless_fingerprint(copy, HEADLESS_BYTES);
    pthread_mutex_lock(&sim_cap_mutex);
    if (!sim_persist_ready) {
        sim_persist.pixels = (unsigned char *)malloc(HEADLESS_BYTES);
        if (sim_persist.pixels && mlock(sim_persist.pixels, HEADLESS_BYTES) == 0 && sim_fill_pages(&sim_persist) == 0) {
            sim_persist_ready = 1;
        } else {
            free(sim_persist.pixels);
            sim_persist.pixels = NULL;
        }
    }
    if (sim_persist_ready && sim_persist.pixels) {
        memcpy(sim_persist.pixels, copy, HEADLESS_BYTES);
        sim_persist.frame = frame_num;
        sim_persist.physical = phys;
        sim_persist.fingerprint = fp;
    }
    free(sim_latest.pixels);
    memset(&sim_latest, 0, sizeof sim_latest);
    sim_latest.pixels = copy;
    sim_latest.physical = phys;
    sim_latest.frame = frame_num;
    sim_latest.fingerprint = fp;
    sim_latest_valid = 1;
    pthread_mutex_unlock(&sim_cap_mutex);
    if (__sync_fetch_and_add(&sim_transport_fd, 0) >= 0) {
        sim_emit_fb_layout_if_needed();
        sim_tline("UI_FRAME %" PRIu64 " %016" PRIx64 " %u\n", frame_num, fp, draw_us);
    }
}

static void sim_handle_frames(const char *arg)
{
    (void)arg;
    sim_tline("SIM_FRAMES %" PRIu64 "\n", sim_present_seq);
}

static void sim_handle_capture(const char *arg)
{
    uint32_t ticket = (uint32_t)strtoul(arg, NULL, 10);
    if (sim_retained.pixels || ticket <= sim_capture_id) {
        sim_tline("SIM_ERR capture_busy\n");
        return;
    }
    pthread_mutex_lock(&sim_cap_mutex);
    if (!sim_latest_valid || !sim_latest.pixels) {
        pthread_mutex_unlock(&sim_cap_mutex);
        sim_tline("SIM_ERR no_frame\n");
        return;
    }
    sim_retained = sim_latest;
    sim_retained.pixels = (unsigned char *)malloc(HEADLESS_BYTES);
    if (sim_retained.pixels) memcpy(sim_retained.pixels, sim_latest.pixels, HEADLESS_BYTES);
    pthread_mutex_unlock(&sim_cap_mutex);
    if (!sim_retained.pixels || mlock(sim_retained.pixels, HEADLESS_BYTES) || sim_fill_pages(&sim_retained)) {
        free(sim_retained.pixels);
        sim_retained.pixels = NULL;
        sim_tline("SIM_ERR capture_pin\n");
        return;
    }
    sim_capture_id = ticket;
    sim_tline("UI_CAPTURE_META {\"frame\":%" PRIu64 ",\"record_index\":%u,\"bitmap\":%" PRIu32
              ",\"source_physical\":%" PRIu32 ",\"width\":640,\"height\":480,\"format\":1,\"bpp\":2,\"stride\":1280,"
              "\"byte_length\":%u,\"segments\":%u,\"fingerprint_fnv1a64\":\"%016" PRIx64 "\",\"capture_id\":%" PRIu32 "}\n",
              sim_retained.frame, sim_retained.index, sim_retained.bitmap, sim_retained.physical,
              (unsigned)HEADLESS_BYTES, sim_retained.segments, sim_retained.fingerprint, ticket);
    for (unsigned i = 0; i < sim_retained.segments; ++i) {
        sim_tline("UI_CAPTURE_PAGE {\"frame\":%" PRIu64 ",\"index\":%u,\"physical\":%" PRIu64
                  ",\"capture_offset\":%zu,\"length\":%zu}\n",
                  sim_retained.frame, i, sim_retained.page[i].physical,
                  sim_retained.page[i].offset, sim_retained.page[i].length);
    }
    sim_tline("UI_CAPTURE_READY {\"frame\":%" PRIu64 ",\"segments\":%u,\"capture_id\":%" PRIu32 "}\n",
              sim_retained.frame, sim_retained.segments, ticket);
}

static void sim_handle_ack(const char *arg)
{
    uint32_t ticket = (uint32_t)strtoul(arg, NULL, 10);
    if (sim_retained.pixels && ticket == sim_capture_id) {
        munlock(sim_retained.pixels, HEADLESS_BYTES);
        free(sim_retained.pixels);
        sim_retained.pixels = NULL;
        sim_tline("SIM_ACK %" PRIu32 "\n", ticket);
    } else {
        sim_tline("SIM_ERR bad_ack\n");
    }
}

static int sim_capture_table_send(uint32_t queue, void *message,
                                  int (*size_of)(void *), int (*send_orig)(uint32_t, void *))
{
    static pthread_mutex_t ctm_mtx = PTHREAD_MUTEX_INITIALIZER;
    static void *ctm_table = NULL;
    static uint32_t ctm_owner = 0;
    static int (*free_orig)(uint32_t, void *) = NULL;
    if (!free_orig) free_orig = (int (*)(uint32_t, void *))dlsym(RTLD_NEXT, "osal_free_msg");
    if (!message || !size_of || !send_orig || !free_orig) return -1;
    int len = size_of(message);
    uint32_t reply = *(uint32_t *)((unsigned char *)message - 4);
    uint32_t opcode = len >= 8 ? *(uint32_t *)((unsigned char *)message + 4) : 0;
    if (len < 0 || ne_capture_table_request(message, (size_t)len, reply)) {
        free_orig(queue, message);
        return -1;
    }
    pthread_mutex_lock(&ctm_mtx);
    if (!ctm_table) {
        int fd = open("/dev/mem", O_RDWR | O_SYNC | O_CLOEXEC);
        if (fd >= 0) {
            ctm_table = mmap(NULL, NE_CAPTURE_TABLE_MAPPING, PROT_READ | PROT_WRITE,
                             MAP_SHARED, fd, NE_CAPTURE_TABLE_PHYSICAL);
            if (ctm_table == MAP_FAILED) ctm_table = NULL;
            close(fd);
        }
        if (ctm_table) (void)ne_capture_table_initialize(ctm_table, NE_CAPTURE_TABLE_MAPPING);
    }
    int err = !ctm_table ? -1 : 0;
    if (!err && opcode != 0x1000 &&
        ne_capture_table_access(ctm_table, NE_CAPTURE_TABLE_MAPPING, opcode, (uint32_t)sim_gettid(), &ctm_owner)) {
        err = -1;
    }
    if (!err) {
        uint32_t resp[6] = {1, opcode, 0, opcode == 0x1000 ? NE_CAPTURE_TABLE_PHYSICAL : 0, 0, 0};
        memcpy(message, resp, sizeof resp);
    }
    pthread_mutex_unlock(&ctm_mtx);
    if (err) { free_orig(queue, message); return -1; }
    int rc = send_orig(reply, message);
    if (rc) free_orig(queue, message);
    return rc;
}

#endif
