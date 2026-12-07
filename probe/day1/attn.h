/* Day-1 probe: one attention reading as written to /dev/attention. */
#ifndef ATTN_H
#define ATTN_H
#include <stdint.h>
#include <time.h>

#define ATTN_PATH  "/dev/attention"
#define ATTN_MAGIC 0x4154544eu /* "ATTN" */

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

/* Returned by a read: the latest accepted reading plus when the resmgr accepted it. */
struct attn_reply {
    struct attn_rec rec;
    uint64_t accept_ns;
};

_Static_assert(sizeof(struct attn_rec) == 32, "record layout must match the Python writer");

static inline uint64_t attn_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

#endif
