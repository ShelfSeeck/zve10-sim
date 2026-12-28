/* Gen2 BIONZ XR (AArch64 CXD90057) shared-memory, HOSDAP02, and input event ABI.
 * Exact binary layout aligned with simcore/capture.py and simcore/gen_adapters.py.
 */
#ifndef SIM_GEN2_BRIDGE_H
#define SIM_GEN2_BRIDGE_H

#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* ==================== Fast SHM Control & Ring Protocol ==================== */
#define FAST_SHM_MAGIC          UINT32_C(0x314D4853) /* "SHM1" LE */
#define FAST_SHM_VERSION        UINT32_C(1)
#define FAST_SHM_MEMFD_OFFSET   UINT64_C(0x3DE100000)

#define FAST_SHM_CTRL_SIZE      4096u
#define FAST_SHM_KEY_RING_SIZE  64u
#define FAST_SHM_OSD_SLOT_SIZE  0x200000u
#define FAST_SHM_OSD_SLOT0_OFF  0x001000u
#define FAST_SHM_OSD_SLOT1_OFF  0x201000u
#define FAST_SHM_PLAYBACK_OFF   0x401000u
#define FAST_SHM_CMOS_OFF       0x601000u

enum fast_shm_pixel_format {
    FAST_SHM_FMT_RGBA4444 = 1,
    FAST_SHM_FMT_XRGB8888 = 2,
    FAST_SHM_FMT_RGB24    = 3,
};

enum fast_shm_event_type {
    FAST_SHM_EV_KEY          = 1,
    FAST_SHM_EV_DIAL         = 2,
    FAST_SHM_EV_TOUCH        = 3,
    FAST_SHM_EV_MODE_DIAL    = 4,
    FAST_SHM_EV_SHOOT_SWITCH = 5,
};

struct fast_shm_key_cmd {
    uint32_t seq;
    uint32_t event_type;
    uint32_t code;
    uint32_t value;
    int32_t  x;
    int32_t  y;
    uint32_t flags;
    uint32_t reserved;
};

struct fast_shm_video_ctrl {
    uint32_t recording;
    uint32_t mode;
    uint32_t fps_x100;
    uint32_t width;
    uint32_t height;
    uint32_t frame_count;
    uint64_t elapsed_ms;
    uint32_t bitrate_kbps;
    uint32_t codec;
    uint8_t  reserved[24];
};

struct fast_shm_ctrl {
    /* 0x000: OSD ping-pong metadata */
    uint32_t magic;
    uint32_t version;
    uint32_t osd_width;
    uint32_t osd_height;
    uint32_t osd_format;
    uint32_t osd_active_slot;
    uint32_t osd_seq;
    uint32_t osd_slot_size;
    uint32_t osd_slot0_off;
    uint32_t osd_slot1_off;

    /* 0x028: Playback background buffer */
    uint32_t playback_active;
    uint32_t playback_width;
    uint32_t playback_height;
    uint32_t playback_off;
    uint32_t playback_seq;

    /* 0x03C: Custom CMOS live-view frame buffer */
    uint32_t cmos_active;
    uint32_t cmos_width;
    uint32_t cmos_height;
    uint32_t cmos_off;
    uint32_t cmos_seq;

    /* 0x050: SPSC key ring + dial/switch states */
    uint32_t key_ring_head;
    uint32_t key_ring_tail;
    uint32_t key_ring_size;
    uint32_t mode_dial_status;
    uint32_t shoot_switch_status;
    uint32_t reserved0[7];

    /* 0x080: Video status block */
    struct fast_shm_video_ctrl video;
    uint8_t reserved1[64];

    /* 0x100: 64-slot SPSC input command ring */
    struct fast_shm_key_cmd key_ring[FAST_SHM_KEY_RING_SIZE];
    uint8_t reserved2[1792];
};

_Static_assert(sizeof(struct fast_shm_key_cmd) == 32u, "fast_shm_key_cmd must be 32 bytes");
_Static_assert(sizeof(struct fast_shm_video_ctrl) == 64u, "fast_shm_video_ctrl must be 64 bytes");
_Static_assert(sizeof(struct fast_shm_ctrl) == 4096u, "fast_shm_ctrl must be 4096 bytes");
_Static_assert(offsetof(struct fast_shm_ctrl, playback_active) == 0x028u, "playback_active offset mismatch");
_Static_assert(offsetof(struct fast_shm_ctrl, cmos_active) == 0x03Cu, "cmos_active offset mismatch");
_Static_assert(offsetof(struct fast_shm_ctrl, key_ring_head) == 0x050u, "key_ring_head offset mismatch");
_Static_assert(offsetof(struct fast_shm_ctrl, video) == 0x080u, "video offset mismatch");
_Static_assert(offsetof(struct fast_shm_ctrl, key_ring) == 0x100u, "key_ring offset mismatch");

