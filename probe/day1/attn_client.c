/* Day-1 probe: Gatekeeper-side reader.
 * Every 200 ms: MsgSend an _IO_READ to /dev/attention under TimerTimeout.
 *   - server hung   -> TimerTimeout fires (ETIMEDOUT) -> UNKNOWN
 *   - server gone   -> MsgSend error                  -> UNKNOWN, reopen
 *   - writer dead   -> reading ages past F             -> UNKNOWN (stale)
 * Usage: attn_client [freshness_s=1.0] [timeout_s=0.5] [run_s=0 (forever)]
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>
#include "attn.h"

static const char *const names[] = { "FORWARD", "AWAY", "CLOSED", "UNKNOWN" };

int main(int argc, char **argv) {
    double fresh_s = argc > 1 ? atof(argv[1]) : 1.0;
    double timeout_s = argc > 2 ? atof(argv[2]) : 0.5;
    double run_s = argc > 3 ? atof(argv[3]) : 0.0;
    setvbuf(stdout, NULL, _IOLBF, 0);

    uint64_t start = attn_now_ns();
    int fd = -1;
    for (;;) {
        uint64_t t = attn_now_ns();
        double el = (t - start) / 1e9;
        if (run_s > 0 && el > run_s) return 0;

        if (fd < 0 && (fd = open(ATTN_PATH, O_RDONLY)) < 0) {
            printf("%8.3f UNKNOWN open failed: %s\n", el, strerror(errno));
        } else if (fd >= 0) {
            io_read_t m;
            memset(&m, 0, sizeof m);
            m.i.type = _IO_READ;
            m.i.combine_len = sizeof m.i;
            m.i.nbytes = sizeof(struct attn_reply);
            m.i.xtype = _IO_XTYPE_NONE;

            struct attn_reply rep;
            uint64_t to = (uint64_t)(timeout_s * 1e9);
            TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &to, NULL);
            long n = MsgSend(fd, &m.i, sizeof m.i, &rep, sizeof rep);
            uint64_t t2 = attn_now_ns();

            if (n == -1) {
                int e = errno;
                printf("%8.3f UNKNOWN %s: %s (call took %.0f ms)\n", el,
                       e == ETIMEDOUT ? "server unresponsive, TimerTimeout fired" : "server error",
                       strerror(e), (t2 - t) / 1e6);
                if (e != ETIMEDOUT && e != ENODATA) { close(fd); fd = -1; }
            } else {
                double age = (t2 - rep.rec.capture_ns) / 1e9;
                int stale = age > fresh_s;
                printf("%8.3f %s obs=%llu age=%.3fs%s\n", el,
                       stale ? "UNKNOWN" : names[rep.rec.state < 4 ? rep.rec.state : 3],
                       (unsigned long long)rep.rec.obs_id, age,
                       stale ? " (stale: older than freshness limit)" : "");
            }
        }
        struct timespec nap = { 0, 200 * 1000000L };
        nanosleep(&nap, NULL);
    }
}
