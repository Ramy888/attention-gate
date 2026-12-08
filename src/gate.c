#include "gate.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Log records, one line each, appended and fsynced before the decision is used:
 *   D <id> <allow 0|1> <action> <reason> start=<ns> t0=<ns> td=<ns> deadline=<ns> cited=<obs>:<capture>:<state>,...
 *   C <id>   the player acted (or had already acted) on this ALLOW
 *   X <id>   this ALLOW ended without action: the player refused it as expired, or never answered */

int ag_valid_id(const char *id) {
    if (strlen(id) != AG_ID_LEN) return 0;
    for (int i = 0; i < AG_ID_LEN; i++) {
        int dash = i == 8 || i == 13 || i == 18 || i == 23;
        if (dash ? id[i] != '-' : !isxdigit((unsigned char)id[i])) return 0;
    }
    return 1;
}

int ag_command(const char *text) {
    char t[AG_TEXT_LEN + 1];
    size_t n = 0;
    while (isspace((unsigned char)*text)) text++;
    for (; *text && n < AG_TEXT_LEN; text++) t[n++] = (char)tolower((unsigned char)*text);
    while (n && isspace((unsigned char)t[n - 1])) n--;
    t[n] = 0;
    if (!strcmp(t, "next")) return AG_ACT_SKIP;
    if (!strcmp(t, "louder")) return AG_ACT_VOL_UP;
    if (!strcmp(t, "quieter")) return AG_ACT_VOL_DOWN;
    if (!strcmp(t, "resume")) return AG_ACT_RESUME;
    if (!strcmp(t, "faster")) return AG_ACT_FASTER;
    if (!strcmp(t, "slower")) return AG_ACT_SLOWER;
    if (!strcmp(t, "cancel")) return AG_ACT_CANCEL;
    return AG_ACT_NONE; /* approved aliases join this table later (parked-approval path) */
}

int ag_reduces_risk(int action) { return action == AG_ACT_SLOWER || action == AG_ACT_CANCEL; }

static req_t *find(gate_t *g, const char *id) {
    for (size_t i = 0; i < g->nreq; i++)
        if (g->req[i].phase != RQ_FREE && !strcmp(g->req[i].id, id)) return &g->req[i];
    return NULL;
}

/* Decided requests are never evicted (that would lose dedup); a START that never got its
 * TRANSCRIPT within the expiry frees its slot. shortcut: linear scans over GATE_MAX_REQ slots,
 * fine at one request a second; index by id if runs ever get much longer. */
static req_t *alloc(gate_t *g, const char *id, uint64_t now) {
    req_t *r = NULL;
    if (g->nreq < GATE_MAX_REQ) r = &g->req[g->nreq++];
    else
        for (size_t i = 0; i < GATE_MAX_REQ && !r; i++)
            if (g->req[i].phase == RQ_FREE ||
                (g->req[i].phase == RQ_PENDING && now - g->req[i].start_ns > GATE_EXPIRY_NS))
                r = &g->req[i];
    if (!r) return NULL;
    memset(r, 0, sizeof *r);
    snprintf(r->id, sizeof r->id, "%s", id);
    return r;
}

static int append(gate_t *g, const char *buf, size_t len) {
    while (len) {
        ssize_t w = write(g->log_fd, buf, len);
        if (w < 0) { if (errno == EINTR) continue; return -1; }
        buf += w; len -= (size_t)w;
    }
    return fsync(g->log_fd);
}

static void replay(gate_t *g, char *text) {
    char *line = text, *nl;
    while ((nl = strchr(line, '\n'))) { /* a torn last line (no newline) is ignored */
        *nl = 0;
        char id[AG_ID_LEN + 1], reason[32];
        int allow, action;
        unsigned long long start, deadline;
        req_t *r;
        if (sscanf(line, "D %36s %d %d %31s start=%llu %*s %*s deadline=%llu", id, &allow,
                   &action, reason, &start, &deadline) == 6) {
            if (!find(g, id) && (r = alloc(g, id, 0))) {
                r->phase = RQ_DECIDED;
                r->allow = allow;
                r->action = action;
                r->start_ns = start;
                r->deadline_ns = deadline;
                snprintf(r->reason, sizeof r->reason, "%s", reason);
            }
        } else if ((line[0] == 'C' || line[0] == 'X') && sscanf(line + 1, " %36s", id) == 1 &&
                   (r = find(g, id))) {
            r->done = 1;
        }
        line = nl + 1;
    }
}

int gate_open(gate_t *g, const char *log_path, const limits_t *L, gate_io_t io) {
    memset(g, 0, sizeof *g);
    g->limits = *L;
    g->io = io;
    g->log_fd = open(log_path, O_RDWR | O_CREAT | O_APPEND, 0640);
    if (g->log_fd < 0) return -1;
    off_t size = lseek(g->log_fd, 0, SEEK_END);
    if (size > 0) {
        char *text = malloc((size_t)size + 1);
        if (!text) return -1;
        if (pread(g->log_fd, text, (size_t)size, 0) != size) { free(text); return -1; }
        text[size] = 0;
        replay(g, text);
        /* end a torn last line so the next record starts on its own line */
        if (text[size - 1] != '\n' && append(g, "\n", 1) != 0) { free(text); return -1; }
        free(text);
    }
    return 0;
}

const req_t *gate_on_start(gate_t *g, const char *id, uint64_t arrival_ns) {
    req_t *r = find(g, id);
    if (r) return r; /* duplicate, or START after its TRANSCRIPT: ignored */
    if (!(r = alloc(g, id, arrival_ns))) return NULL;
    r->phase = RQ_PENDING;
    r->start_ns = arrival_ns;
    return r;
}

