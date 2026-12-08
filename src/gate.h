/* Gatekeeper core: request state machine, command table, durable decision log.
 * No QNX calls: time and readings come in through callbacks, so the Mac unit tests drive it. */
#ifndef GATE_H
#define GATE_H
#include <stddef.h>
#include <stdint.h>
#include "attn.h"
#include "decide.h"

#define GATE_MAX_REQ    16384 /* decided IDs are kept for dedup; covers a START every 100 ms for 27 min */
#define GATE_EXPIRY_NS  8000000000ull /* TRANSCRIPT more than 8 s after START declines */
#define GATE_ACTION_NS  2000000000ull /* action deadline = td + 2 s */
#define GATE_RETRY_NS    200000000ull /* retry an unconfirmed ALLOW every 200 ms */

/* RQ_WAITING (wait mode only): a valid command whose decision waits for a reading captured at or after
 * its TRANSCRIPT arrived, so a glance at the end of the request is seen (limits.lock, "wait"). */
enum req_phase { RQ_FREE, RQ_PENDING, RQ_WAITING, RQ_DECIDED };

typedef struct {
    char     id[AG_ID_LEN + 1];
    int      phase;
    uint64_t start_ns;    /* START arrival on QNX */
    uint64_t tr_ns;       /* first TRANSCRIPT arrival (wait mode) */
    int      allow;
    int      action;      /* enum ag_action */
    char     reason[32];
    uint64_t deadline_ns; /* ALLOW only */
    int      done;        /* ALLOW only: confirmed by the player, or ended at its deadline */
    uint64_t last_try_ns;
} req_t;

typedef struct {
    uint64_t (*now)(void *ctx);
    /* Fills rs (oldest first); returns 0, or -1 if the attention resmgr didn't answer in time. */
    int (*fetch)(void *ctx, reading_t *rs, size_t max, size_t *n);
    void *ctx;
} gate_io_t;

typedef struct {
    req_t     req[GATE_MAX_REQ];
    size_t    nreq;
    limits_t  limits;
    gate_io_t io;
    int       log_fd; /* append-only decision log, fsynced per record */
    int       wait;   /* 1: decide after a reading captured at/after the TRANSCRIPT (gate_poll) */
} gate_t;

/* Opens (creating if needed) the decision log and replays it. Returns 0 or -1 (errno set). */
int gate_open(gate_t *g, const char *log_path, const limits_t *L, gate_io_t io);

/* Both return the request; *decided_now is 1 when this call made (and logged) the decision.
 * A message for a known ID changes nothing (duplicates are ignored, decisions are final). */
const req_t *gate_on_start(gate_t *g, const char *id, uint64_t arrival_ns);
const req_t *gate_on_transcript(gate_t *g, const char *id, const char *text, uint64_t arrival_ns,
                                int *decided_now);

/* Wait mode: decides one waiting request that is ready (a reading captured at or after its TRANSCRIPT is
 * available, or F has passed since the TRANSCRIPT) and returns it; NULL when none is ready. Call it until
 * NULL. Waiting requests live in memory only: after a restart their TRANSCRIPT declines as no-start. */
const req_t *gate_poll(gate_t *g);

/* Player outcome for an ALLOW: logged durably (C = acted or already acted, X = expired). */
int gate_confirm(gate_t *g, req_t *r, int act_result);
/* ALLOWs not done whose deadline passed: log X. Returns how many were closed. */
int gate_close_expired(gate_t *g);

int ag_command(const char *text); /* enum ag_action; AG_ACT_NONE = not a command */
int ag_reduces_risk(int action);  /* 1: allowed without an attention check (slower, cancel) */
int ag_valid_id(const char *id);  /* 36-char UUID text */

#endif
