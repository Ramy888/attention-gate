#include "decide.h"
#include "attn.h"

static const char *const names[D_NREASONS] = {
    "allow", "no-reading-at-onset", "not-forward-at-onset", "stale-at-onset",
    "away", "eyes-closed", "unknown", "gap", "stale",
};

const char *reason_name(reason_t r) { return r < D_NREASONS ? names[r] : "?"; }

decision_t decide(const reading_t *rs, size_t n, uint64_t t0, uint64_t td, const limits_t *L) {
    /* end = one past the last reading available at td (accepted and captured by then). */
    size_t end = 0;
    while (end < n && rs[end].accept_ns <= td && rs[end].capture_ns <= td) end++;

    /* anchor = latest reading captured at or before t0. */
    size_t w = 0; /* first reading captured after t0 */
    while (w < end && rs[w].capture_ns <= t0) w++;

    decision_t d = { D_ALLOW, w, end - w };
    if (w == 0) { d.reason = D_NO_ANCHOR; return d; }
    size_t a = w - 1;
    d.first = a;
    d.n = end - a;

    /* 1. anchor FORWARD and fresh at t0 */
    if (rs[a].state != ATTN_FORWARD) { d.reason = D_ANCHOR_AWAY; return d; }
    if (t0 - rs[a].capture_ns > L->fresh_ns) { d.reason = D_ANCHOR_STALE; return d; }

    /* 2. every reading in the window FORWARD, except an isolated CLOSED between two FORWARD.
     * The newest reading has no successor yet, so a CLOSED newest declines. */
    for (size_t i = w; i < end; i++) {
        uint8_t s = rs[i].state;
        if (s == ATTN_FORWARD) continue;
        if (s == ATTN_CLOSED && i + 1 < end && rs[i - 1].state == ATTN_FORWARD &&
            rs[i + 1].state == ATTN_FORWARD) continue;
        d.reason = s == ATTN_AWAY ? D_AWAY : s == ATTN_CLOSED ? D_CLOSED : D_UNKNOWN;
        return d;
    }

    /* 3. consecutive capture times never more than G apart (anchor included). The last stretch,
     * newest to td, is covered by 4: F < G, so a fresh newest reading is also within G of td. */
    for (size_t i = a + 1; i < end; i++)
        if (rs[i].capture_ns - rs[i - 1].capture_ns > L->gap_ns) { d.reason = D_GAP; return d; }

    /* 4. newest reading fresh at td (its FORWARD state is checked by 1 or 2). */
    if (td - rs[end - 1].capture_ns > L->fresh_ns) { d.reason = D_STALE; return d; }
    return d;
}
