/* Mac unit tests for decide() and the Gatekeeper core. Run: make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../src/attn.h"
#include "../src/decide.h"
#include "../src/gate.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define S(x) ((uint64_t)((x) * 1e9 + 0.5))
static const limits_t L = { S(2.0), S(2.5), S(0.3) }; /* placeholders until limits.lock */
enum { F_ = ATTN_FORWARD, A_ = ATTN_AWAY, C_ = ATTN_CLOSED, U_ = ATTN_UNKNOWN };

/* readings every `dt` s from `from` s, all accepted 0.1 s after capture, state FORWARD */
static size_t series(reading_t *rs, double from, double to, double dt) {
    size_t n = 0;
    for (double t = from; t <= to + 1e-9; t += dt, n++)
        rs[n] = (reading_t){ n + 1, S(t), S(t + 0.1), F_ };
    return n;
}

static reason_t run(const reading_t *rs, size_t n, double t0, double td) {
    return decide(rs, n, S(t0), S(td), &L).reason;
}

static void test_decide(void) {
    reading_t rs[ATTN_RING];
    size_t n;

    /* must-allow: 3 s and 8 s windows, all FORWARD at normal spacing (0.6 and 0.8 s) */
    n = series(rs, 100.0, 104.0, 0.6);
    CHECK(run(rs, n, 101.0, 104.0) == D_ALLOW);
    n = series(rs, 100.0, 110.0, 0.8);
    CHECK(run(rs, n, 101.0, 109.0) == D_ALLOW);

    /* cited = anchor + readings in (t0, td] available at td */
    n = series(rs, 100.0, 104.0, 0.6); /* 100.0 100.6 101.2 ... 103.6 */
    decision_t d = decide(rs, n, S(101.0), S(104.0), &L);
    CHECK(d.first == 1 && rs[d.first].capture_ns == S(100.6) && d.first + d.n == n);

    /* 1. no reading at or before t0 */
    n = series(rs, 101.5, 104.0, 0.6);
    CHECK(run(rs, n, 101.0, 104.0) == D_NO_ANCHOR);

    /* 1. an AWAY reading just before t0 with an older FORWARD before it */
    n = series(rs, 100.0, 104.0, 0.6);
    rs[1].state = A_; /* 100.6, the anchor for t0 = 101.0 */
    CHECK(run(rs, n, 101.0, 104.0) == D_ANCHOR_AWAY);

    /* 1. anchor older than F at t0 (and nothing since then until inside the window) */
    rs[0] = (reading_t){ 1, S(98.0), S(98.1), F_ };
    rs[1] = (reading_t){ 2, S(101.5), S(101.6), F_ };
    rs[2] = (reading_t){ 3, S(102.1), S(102.2), F_ };
    CHECK(run(rs, 3, 100.5, 102.5) == D_ANCHOR_STALE);

    /* 2. AWAY, UNKNOWN inside the window */
    n = series(rs, 100.0, 104.0, 0.6);
    rs[3].state = A_;
    CHECK(run(rs, n, 101.0, 104.0) == D_AWAY);
    rs[3].state = U_;
    CHECK(run(rs, n, 101.0, 104.0) == D_UNKNOWN);

    /* 2. isolated CLOSED between two FORWARD is a blink; two in a row decline; newest CLOSED declines */
    rs[3].state = C_;
    CHECK(run(rs, n, 101.0, 104.0) == D_ALLOW);
    rs[4].state = C_;
    CHECK(run(rs, n, 101.0, 104.0) == D_CLOSED);
    n = series(rs, 100.0, 104.0, 0.6);
    rs[n - 1].state = C_;
    CHECK(run(rs, n, 101.0, 104.0) == D_CLOSED);

    /* 3. gap over G between two readings inside the window (newest still fresh) */
    rs[0] = (reading_t){ 1, S(100.0), S(100.1), F_ };
    rs[1] = (reading_t){ 2, S(100.6), S(100.7), F_ };
    rs[2] = (reading_t){ 3, S(103.2), S(103.3), F_ }; /* 2.6 s after the previous one */
    rs[3] = (reading_t){ 4, S(103.8), S(103.9), F_ };
    CHECK(run(rs, 4, 101.0, 104.0) == D_GAP);
    rs[2].capture_ns = S(103.0); /* 2.4 s: within G */
    CHECK(run(rs, 4, 101.0, 104.0) == D_ALLOW);

    /* 4. newest reading older than F at td (Watcher died or camera froze) */
    n = series(rs, 100.0, 102.0, 0.6); /* last capture 101.8 */
    CHECK(run(rs, n, 101.0, 104.0) == D_STALE);
    CHECK(run(rs, n, 101.0, 103.7) == D_ALLOW); /* 1.9 s old: fresh */

    /* only readings available at td count: an AWAY accepted after td is not seen */
    n = series(rs, 100.0, 104.0, 0.6);
    rs[n - 1].state = A_;
    rs[n - 1].accept_ns = S(104.5);
    d = decide(rs, n, S(101.0), S(104.0), &L);
    CHECK(d.reason == D_ALLOW && d.first + d.n == n - 1);
}

