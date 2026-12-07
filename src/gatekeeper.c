/* Gatekeeper: receives START/TRANSCRIPT from the Bridge, decides with decide() on the readings
 * the attention resmgr holds at decision time, logs each decision durably before it is used, and
 * sends ALLOWs to the player until the player answers (retry every 200 ms).
 * Usage: gatekeeper <decision_log> [F_s G_s onset_s [wait]]   (the values in limits.lock)
 * wait=1: a command's decision waits for a reading captured after its TRANSCRIPT (gate_poll); the Mac
 * resends the TRANSCRIPT until it gets the decision, since the Bridge only answers a message it carries. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>
#include "attn.h"
#include "gate.h"

#define RESMGR_TIMEOUT_NS 500000000ull /* measured: ETIMEDOUT in ~501 ms on a hung resmgr */
#define PLAYER_TIMEOUT_NS 200000000ull
#define POLL_NS            50000000ull /* wait mode: how often waiting requests are checked */

static int attn_fd = -1;

static uint64_t io_now(void *ctx) { (void)ctx; return attn_now_ns(); }

static int io_fetch(void *ctx, reading_t *rs, size_t max, size_t *n) {
    (void)ctx;
    static struct attn_ring ring;
    if (attn_fd < 0 && (attn_fd = open(ATTN_PATH, O_RDONLY)) < 0) return -1;
    io_read_t m;
    memset(&m, 0, sizeof m);
    m.i.type = _IO_READ;
    m.i.combine_len = sizeof m.i;
    m.i.nbytes = sizeof ring;
    m.i.xtype = _IO_XTYPE_NONE;
    uint64_t to = RESMGR_TIMEOUT_NS;
    TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &to, NULL);
    if (MsgSend(attn_fd, &m.i, sizeof m.i, &ring, sizeof ring) == -1) {
        if (errno != ETIMEDOUT) { close(attn_fd); attn_fd = -1; }
        return -1;
    }
    if (ring.magic != ATTN_MAGIC || ring.count > ATTN_RING) return -1;
    *n = ring.count < max ? ring.count : max;
    for (size_t i = 0; i < *n; i++)
        rs[i] = (reading_t){ ring.r[i].rec.obs_id, ring.r[i].rec.capture_ns, ring.r[i].accept_ns,
                             ring.r[i].rec.state };
    return 0;
}

static int player_coid = -1;

/* One attempt to hand an ALLOW to the player. */
static void try_act(gate_t *g, req_t *r) {
    r->last_try_ns = attn_now_ns();
    if (player_coid == -1 && (player_coid = name_open(AG_PLAYER_NAME, 0)) == -1) return;
    struct ag_act_msg m = { AG_MSG_ACT, (uint16_t)r->action, {0}, r->deadline_ns };
    snprintf(m.id, sizeof m.id, "%s", r->id);
    struct ag_act_reply rep;
    uint64_t to = PLAYER_TIMEOUT_NS;
    TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &to, NULL);
    if (MsgSend(player_coid, &m, sizeof m, &rep, sizeof rep) == -1) {
        int e = errno;
        printf("RETRY %s: %s\n", r->id, strerror(e));
        if (e != ETIMEDOUT) { name_close(player_coid); player_coid = -1; }
        return;
    }
    if (gate_confirm(g, r, rep.result) == 0)
        printf("%s %s\n", rep.result == AG_EXPIRED ? "EXPIRED" : "CONFIRMED", r->id);
}

static void act_pending(gate_t *g) {
    uint64_t now = attn_now_ns();
    for (size_t i = 0; i < g->nreq; i++) {
        req_t *r = &g->req[i];
        if (r->phase == RQ_DECIDED && r->allow && !r->done && now - r->last_try_ns >= GATE_RETRY_NS)
            try_act(g, r);
    }
    if (gate_close_expired(g)) printf("CLOSED unconfirmed ALLOWs past their deadline\n");
}

