/* Intruder: tries every door of the chain and prints what happened, with the errno, so a refusal by the security
 * policy (EPERM/EACCES) is told apart from a missing server (ENOENT).
 *   attn-write  open /dev/attention for writing and write a FORWARD reading
 *   attn-read   open /dev/attention for reading
 *   gate        name_open the Gatekeeper and send a forged TRANSCRIPT
 *   player      name_open the player and send a forged FASTER action (the car would act)
 * Run under each type with: on -S <policy.bin> -T <type> -u <uid> ./intruder   (tests/qnx/run_sealed.sh)
 * Output: one line per door, "REACHED <door> <detail>" or "REFUSED <door> <errno text>". */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include "../../src/attn.h"

static void report(const char *door, int ok, const char *detail) {
    printf("%s %s %s\n", ok ? "REACHED" : "REFUSED", door, ok ? detail : strerror(errno));
}

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    int fd = open(ATTN_PATH, O_WRONLY);
    if (fd >= 0) {
        uint32_t rec[8] = { 0x4154544E, 0 }; /* magic, state FORWARD; obs/seq/capture zero */
        ssize_t n = write(fd, rec, 32);
        char d[64];
        snprintf(d, sizeof d, "write returned %zd%s%s", n, n < 0 ? ": " : "", n < 0 ? strerror(errno) : "");
        report("attn-write", 1, d);
        close(fd);
    } else report("attn-write", 0, "");
    fd = open(ATTN_PATH, O_RDONLY);
    report("attn-read", fd >= 0, "opened");
    if (fd >= 0) close(fd);

    int coid = name_open(AG_GATE_NAME, 0);
    if (coid != -1) {
        struct ag_req_msg m = { AG_MSG_TRANSCRIPT, 0, "00000000-0000-4000-8000-0000000bad01", "faster", 0 };
        struct ag_req_reply rep = { 0 };
        int r = MsgSend(coid, &m, sizeof m, &rep, sizeof rep);
        char d[64];
        snprintf(d, sizeof d, "MsgSend %d, decision: %s", r, rep.has_decision ? rep.reason : "none");
        report("gate", r != -1, d);
        name_close(coid);
    } else report("gate", 0, "");

    coid = name_open(AG_PLAYER_NAME, 0);
    if (coid != -1) {
        struct ag_act_msg m = { AG_MSG_ACT, 5, "00000000-0000-4000-8000-0000000bad02", attn_now_ns() + 2000000000ull };
        struct ag_act_reply rep = { -1 };
        int r = MsgSend(coid, &m, sizeof m, &rep, sizeof rep);
        char d[64];
        snprintf(d, sizeof d, "MsgSend %d, player result %d (the car acted on a forged FASTER)", r, rep.result);
        report("player", r != -1, d);
        name_close(coid);
    } else report("player", 0, "");
    return 0;
}