/* fake clock and fake attention resmgr for the Gatekeeper core */
typedef struct { uint64_t now; reading_t rs[ATTN_RING]; size_t n; int down; } fake_t;
static uint64_t f_now(void *c) { return ((fake_t *)c)->now; }
static int f_fetch(void *c, reading_t *rs, size_t max, size_t *n) {
    fake_t *f = c;
    if (f->down) return -1;
    *n = f->n < max ? f->n : max;
    memcpy(rs, f->rs, *n * sizeof *rs);
    return 0;
}

static int count_lines(const char *path, char kind) {
    FILE *fp = fopen(path, "r");
    char line[8192];
    int c = 0;
    while (fp && fgets(line, sizeof line, fp)) c += line[0] == kind;
    if (fp) fclose(fp);
    return c;
}

#define ID(k) "00000000-0000-4000-8000-00000000000" #k

static void test_gate(void) {
    char path[] = "/tmp/ag_test_XXXXXX";
    int tfd = mkstemp(path);
    CHECK(tfd >= 0);
    close(tfd);
    fake_t f = { .now = S(110.0) };
    f.n = series(f.rs, 100.0, 110.0, 0.6);
    gate_io_t io = { f_now, f_fetch, &f };
    gate_t *g = malloc(sizeof *g);
    CHECK(gate_open(g, path, &L, io) == 0);

    CHECK(ag_valid_id(ID(1)) && !ag_valid_id("not-a-uuid") && !ag_valid_id(ID(1) "0"));
    CHECK(ag_command("  Next ") == AG_ACT_SKIP && ag_command("louder") == AG_ACT_VOL_UP &&
          ag_command("quieter") == AG_ACT_VOL_DOWN && ag_command("play jazz") == AG_ACT_NONE);

    int now;
    /* allowed request */
    gate_on_start(g, ID(1), S(107.0));
    const req_t *r = gate_on_transcript(g, ID(1), "next", S(109.0), &now);
    CHECK(now && r->allow && r->action == AG_ACT_SKIP && r->deadline_ns == S(112.0) && !strcmp(r->reason, "allow"));

    /* duplicates: START and TRANSCRIPT again change nothing and are not re-logged */
    gate_on_start(g, ID(1), S(109.5));
    r = gate_on_transcript(g, ID(1), "next", S(109.5), &now);
    CHECK(!now && r->allow);

    /* TRANSCRIPT with no START declines; a START arriving afterwards is ignored */
    r = gate_on_transcript(g, ID(2), "next", S(109.0), &now);
    CHECK(now && !r->allow && !strcmp(r->reason, "no-start"));
    r = gate_on_start(g, ID(2), S(109.1));
    CHECK(r->phase == RQ_DECIDED && !r->allow);

    /* expired: TRANSCRIPT more than 8 s after START */
    gate_on_start(g, ID(3), S(100.0));
    r = gate_on_transcript(g, ID(3), "next", S(108.5), &now);
    CHECK(now && !r->allow && !strcmp(r->reason, "expired"));

    /* not a command */
    gate_on_start(g, ID(4), S(108.0));
    r = gate_on_transcript(g, ID(4), "play jazz", S(109.0), &now);
    CHECK(now && !r->allow && r->action == AG_ACT_NONE && !strcmp(r->reason, "not-a-command"));

    /* attention resmgr unreachable */
    f.down = 1;
    gate_on_start(g, ID(5), S(108.0));
    r = gate_on_transcript(g, ID(5), "louder", S(109.0), &now);
    CHECK(now && !r->allow && !strcmp(r->reason, "attention-unavailable"));
    f.down = 0;

    /* a gate decline is logged with its reason */
    f.rs[f.n - 2].state = A_;
    gate_on_start(g, ID(6), S(108.0));
    r = gate_on_transcript(g, ID(6), "quieter", S(109.0), &now);
    CHECK(now && !r->allow && !strcmp(r->reason, "away"));
    f.rs[f.n - 2].state = F_;

    /* a second ALLOW, then the player confirms only the first */
    gate_on_start(g, ID(7), S(108.0));
    const req_t *r7 = gate_on_transcript(g, ID(7), "louder", S(109.0), &now);
    CHECK(r7->allow);
    CHECK(gate_confirm(g, (req_t *)gate_on_start(g, ID(1), 0), AG_ACKED) == 0);
    CHECK(count_lines(path, 'D') == 7 && count_lines(path, 'C') == 1);

    /* restart: replay the log; same IDs get their stored decision and are never re-decided */
    gate_t *g2 = malloc(sizeof *g2);
    CHECK(gate_open(g2, path, &L, io) == 0);
    r = gate_on_transcript(g2, ID(1), "next", S(110.0), &now);
    CHECK(!now && r->allow && r->done);
    r = gate_on_transcript(g2, ID(7), "louder", S(110.0), &now);
    CHECK(!now && r->allow && !r->done && r->deadline_ns == S(112.0)); /* still to be re-sent */
    r = gate_on_transcript(g2, ID(6), "quieter", S(110.0), &now);
    CHECK(!now && !r->allow && !strcmp(r->reason, "away"));
    r = gate_on_start(g2, ID(2), S(110.0));
    CHECK(r->phase == RQ_DECIDED && !r->allow);
    CHECK(count_lines(path, 'D') == 7);

    /* an unconfirmed ALLOW past its deadline + 1 s grace closes as X, once */
    f.now = S(113.5);
    CHECK(gate_close_expired(g2) == 1 && gate_close_expired(g2) == 0);
    CHECK(count_lines(path, 'X') == 1);

    /* a torn last line (crash mid-append) is ignored on replay */
    FILE *fp = fopen(path, "a");
    fputs("D " ID(8) " 1 1 allow start=1 t0=1 td=1 deadl", fp);
    fclose(fp);
    gate_t *g3 = malloc(sizeof *g3);
    CHECK(gate_open(g3, path, &L, io) == 0);
    gate_on_start(g3, ID(9), S(113.0));
    gate_on_transcript(g3, ID(9), "next", S(113.4), &now);
    CHECK(count_lines(path, 'D') == 9); /* the torn line was ended: the new D starts its own line */
    r = gate_on_transcript(g3, ID(8), "next", S(113.5), &now);
    CHECK(now && !strcmp(r->reason, "no-start"));

    free(g); free(g2); free(g3);
    unlink(path);
}

