/* The gate rule: one pure function, no I/O, no clock. Portable C11. */
#ifndef DECIDE_H
#define DECIDE_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t obs_id;
    uint64_t capture_ns;
    uint64_t accept_ns;
    uint8_t  state; /* enum attn_state */
} reading_t;

typedef struct {
    uint64_t fresh_ns; /* F: max age of the onset anchor and of the newest reading */
    uint64_t gap_ns;   /* G: max spacing between consecutive readings; F < G */
    uint64_t onset_ns; /* onset bound: t0 = START arrival - onset bound */
} limits_t;

typedef enum {
    D_ALLOW,
    D_NO_ANCHOR,       /* no reading captured at or before t0 */
    D_ANCHOR_AWAY,     /* the reading at t0 is not FORWARD */
    D_ANCHOR_STALE,    /* the reading at t0 is older than F */
    D_AWAY,            /* AWAY inside the window */
    D_CLOSED,          /* CLOSED inside the window that is not an isolated blink */
    D_UNKNOWN,         /* UNKNOWN inside the window */
    D_GAP,             /* two consecutive readings more than G apart */
    D_STALE,           /* newest reading older than F at td */
    D_NREASONS
} reason_t;

typedef struct {
    reason_t reason;  /* D_ALLOW means allow */
    size_t   first;   /* cited readings are rs[first .. first + n) */
    size_t   n;
} decision_t;

/* rs: readings sorted by capture time (the resmgr guarantees it), any accept times.
 * Only readings accepted at or before td and captured at or before td are used.
 * Cited = the anchor (latest captured <= t0, if any) plus every used reading captured in (t0, td].
 * Because the input is sorted and accept times rise with it, the cited readings are contiguous. */
decision_t decide(const reading_t *rs, size_t n, uint64_t t0, uint64_t td, const limits_t *L);

const char *reason_name(reason_t r);

#endif
