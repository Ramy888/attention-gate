/* Day-1 probe: resource manager for /dev/attention.
 * Keeps the latest valid reading; logs every accepted reading to stdout.
 * Usage: attn_resmgr <writer_uid>   (run as root so it can attach the path)
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/neutrino.h>
#include "attn.h"

static resmgr_connect_funcs_t cfuncs;
static resmgr_io_funcs_t iofuncs;
static iofunc_attr_t attr;
static struct attn_reply latest;
static int have_latest;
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
    else if (have_latest && r.capture_ns < latest.rec.capture_ns) why = "capture time went backwards";
    else if (r.capture_ns > now) why = "capture time in the future";
    if (why) {
        printf("REJECT obs=%llu: %s\n", (unsigned long long)r.obs_id, why);
        return EINVAL;
    }

    latest.rec = r;
    latest.accept_ns = now;
    have_latest = 1;
    printf("ACCEPT accept_ns=%llu obs=%llu seq=%llu capture_ns=%llu state=%u\n",
           (unsigned long long)now, (unsigned long long)r.obs_id, (unsigned long long)r.seq,
           (unsigned long long)r.capture_ns, r.state);
    _IO_SET_WRITE_NBYTES(ctp, n);
    return _RESMGR_NPARTS(0);
}

static int on_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb) {
    int st = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (st != EOK) return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    if (!have_latest) return ENODATA;
    if (_IO_READ_GET_NBYTES(msg) < sizeof latest) return EINVAL;
    /* Every read returns the latest reading; offsets are ignored on purpose. */
    MsgReply(ctp->rcvid, sizeof latest, &latest, sizeof latest);
    return _RESMGR_NOREPLY;
}

int main(int argc, char **argv) {
    if (argc < 2 || argc > 3 || (argc == 3 && strcmp(argv[2], "--abandonable") != 0)) {
        fprintf(stderr, "usage: %s <writer_uid> [--abandonable]\n", argv[0]);
        return 2;
    }
    writer_uid = (uid_t)atoi(argv[1]);
    int abandonable = argc == 3;
    setvbuf(stdout, NULL, _IOLBF, 0);

    /* Default resmgr channels set _NTO_CHF_UNBLOCK: a client's timeout only sends us an unblock
     * pulse, so a hung (e.g. SIGSTOPped) server keeps the client reply-blocked. Without the flag
     * the kernel unblocks the client at once, so a reader's TimerTimeout always holds. */
    dispatch_t *dpp = abandonable ? dispatch_create_channel(ChannelCreate(_NTO_CHF_DISCONNECT), 0)
                                  : dispatch_create();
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
    printf("READY %s writer_uid=%d abandonable=%d pid=%d\n", ATTN_PATH, (int)writer_uid, abandonable, getpid());

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    for (;;) {
        if ((ctp = dispatch_block(ctp)) == NULL) { perror("dispatch_block"); return 1; }
        dispatch_handler(ctp);
    }
}