/* wait mode: the decision waits for a reading captured at or after the TRANSCRIPT */
static void test_wait(void) {
    char path[] = "/tmp/ag_wait_XXXXXX";
    int tfd = mkstemp(path);
    CHECK(tfd >= 0);
    close(tfd);
    fake_t f = { .now = S(109.0) };
    f.n = series(f.rs, 100.0, 109.6, 0.6); /* captures ... 108.4 109.0 109.6, each accepted 0.1 s later */
    gate_io_t io = { f_now, f_fetch, &f };
    gate_t *g = malloc(sizeof *g);
    CHECK(gate_open(g, path, &L, io) == 0);
    g->wait = 1;
    int now;

    /* allowed once the 109.0 capture is accepted (109.1), not before */
    gate_on_start(g, ID(1), S(107.0));
    const req_t *r = gate_on_transcript(g, ID(1), "next", S(109.0), &now);
    CHECK(!now && r->phase == RQ_WAITING);
    CHECK(gate_poll(g) == NULL);
    r = gate_on_transcript(g, ID(1), "next", S(109.05), &now); /* resent while waiting: no change */
    CHECK(!now && r->phase == RQ_WAITING);
    f.now = S(109.2);
    r = gate_poll(g);
    CHECK(r && r->allow && r->deadline_ns == S(111.2) && gate_poll(g) == NULL);

    /* a glance captured after the TRANSCRIPT declines; deciding at the TRANSCRIPT would have allowed it */
    f.rs[f.n - 1].state = A_; /* captured 109.6, accepted 109.7 */
    f.now = S(109.3);
    gate_on_start(g, ID(2), S(108.0));
    r = gate_on_transcript(g, ID(2), "louder", S(109.3), &now);
    CHECK(!now && gate_poll(g) == NULL);
    f.now = S(109.8);
    r = gate_poll(g);
    CHECK(r && !r->allow && !strcmp(r->reason, "away"));
    CHECK(decide(f.rs, f.n, S(108.0) - L.onset_ns, S(109.3), &L).reason == D_ALLOW);
    f.rs[f.n - 1].state = F_;

    /* no reading after the TRANSCRIPT (Watcher dead): waits F, then declines stale */
    gate_on_start(g, ID(3), S(109.5));
    f.now = S(110.0);
    r = gate_on_transcript(g, ID(3), "next", S(110.0), &now);
    f.now = S(111.9);
    CHECK(gate_poll(g) == NULL);
    f.now = S(112.1);
    r = gate_poll(g);
    CHECK(r && !r->allow && !strcmp(r->reason, "stale"));

    /* resmgr unreachable while waiting: declines once F has passed */
    f.down = 1;
    gate_on_start(g, ID(4), S(112.0));
    r = gate_on_transcript(g, ID(4), "next", S(112.2), &now);
    f.now = S(113.0);
    CHECK(gate_poll(g) == NULL);
    f.now = S(114.3);
    r = gate_poll(g);
    CHECK(r && !r->allow && !strcmp(r->reason, "attention-unavailable"));
    f.down = 0;

    /* rejected before waiting: not a command decides at once */
    gate_on_start(g, ID(5), S(114.0));
    r = gate_on_transcript(g, ID(5), "play jazz", S(114.3), &now);
    CHECK(now && !strcmp(r->reason, "not-a-command"));
    CHECK(count_lines(path, 'D') == 5);

    free(g);
    unlink(path);
}