/* Logs the decision durably, then marks it final. d.reason == D_NREASONS: declined before decide() ran. */
static const req_t *finish(gate_t *g, req_t *r, const char *why, decision_t d, const reading_t *rs,
                           uint64_t t0, uint64_t td) {
    r->allow = d.reason == D_ALLOW;
    if (!r->allow) r->action = AG_ACT_NONE;
    r->deadline_ns = r->allow ? td + GATE_ACTION_NS : 0;
    snprintf(r->reason, sizeof r->reason, "%s", why);

    char buf[256 + ATTN_RING * 64];
    int len = snprintf(buf, sizeof buf, "D %s %d %d %s start=%llu t0=%llu td=%llu deadline=%llu cited=",
                       r->id, r->allow, r->action, r->reason, (unsigned long long)r->start_ns,
                       (unsigned long long)t0, (unsigned long long)td,
                       (unsigned long long)r->deadline_ns);
    if (d.reason != D_NREASONS)
        for (size_t i = d.first; i < d.first + d.n; i++)
            len += snprintf(buf + len, sizeof buf - (size_t)len, "%s%llu:%llu:%u",
                            i == d.first ? "" : ",", (unsigned long long)rs[i].obs_id,
                            (unsigned long long)rs[i].capture_ns, rs[i].state);
    buf[len++] = '\n';
    if (append(g, buf, (size_t)len) != 0) {
        /* Not durable, so never act on it. The in-memory decline stays final for this run. */
        r->allow = 0;
        r->action = AG_ACT_NONE;
        snprintf(r->reason, sizeof r->reason, "log-failed");
    }
    r->phase = RQ_DECIDED;
    return r;
}

static uint64_t onset_t0(const gate_t *g, const req_t *r) {
    return r->start_ns > g->limits.onset_ns ? r->start_ns - g->limits.onset_ns : 0;
}

const req_t *gate_on_transcript(gate_t *g, const char *id, const char *text, uint64_t arrival_ns,
                                int *decided_now) {
    *decided_now = 0;
    req_t *r = find(g, id);
    if (r && (r->phase == RQ_DECIDED || r->phase == RQ_WAITING)) return r;
    if (!r && !(r = alloc(g, id, arrival_ns))) return NULL;

    reading_t rs[ATTN_RING];
    size_t n = 0;
    decision_t d = { D_NREASONS, 0, 0 };
    const char *why = NULL;
    uint64_t td = g->io.now(g->io.ctx);
    uint64_t t0 = onset_t0(g, r);

    if (r->phase != RQ_PENDING) why = "no-start";
    else if (arrival_ns - r->start_ns > GATE_EXPIRY_NS) why = "expired";
    else if ((r->action = ag_command(text)) == AG_ACT_NONE) why = "not-a-command";
    else if (ag_reduces_risk(r->action)) { /* declining "slower" would be the unsafe side: no check */
        d.reason = D_ALLOW;
        why = "reduces-risk";
    }
    else if (g->wait) {
        r->phase = RQ_WAITING;
        r->tr_ns = arrival_ns;
        return r;
    }
    else if (g->io.fetch(g->io.ctx, rs, ATTN_RING, &n) != 0) why = "attention-unavailable";
    else {
        d = decide(rs, n, t0, td, &g->limits);
        why = reason_name(d.reason);
    }
    *decided_now = 1;
    return finish(g, r, why, d, rs, t0, td);
}

const req_t *gate_poll(gate_t *g) {
    for (size_t i = 0; i < g->nreq; i++) {
        req_t *r = &g->req[i];
        if (r->phase != RQ_WAITING) continue;
        uint64_t now = g->io.now(g->io.ctx), t0 = onset_t0(g, r);
        int timed_out = now - r->tr_ns > g->limits.fresh_ns;
        reading_t rs[ATTN_RING];
        size_t n = 0;
        decision_t d = { D_NREASONS, 0, 0 };
        if (g->io.fetch(g->io.ctx, rs, ATTN_RING, &n) != 0) {
            if (timed_out) return finish(g, r, "attention-unavailable", d, rs, t0, now);
            continue;
        }
        int seen = 0;
        for (size_t k = n; k-- > 0 && !seen;)
            seen = rs[k].capture_ns >= r->tr_ns && rs[k].capture_ns <= now && rs[k].accept_ns <= now;
        /* past F with nothing new, decide() declines: the newest reading predates tr_ns by more than F */
        if (!seen && !timed_out) continue;
        d = decide(rs, n, t0, now, &g->limits);
        return finish(g, r, reason_name(d.reason), d, rs, t0, now);
    }
    return NULL;
}

static int log_end(gate_t *g, req_t *r, char kind) {
    char buf[AG_ID_LEN + 4];
    int len = snprintf(buf, sizeof buf, "%c %s\n", kind, r->id);
    if (append(g, buf, (size_t)len) != 0) return -1; /* stays not done: retried, player dedups */
    r->done = 1;
    return 0;
}

int gate_confirm(gate_t *g, req_t *r, int act_result) {
    return log_end(g, r, act_result == AG_EXPIRED ? 'X' : 'C');
}

int gate_close_expired(gate_t *g) {
    /* One second of grace past the deadline, so a late player answer gets logged as what it is. */
    uint64_t now = g->io.now(g->io.ctx);
    int closed = 0;
    for (size_t i = 0; i < g->nreq; i++) {
        req_t *r = &g->req[i];
        if (r->phase == RQ_DECIDED && r->allow && !r->done && now > r->deadline_ns + 1000000000ull)
            closed += log_end(g, r, 'X') == 0;
    }
    return closed;
}