/* ==================== HOSDAP02 639,458-Byte Container ==================== */
#define HOSDAP02_MAGIC                "HOSDAP02"
#define HOSDAP02_VERSION              UINT32_C(2)
#define HOSDAP02_HEADER_SIZE          128u
#define HOSDAP02_DEFAULT_PAYLOAD_SIZE 639330u
#define HOSDAP02_CONTAINER_SIZE       639458u

struct hosdap02_header {
    char     magic[8];
    uint32_t version;
    uint32_t header_size;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t pixel_format;
    uint32_t payload_size;
    uint32_t flags;
    uint64_t seq;
    uint64_t timestamp_us;
    uint64_t payload_fnv1a64;
    uint8_t  reserved[64];
};

_Static_assert(sizeof(struct hosdap02_header) == HOSDAP02_HEADER_SIZE, "hosdap02_header must be 128 bytes");
_Static_assert(offsetof(struct hosdap02_header, width) == 0x10u, "hosdap02 width offset mismatch");
_Static_assert(offsetof(struct hosdap02_header, payload_size) == 0x20u, "hosdap02 payload_size offset mismatch");
_Static_assert(offsetof(struct hosdap02_header, seq) == 0x28u, "hosdap02 seq offset mismatch");
_Static_assert(offsetof(struct hosdap02_header, payload_fnv1a64) == 0x38u, "hosdap02 fnv1a64 offset mismatch");
_Static_assert(HOSDAP02_HEADER_SIZE + HOSDAP02_DEFAULT_PAYLOAD_SIZE == HOSDAP02_CONTAINER_SIZE,
               "HOSDAP02 default container size must be 639458 bytes");

/* ==================== Mode Dial & Shoot Switch Tables ==================== */
enum sim_gen2_mode_dial {
    SIM_GEN2_MODE_AUTO = 1,
    SIM_GEN2_MODE_P    = 3,
    SIM_GEN2_MODE_S    = 4,
    SIM_GEN2_MODE_A    = 5,
    SIM_GEN2_MODE_M    = 6,
    SIM_GEN2_MODE_MR1  = 7,
    SIM_GEN2_MODE_MR2  = 19,
    SIM_GEN2_MODE_MR3  = 20,
};

enum sim_gen2_shoot_switch {
    SIM_GEN2_SHOOT_STILL = 1,
    SIM_GEN2_SHOOT_MOVIE = 2,
    SIM_GEN2_SHOOT_SQ    = 3,
};

struct sim_gen2_mode_entry {
    const char *name;
    uint32_t status;
};

static const struct sim_gen2_mode_entry sim_gen2_mode_table[] = {
    {"AUTO", SIM_GEN2_MODE_AUTO},
    {"P",    SIM_GEN2_MODE_P},
    {"S",    SIM_GEN2_MODE_S},
    {"A",    SIM_GEN2_MODE_A},
    {"M",    SIM_GEN2_MODE_M},
    {"MR1",  SIM_GEN2_MODE_MR1},
    {"MR2",  SIM_GEN2_MODE_MR2},
    {"MR3",  SIM_GEN2_MODE_MR3},
};