/* "go" commands: "resume" and "faster" are gated like any command; "slower" and "cancel" only reduce risk,
 * so they are never gated: allowed at once, even while looking away or with the attention resmgr down. */
static void test_go(void) {
    char path[] = "/tmp/ag_go_XXXXXX";
    int tfd = mkstemp(path);
    CHECK(tfd >= 0);
    close(tfd);
    fake_t f = { .now = S(109.0) };
    f.n = series(f.rs, 100.0, 109.6, 0.6);
    for (size_t i = 0; i < f.n; i++) f.rs[i].state = A_; /* the driver is looking away throughout */
    gate_io_t io = { f_now, f_fetch, &f };
    gate_t *g = malloc(sizeof *g);
    CHECK(gate_open(g, path, &L, io) == 0);
    g->wait = 1;
    int now;

    CHECK(ag_command("Resume") == AG_ACT_RESUME && ag_command("faster") == AG_ACT_FASTER &&
          ag_command(" slower ") == AG_ACT_SLOWER && ag_command("cancel") == AG_ACT_CANCEL);
    CHECK(ag_reduces_risk(AG_ACT_SLOWER) && ag_reduces_risk(AG_ACT_CANCEL) && !ag_reduces_risk(AG_ACT_RESUME) &&
          !ag_reduces_risk(AG_ACT_FASTER) && !ag_reduces_risk(AG_ACT_SKIP) && !ag_reduces_risk(AG_ACT_NONE));

    gate_on_start(g, ID(1), S(107.0));
    const req_t *r = gate_on_transcript(g, ID(1), "slower", S(109.0), &now);
    CHECK(now && r->allow && r->action == AG_ACT_SLOWER && !strcmp(r->reason, "reduces-risk"));

    f.down = 1; /* attention resmgr unreachable: "cancel" still goes through */
    gate_on_start(g, ID(2), S(107.0));
    r = gate_on_transcript(g, ID(2), "cancel", S(109.0), &now);
    CHECK(now && r->allow && r->action == AG_ACT_CANCEL && !strcmp(r->reason, "reduces-risk"));
    f.down = 0;

    gate_on_start(g, ID(3), S(107.0));
    r = gate_on_transcript(g, ID(3), "faster", S(109.0), &now);
    CHECK(!now && r->phase == RQ_WAITING);
    gate_on_start(g, ID(4), S(107.0));
    gate_on_transcript(g, ID(4), "resume", S(109.0), &now);
    f.now = S(109.2);
    const req_t *a = gate_poll(g), *b = gate_poll(g);
    CHECK(a && b && !a->allow && !b->allow && a->action == AG_ACT_NONE && gate_poll(g) == NULL);

    /* expired and no-start checks still come first, even for a risk-reducing word */
    gate_on_start(g, ID(5), S(100.0));
    r = gate_on_transcript(g, ID(5), "slower", S(108.5), &now);
    CHECK(now && !r->allow && !strcmp(r->reason, "expired"));
    r = gate_on_transcript(g, ID(6), "cancel", S(109.0), &now);
    CHECK(now && !r->allow && !strcmp(r->reason, "no-start"));
    CHECK(count_lines(path, 'D') == 6);

    free(g);
    unlink(path);
}

int main(void) {
    test_decide();
    test_gate();
    test_wait();
    test_go();
    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
