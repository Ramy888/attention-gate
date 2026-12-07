/* Simulated music player: the only process that acts. The action *is* one durable append
 * "A <id> <action> <now_ns>" with fsync, and its MsgReply is the acknowledgement, sent after it.
 * An ALLOW received after its deadline is refused and logged "E <id> <now_ns>".
 * On restart it rebuilds the acted-on set from its log, so a re-sent ALLOW is a no-op.
 * Usage: player <action_log>
 * Its channel has no _NTO_CHF_UNBLOCK, so the Gatekeeper's send timeout holds if we hang. */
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

#define MAX_IDS 16384
static struct { char id[AG_ID_LEN + 1]; int result; } seen[MAX_IDS];
static size_t nseen;
static int log_fd;

static int lookup(const char *id) {
    for (size_t i = 0; i < nseen; i++)
        if (!strcmp(seen[i].id, id)) return seen[i].result;
    return 0;
}

static void remember(const char *id, int result) {
    if (nseen < MAX_IDS) { /* shortcut: fixed table; a full table refuses below, never re-acts */
        snprintf(seen[nseen].id, sizeof seen[nseen].id, "%s", id);
        seen[nseen++].result = result;
    }
}

static int append(const char *buf, size_t len) {
    if (write(log_fd, buf, len) != (ssize_t)len) return -1;
    return fsync(log_fd);
}

static void reload(void) {
    off_t size = lseek(log_fd, 0, SEEK_END);
    if (size <= 0) return;
    char *text = malloc((size_t)size + 1);
    if (!text || pread(log_fd, text, (size_t)size, 0) != size) { perror("reload"); exit(1); }
    text[size] = 0;
    char *line = text, *nl, id[AG_ID_LEN + 1];
    while ((nl = strchr(line, '\n'))) { /* a torn last line is ignored: its fsync never returned */
        *nl = 0;
        if ((line[0] == 'A' || line[0] == 'E') && sscanf(line + 1, " %36s", id) == 1)
            remember(id, line[0] == 'A' ? AG_ALREADY : AG_EXPIRED);
        line = nl + 1;
    }
    /* end a torn last line so the next record starts on its own line */
    if (text[size - 1] != '\n' && append("\n", 1) != 0) { perror("reload"); exit(1); }
    free(text);
}

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage: %s <action_log>\n", argv[0]); return 2; }
    setvbuf(stdout, NULL, _IOLBF, 0);
    if ((log_fd = open(argv[1], O_RDWR | O_CREAT | O_APPEND, 0640)) < 0) { perror(argv[1]); return 1; }
    reload();

    int chid = ChannelCreate(_NTO_CHF_DISCONNECT);
    dispatch_t *dpp = chid == -1 ? NULL : dispatch_create_channel(chid, 0);
    name_attach_t *att = dpp ? name_attach(dpp, AG_PLAYER_NAME, 0) : NULL;
    if (!att) { perror("name_attach"); return 1; }
    printf("READY %s pid=%d chid=%d attach_chid=%d known=%zu\n", AG_PLAYER_NAME, getpid(), chid,
           att->chid, nseen);

    union { struct _pulse pulse; struct _io_connect connect; uint16_t type; struct ag_act_msg act; } msg;
    for (;;) {
        int rcvid = MsgReceive(att->chid, &msg, sizeof msg, NULL);
        if (rcvid == -1) { perror("MsgReceive"); continue; }
        if (rcvid == 0) { /* pulse */
            if (msg.pulse.code == _PULSE_CODE_DISCONNECT) ConnectDetach(msg.pulse.scoid);
            continue;
        }
        if (msg.type == _IO_CONNECT) { MsgReply(rcvid, EOK, NULL, 0); continue; } /* name_open() */
        if (msg.type != AG_MSG_ACT) { MsgError(rcvid, ENOSYS); continue; }

        struct ag_act_msg *a = &msg.act;
        a->id[AG_ID_LEN] = 0;
        struct ag_act_reply rep = { lookup(a->id) };
        uint64_t now = attn_now_ns();
        char line[128];
        if (!rep.result) {
            int late = now > a->deadline_ns;
            int len = late ? snprintf(line, sizeof line, "E %s %llu\n", a->id, (unsigned long long)now)
                           : snprintf(line, sizeof line, "A %s %u %llu\n", a->id, a->action,
                                      (unsigned long long)now);
            if (nseen >= MAX_IDS || append(line, (size_t)len) != 0) {
                MsgError(rcvid, EIO); /* not durable, so not acted on; the Gatekeeper retries */
                continue;
            }
            rep.result = late ? AG_EXPIRED : AG_ACKED;
            remember(a->id, late ? AG_EXPIRED : AG_ALREADY);
            printf("%s %s action=%u\n", late ? "EXPIRED" : "ACT", a->id, a->action);
        }
        MsgReply(rcvid, EOK, &rep, sizeof rep);
    }
}
