/* Attention resmgr: owns /dev/attention. Validates each reading the Watcher writes, keeps the last
 * ATTN_RING accepted readings with their accept times, and appends each one to the readings log
 * (the Checker's input). A read of sizeof(struct attn_ring) returns the ring, oldest first; a read
 * of sizeof(struct attn_reply) returns the latest reading (the day-1 client).
 * Usage: attn_resmgr <writer_uid> <readings_log>   (run as root so it can attach the path)
 * Its channel has no _NTO_CHF_UNBLOCK, so a reader's TimerTimeout holds even if this server hangs
 * (probe/day1/RESULTS.md). */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/neutrino.h>
#include "attn.h"

static resmgr_connect_funcs_t cfuncs;
static resmgr_io_funcs_t iofuncs;
static iofunc_attr_t attr;
static struct attn_ring ring = { .magic = ATTN_MAGIC };
static unsigned head; /* index of the oldest entry */
static struct attn_reply latest;
static int have_latest;
static FILE *rlog;
static uid_t writer_uid;

/* Only the Watcher's uid may open for writing, root included; mode bits are not relied on. */
static int on_open(resmgr_context_t *ctp, io_open_t *msg, RESMGR_HANDLE_T *handle, void *extra) {
    struct _client_info info;
    int st = iofunc_client_info(ctp, msg->connect.ioflag, &info);
    if (st != EOK) return st;
    if ((msg->connect.ioflag & _IO_FLAG_WR) && info.cred.euid != writer_uid) {
        printf("REJECT open-for-write pid=%d euid=%d\n", info.pid, (int)info.cred.euid);
        return EACCES;
    }
    return iofunc_open_default(ctp, msg, handle, extra);
}

static int on_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb) {
    int st = iofunc_write_verify(ctp, msg, ocb, NULL);
    if (st != EOK) return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    size_t n = _IO_WRITE_GET_NBYTES(msg);
    if (n != sizeof(struct attn_rec)) return EINVAL;

    struct attn_rec r;
    if (resmgr_msgget(ctp, &r, sizeof r, sizeof msg->i) != (ssize_t)sizeof r) return EIO;

    uint64_t now = attn_now_ns();
    const char *why = NULL;
    if (r.magic != ATTN_MAGIC || r.state > ATTN_UNKNOWN) why = "malformed";
    else if (have_latest && r.obs_id <= latest.rec.obs_id) why = "obs_id not increasing";
    else if (have_latest && r.capture_ns <= latest.rec.capture_ns) why = "capture time not increasing";
    else if (r.capture_ns > now) why = "capture time in the future";
    if (why) {
        printf("REJECT obs=%llu: %s\n", (unsigned long long)r.obs_id, why);
        return EINVAL;
    }

    latest.rec = r;
    latest.accept_ns = now;
    have_latest = 1;
    if (ring.count < ATTN_RING) ring.r[ring.count++] = latest;
    else { ring.r[head] = latest; head = (head + 1) % ATTN_RING; }
    fprintf(rlog, "R obs=%llu seq=%llu capture_ns=%llu accept_ns=%llu state=%u conf=%u\n",
            (unsigned long long)r.obs_id, (unsigned long long)r.seq, (unsigned long long)r.capture_ns,
            (unsigned long long)now, r.state, r.confidence);
    fflush(rlog);
    _IO_SET_WRITE_NBYTES(ctp, n);
    return _RESMGR_NPARTS(0);
}

static int on_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb) {
    int st = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (st != EOK) return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    size_t want = _IO_READ_GET_NBYTES(msg);
    /* Offsets are ignored on purpose: every read is a fresh snapshot. */
    if (want >= sizeof ring) {
        static struct attn_ring out;
        out.magic = ATTN_MAGIC;
        out.count = ring.count;
        for (unsigned i = 0; i < ring.count; i++) out.r[i] = ring.r[(head + i) % ATTN_RING];
        MsgReply(ctp->rcvid, sizeof out, &out, sizeof out);
        return _RESMGR_NOREPLY;
    }
    if (!have_latest) return ENODATA;
    if (want < sizeof latest) return EINVAL;
    MsgReply(ctp->rcvid, sizeof latest, &latest, sizeof latest);
    return _RESMGR_NOREPLY;
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: %s <writer_uid> <readings_log>\n", argv[0]);
        return 2;
    }
    writer_uid = (uid_t)atoi(argv[1]);
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (!(rlog = fopen(argv[2], "a"))) { perror(argv[2]); return 1; }

    /* dispatch_create() would set _NTO_CHF_UNBLOCK: a client's timeout would only send us an
     * unblock pulse, and a hung server would keep the client reply-blocked. */
    dispatch_t *dpp = dispatch_create_channel(ChannelCreate(_NTO_CHF_DISCONNECT), 0);
    if (!dpp) { perror("dispatch_create"); return 1; }

    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cfuncs, _RESMGR_IO_NFUNCS, &iofuncs);
    cfuncs.open = on_open;
    iofuncs.read = on_read;
    iofuncs.write = on_write;
    iofunc_attr_init(&attr, S_IFNAM | 0666, NULL, NULL);

    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 1;
    rattr.msg_max_size = 2048;
    if (resmgr_attach(dpp, &rattr, ATTN_PATH, _FTYPE_ANY, 0, &cfuncs, &iofuncs, &attr) == -1) {
        perror("resmgr_attach");
        return 1;
    }
    printf("READY %s writer_uid=%d pid=%d\n", ATTN_PATH, (int)writer_uid, getpid());

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    for (;;) {
        if ((ctp = dispatch_block(ctp)) == NULL) { perror("dispatch_block"); return 1; }
        dispatch_handler(ctp);
    }
}
