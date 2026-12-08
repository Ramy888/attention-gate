/* Attention Gate: shared wire formats between the Watcher, the attention resmgr, the Gatekeeper,
 * the Bridge and the player. Portable C11 (the Mac unit tests include it too). */
#ifndef ATTN_H
#define ATTN_H
#include <stdint.h>
#include <time.h>

#define ATTN_PATH  "/dev/attention"
#define ATTN_MAGIC 0x4154544eu /* "ATTN" */
#define ATTN_RING  64          /* > (8 s expiry + onset bound) at the fastest frame rate, x2 */

enum attn_state { ATTN_FORWARD, ATTN_AWAY, ATTN_CLOSED, ATTN_UNKNOWN };

/* Written by the Watcher. Python: struct.pack('<IBBHQQQ', ...) = 32 bytes. */
struct attn_rec {
    uint32_t magic;
    uint8_t  state;
    uint8_t  confidence;
    uint16_t pad;
    uint64_t obs_id;
    uint64_t seq;
    uint64_t capture_ns; /* CLOCK_MONOTONIC at frame capture */
};

/* One accepted reading plus when the resmgr accepted it. */
struct attn_reply {
    struct attn_rec rec;
    uint64_t accept_ns;
};

/* A read of at least this size returns the whole ring, oldest first. */
struct attn_ring {
    uint32_t magic;
    uint32_t count;
    struct attn_reply r[ATTN_RING];
};

_Static_assert(sizeof(struct attn_rec) == 32, "record layout must match the Python writer");

/* Message types between our own processes; above _IO_MAX (511), which the system reserves. */
#define AG_MSG_START      0x1001
#define AG_MSG_TRANSCRIPT 0x1002
#define AG_MSG_ACT        0x1003

#define AG_ID_LEN   36 /* UUIDv4 text */
#define AG_TEXT_LEN 64

/* Bridge -> Gatekeeper */
struct ag_req_msg {
    uint16_t type;
    uint16_t pad;
    char     id[AG_ID_LEN + 1];
    char     text[AG_TEXT_LEN + 1];
    uint64_t arrival_ns; /* stamped by the Bridge on CLOCK_MONOTONIC */
};

/* Gatekeeper -> Bridge */
struct ag_req_reply {
    int32_t has_decision;
    int32_t allow;
    char    reason[32];
};

/* RESUME and FASTER are gated like the music commands; SLOWER and CANCEL only reduce risk (never gated). */
enum ag_action { AG_ACT_NONE, AG_ACT_SKIP, AG_ACT_VOL_UP, AG_ACT_VOL_DOWN,
                 AG_ACT_RESUME, AG_ACT_FASTER, AG_ACT_SLOWER, AG_ACT_CANCEL };

/* Gatekeeper -> player */
struct ag_act_msg {
    uint16_t type;
    uint16_t action;
    char     id[AG_ID_LEN + 1];
    uint64_t deadline_ns;
};

enum ag_act_result { AG_ACKED = 1, AG_ALREADY = 2, AG_EXPIRED = 3 };

/* player -> Gatekeeper */
struct ag_act_reply {
    int32_t result;
};

#define AG_GATE_NAME   "attn_gate"
#define AG_PLAYER_NAME "attn_player"

static inline uint64_t attn_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

#endif