int main(int argc, char **argv) {
    if (argc != 2 && argc != 5 && argc != 6) {
        fprintf(stderr, "usage: %s <decision_log> [F_s G_s onset_s [wait]]\n", argv[0]);
        return 2;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    limits_t L = { 2000000000ull, 2500000000ull, 300000000ull };
    if (argc >= 5)
        L = (limits_t){ (uint64_t)(atof(argv[2]) * 1e9), (uint64_t)(atof(argv[3]) * 1e9),
                        (uint64_t)(atof(argv[4]) * 1e9) };
    int wait = argc == 6 && atoi(argv[5]) == 1;
    if (L.fresh_ns >= L.gap_ns) { fprintf(stderr, "limits must satisfy F < G\n"); return 2; }

    static gate_t g;
    if (gate_open(&g, argv[1], &L, (gate_io_t){ io_now, io_fetch, NULL }) != 0) {
        perror(argv[1]);
        return 1;
    }
    g.wait = wait;
    int chid = ChannelCreate(_NTO_CHF_DISCONNECT);
    dispatch_t *dpp = chid == -1 ? NULL : dispatch_create_channel(chid, 0);
    name_attach_t *att = dpp ? name_attach(dpp, AG_GATE_NAME, 0) : NULL;
    if (!att) { perror("name_attach"); return 1; }
    printf("READY %s pid=%d chid=%d attach_chid=%d F=%.2f G=%.2f onset=%.2f wait=%d replayed=%zu\n",
           AG_GATE_NAME, getpid(), chid, att->chid, L.fresh_ns / 1e9, L.gap_ns / 1e9,
           L.onset_ns / 1e9, g.wait, g.nreq);

    union { struct _pulse pulse; uint16_t type; struct ag_req_msg req; } msg;
    for (;;) {
        for (const req_t *d; (d = gate_poll(&g));)
            printf("DECISION %s %s %s\n", d->id, d->allow ? "ALLOW" : "DECLINE", d->reason);
        act_pending(&g); /* also re-sends unconfirmed ALLOWs replayed from the log at start */
        uint64_t to = g.wait ? POLL_NS : GATE_RETRY_NS;
        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE, NULL, &to, NULL);
        int rcvid = MsgReceive(att->chid, &msg, sizeof msg, NULL);
        if (rcvid == -1) { if (errno != ETIMEDOUT) perror("MsgReceive"); continue; }
        if (rcvid == 0) {
            if (msg.pulse.code == _PULSE_CODE_DISCONNECT) ConnectDetach(msg.pulse.scoid);
            continue;
        }
        if (msg.type == _IO_CONNECT) { MsgReply(rcvid, EOK, NULL, 0); continue; } /* name_open() */
        if (msg.type != AG_MSG_START && msg.type != AG_MSG_TRANSCRIPT) { MsgError(rcvid, ENOSYS); continue; }

        struct ag_req_msg *q = &msg.req;
        q->id[AG_ID_LEN] = 0;
        q->text[AG_TEXT_LEN] = 0;
        if (!ag_valid_id(q->id)) { MsgError(rcvid, EINVAL); continue; }
        int now = 0;
        const req_t *r = q->type == AG_MSG_START ? gate_on_start(&g, q->id, q->arrival_ns)
                                                 : gate_on_transcript(&g, q->id, q->text, q->arrival_ns, &now);
        struct ag_req_reply rep = { 0, 0, "" };
        if (r && r->phase == RQ_DECIDED) {
            rep.has_decision = 1;
            rep.allow = r->allow;
            snprintf(rep.reason, sizeof rep.reason, "%s", r->reason);
        }
        if (now) printf("DECISION %s %s %s\n", r->id, r->allow ? "ALLOW" : "DECLINE", r->reason);
        MsgReply(rcvid, EOK, &rep, sizeof rep); /* the decision is already durable */
    }
}