static inline int sim_gen2_strcasecmp(const char *a, const char *b)
{
    if (!a || !b) return -1;
    while (*a && *b) {
        int ca = toupper((unsigned char)*a++);
        int cb = toupper((unsigned char)*b++);
        if (ca != cb) return ca - cb;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

static inline uint32_t sim_gen2_mode_from_name(const char *name)
{
    if (!name || !*name) return 0u;
    for (size_t i = 0; i < sizeof sim_gen2_mode_table / sizeof sim_gen2_mode_table[0]; ++i) {
        if (sim_gen2_strcasecmp(name, sim_gen2_mode_table[i].name) == 0) {
            return sim_gen2_mode_table[i].status;
        }
    }
    return 0u;
}

static inline const char *sim_gen2_mode_name(uint32_t status)
{
    for (size_t i = 0; i < sizeof sim_gen2_mode_table / sizeof sim_gen2_mode_table[0]; ++i) {
        if (sim_gen2_mode_table[i].status == status) {
            return sim_gen2_mode_table[i].name;
        }
    }
    return NULL;
}

static inline uint32_t sim_gen2_shoot_switch_from_name(const char *name)
{
    if (!name || !*name) return 0u;
    if (sim_gen2_strcasecmp(name, "STILL") == 0 || strcmp(name, "1") == 0) return SIM_GEN2_SHOOT_STILL;
    if (sim_gen2_strcasecmp(name, "MOVIE") == 0 || strcmp(name, "2") == 0) return SIM_GEN2_SHOOT_MOVIE;
    if (sim_gen2_strcasecmp(name, "SQ") == 0 || sim_gen2_strcasecmp(name, "S&Q") == 0 || strcmp(name, "3") == 0)
        return SIM_GEN2_SHOOT_SQ;
    return 0u;
}

/* ==================== Input Event Packers (App32 / Infra20 / FX30) ==================== */
/* Dial single-event encoding: NO release event is emitted after a dial tick. */
#define SIM_GEN2_DIAL_CW   UINT32_C(0x00000400)
#define SIM_GEN2_DIAL_CCW  UINT32_C(0xFFFFFC00)
#define SIM_GEN2_FX30_MAGIC UINT32_C(0x30335846) /* "FX30" LE */

struct sim_gen2_app32_event {
    uint32_t event_type;
    uint32_t code;
    uint32_t value;
    uint32_t param;
    uint64_t timestamp_us;
    uint32_t seq;
    uint32_t flags;
};

struct sim_gen2_infra20_event {
    uint32_t code;
    uint32_t value;
    uint32_t press;
    uint32_t release;
    uint32_t flags;
};

struct sim_gen2_fx30_event {
    uint32_t magic;
    uint32_t channel;
    uint32_t code;
    uint32_t value;
    int32_t  x;
    int32_t  y;
    uint32_t seq;
    uint32_t checksum;
};

_Static_assert(sizeof(struct sim_gen2_app32_event) == 32u, "App32 event must be 32 bytes");
_Static_assert(sizeof(struct sim_gen2_infra20_event) == 20u, "Infra20 event must be 20 bytes");
_Static_assert(sizeof(struct sim_gen2_fx30_event) == 32u, "FX30 event must be 32 bytes");

static inline uint32_t sim_gen2_dial_delta_word(int delta)
{
    return (delta >= 0) ? SIM_GEN2_DIAL_CW : SIM_GEN2_DIAL_CCW;
}

static inline void sim_gen2_pack_app32_key(struct sim_gen2_app32_event *ev,
                                           uint32_t code, uint32_t pressed,
                                           uint32_t seq, uint64_t ts_us)
{
    memset(ev, 0, sizeof *ev);
    ev->event_type = FAST_SHM_EV_KEY;
    ev->code = code;
    ev->value = pressed ? 1u : 0u;
    ev->timestamp_us = ts_us;
    ev->seq = seq;
}

static inline void sim_gen2_pack_app32_dial(struct sim_gen2_app32_event *ev,
                                            uint32_t code, int delta,
                                            uint32_t seq, uint64_t ts_us)
{
    memset(ev, 0, sizeof *ev);
    ev->event_type = FAST_SHM_EV_DIAL;
    ev->code = code;
    ev->value = sim_gen2_dial_delta_word(delta);
    ev->timestamp_us = ts_us;
    ev->seq = seq;
}

static inline void sim_gen2_pack_app32_mode(struct sim_gen2_app32_event *ev,
                                            uint32_t mode_status,
                                            uint32_t seq, uint64_t ts_us)
{
    memset(ev, 0, sizeof *ev);
    ev->event_type = FAST_SHM_EV_MODE_DIAL;
    ev->code = 0u;
    ev->value = mode_status;
    ev->timestamp_us = ts_us;
    ev->seq = seq;
}

static inline void sim_gen2_pack_app32_touch(struct sim_gen2_app32_event *ev,
                                             uint32_t state, int32_t x, int32_t y,
                                             uint32_t seq, uint64_t ts_us)
{
    memset(ev, 0, sizeof *ev);
    ev->event_type = FAST_SHM_EV_TOUCH;
    ev->code = 0x11013001u;
    ev->value = state;
    ev->param = (((uint32_t)(uint16_t)x) << 16) | (uint32_t)(uint16_t)y;
    ev->timestamp_us = ts_us;
    ev->seq = seq;
}

static inline void sim_gen2_pack_infra20_key(struct sim_gen2_infra20_event *ev,
                                             uint32_t code, uint32_t pressed)
{
    memset(ev, 0, sizeof *ev);
    ev->code = code;
    ev->value = pressed ? 1u : 0u;
    ev->press = pressed ? 1u : 0u;
    ev->release = pressed ? 0u : 1u;
    ev->flags = 1u;
}

static inline void sim_gen2_pack_infra20_dial(struct sim_gen2_infra20_event *ev,
                                              uint32_t code, int delta)
{
    memset(ev, 0, sizeof *ev);
    ev->code = code;
    ev->value = sim_gen2_dial_delta_word(delta);
    ev->press = (delta > 0) ? 1u : 0u;
    ev->release = (delta < 0) ? 1u : 0u;
    ev->flags = 1u;
}

static inline uint32_t sim_gen2_fx30_checksum(const struct sim_gen2_fx30_event *ev)
{
    uint32_t w[7];
    memcpy(w, ev, sizeof w);
    uint32_t h = UINT32_C(0x811C9DC5);
    for (size_t i = 0; i < 7u; ++i) {
        h ^= w[i];
        h *= UINT32_C(0x01000193);
    }
    return h;
}

static inline void sim_gen2_pack_fx30(struct sim_gen2_fx30_event *ev,
                                      uint32_t channel, uint32_t code,
                                      uint32_t value, int32_t x, int32_t y,
                                      uint32_t seq)
{
    memset(ev, 0, sizeof *ev);
    ev->magic = SIM_GEN2_FX30_MAGIC;
    ev->channel = channel;
    ev->code = code;
    ev->value = value;
    ev->x = x;
    ev->y = y;
    ev->seq = seq;
    ev->checksum = sim_gen2_fx30_checksum(ev);
}

static inline int sim_gen2_verify_fx30(const struct sim_gen2_fx30_event *ev)
{
    if (!ev || ev->magic != SIM_GEN2_FX30_MAGIC) return 0;
    return ev->checksum == sim_gen2_fx30_checksum(ev);
}

/* ==================== FNV-1a64 & HOSDAP02 Verifier ==================== */
static inline uint64_t sim_gen2_fnv1a64(const uint8_t *data, size_t len)
{
    uint64_t h = UINT64_C(0xcbf29ce484222325);
    if (!data || len == 0u) return h;
    for (size_t i = 0; i < len; ++i) {
        h ^= (uint64_t)data[i];
        h *= UINT64_C(0x100000001b3);
    }
    return h;
}

static inline void hosdap02_init_header(struct hosdap02_header *hdr,
                                        uint32_t width, uint32_t height,
                                        uint32_t stride, uint32_t pixel_format,
                                        const uint8_t *payload, uint32_t payload_size,
                                        uint64_t seq, uint64_t timestamp_us)
{
    memset(hdr, 0, sizeof *hdr);
    memcpy(hdr->magic, HOSDAP02_MAGIC, 8);
    hdr->version = HOSDAP02_VERSION;
    hdr->header_size = HOSDAP02_HEADER_SIZE;
    hdr->width = width;
    hdr->height = height;
    hdr->stride = stride;
    hdr->pixel_format = pixel_format;
    hdr->payload_size = payload_size;
    hdr->seq = seq;
    hdr->timestamp_us = timestamp_us;
    hdr->payload_fnv1a64 = sim_gen2_fnv1a64(payload, payload_size);
}

/* Returns 0 on valid HOSDAP02 container + matching FNV-1a64, negative error code otherwise. */
static inline int hosdap02_verify_container(const uint8_t *buf, size_t len,
                                            struct hosdap02_header *out_hdr)
{
    if (!buf || len < HOSDAP02_HEADER_SIZE) return -1;
    struct hosdap02_header hdr;
    memcpy(&hdr, buf, sizeof hdr);
    if (memcmp(hdr.magic, HOSDAP02_MAGIC, 8) != 0) return -2;
    if (hdr.version != HOSDAP02_VERSION || hdr.header_size != HOSDAP02_HEADER_SIZE) return -3;
    if (hdr.pixel_format < FAST_SHM_FMT_RGBA4444 || hdr.pixel_format > FAST_SHM_FMT_RGB24) return -4;
    if (hdr.payload_size == 0u || (size_t)hdr.payload_size > len - HOSDAP02_HEADER_SIZE) return -5;
    uint64_t calc = sim_gen2_fnv1a64(buf + HOSDAP02_HEADER_SIZE, hdr.payload_size);
    if (calc != hdr.payload_fnv1a64) return -6;
    if (out_hdr) *out_hdr = hdr;
    return 0;
}

/* ==================== Fast SHM SPSC Ring & Lifecycle Helpers ==================== */
static inline void fast_shm_ctrl_init(struct fast_shm_ctrl *ctrl,
                                      uint32_t osd_width, uint32_t osd_height,
                                      uint32_t osd_format)
{
    memset(ctrl, 0, sizeof *ctrl);
    ctrl->magic = FAST_SHM_MAGIC;
    ctrl->version = FAST_SHM_VERSION;
    ctrl->osd_width = osd_width;
    ctrl->osd_height = osd_height;
    ctrl->osd_format = osd_format;
    ctrl->osd_slot_size = FAST_SHM_OSD_SLOT_SIZE;
    ctrl->osd_slot0_off = FAST_SHM_OSD_SLOT0_OFF;
    ctrl->osd_slot1_off = FAST_SHM_OSD_SLOT1_OFF;
    ctrl->playback_off = FAST_SHM_PLAYBACK_OFF;
    ctrl->cmos_off = FAST_SHM_CMOS_OFF;
    ctrl->key_ring_size = FAST_SHM_KEY_RING_SIZE;
    ctrl->mode_dial_status = SIM_GEN2_MODE_P;
    ctrl->shoot_switch_status = SIM_GEN2_SHOOT_STILL;
}

static inline int fast_shm_ctrl_valid(const struct fast_shm_ctrl *ctrl)
{
    if (!ctrl) return 0;
    if (ctrl->magic != FAST_SHM_MAGIC || ctrl->version != FAST_SHM_VERSION) return 0;
    if (ctrl->key_ring_size != FAST_SHM_KEY_RING_SIZE) return 0;
    if (ctrl->osd_active_slot > 1u) return 0;
    return 1;
}

static inline uint32_t fast_shm_active_osd_offset(const struct fast_shm_ctrl *ctrl)
{
    if (!ctrl) return 0u;
    uint32_t slot = __atomic_load_n(&ctrl->osd_active_slot, __ATOMIC_ACQUIRE);
    return (slot == 1u) ? ctrl->osd_slot1_off : ctrl->osd_slot0_off;
}

/* Producer push (host side or CLI): returns 0 on success, -1 if ring full or invalid. */
static inline int fast_shm_ring_push(struct fast_shm_ctrl *ctrl,
                                     const struct fast_shm_key_cmd *cmd)
{
    if (!fast_shm_ctrl_valid(ctrl) || !cmd) return -1;
    uint32_t head = __atomic_load_n(&ctrl->key_ring_head, __ATOMIC_RELAXED);
    uint32_t tail = __atomic_load_n(&ctrl->key_ring_tail, __ATOMIC_ACQUIRE);
    uint32_t next = (head + 1u) % FAST_SHM_KEY_RING_SIZE;
    if (next == tail) return -1;
    ctrl->key_ring[head] = *cmd;
    __atomic_store_n(&ctrl->key_ring_head, next, __ATOMIC_RELEASE);
    return 0;
}

/* Consumer pop (guest agent): returns 1 if popped, 0 if empty, -1 if invalid. */
static inline int fast_shm_ring_pop(struct fast_shm_ctrl *ctrl,
                                    struct fast_shm_key_cmd *out_cmd)
{
    if (!fast_shm_ctrl_valid(ctrl) || !out_cmd) return -1;
    uint32_t tail = __atomic_load_n(&ctrl->key_ring_tail, __ATOMIC_RELAXED);
    uint32_t head = __atomic_load_n(&ctrl->key_ring_head, __ATOMIC_ACQUIRE);
    if (tail == head) return 0;
    *out_cmd = ctrl->key_ring[tail];
    uint32_t next = (tail + 1u) % FAST_SHM_KEY_RING_SIZE;
    __atomic_store_n(&ctrl->key_ring_tail, next, __ATOMIC_RELEASE);
    return 1;
}

#endif
