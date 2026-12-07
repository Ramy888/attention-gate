/* Bridge: UDP to and from the Mac. Stamps each message's arrival on QNX's steady clock and passes it
 * to the Gatekeeper; sends any decision back to the sender 3 times (UDP loss; the Mac dedups).
 * Wire (text, one per datagram):  START <uuid> <mac_ts>  |  TRANSCRIPT <uuid> <text...>
 *                          reply:  DECISION <uuid> ALLOW|DECLINE <reason>
 * Usage: bridge [port=5600] */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/socket.h>
#include "attn.h"
#include "gate.h"

#define GATE_TIMEOUT_NS 3000000000ull

int main(int argc, char **argv) {
    int port = argc > 1 ? atoi(argv[1]) : 5600;
    setvbuf(stdout, NULL, _IOLBF, 0);
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port),
                             .sin_addr.s_addr = htonl(INADDR_ANY) };
    if (s < 0 || bind(s, (struct sockaddr *)&a, sizeof a) < 0) { perror("udp"); return 1; }
    printf("READY bridge udp=%d pid=%d\n", port, getpid());

    int gate = -1;
    char buf[256];
    for (;;) {
        struct sockaddr_in from;
        socklen_t flen = sizeof from;
        ssize_t n = recvfrom(s, buf, sizeof buf - 1, 0, (struct sockaddr *)&from, &flen);
        uint64_t arrival = attn_now_ns();
        if (n <= 0) continue;
        buf[n] = 0;
        buf[strcspn(buf, "\r\n")] = 0;

        /* trust boundary: anything malformed is dropped here */
        struct ag_req_msg m;
        memset(&m, 0, sizeof m);
        char kind[16];
        int off = 0;
        if (sscanf(buf, "%15s %36s %n", kind, m.id, &off) < 2 || !ag_valid_id(m.id)) continue;
        if (!strcmp(kind, "START")) m.type = AG_MSG_START;
        else if (!strcmp(kind, "TRANSCRIPT") && off > 0) {
            m.type = AG_MSG_TRANSCRIPT;
            snprintf(m.text, sizeof m.text, "%s", buf + off);
        } else continue;
        m.arrival_ns = arrival;

        if (gate == -1 && (gate = name_open(AG_GATE_NAME, 0)) == -1) {
            printf("DROP %s %s: gatekeeper not reachable\n", kind, m.id);
            continue;
        }
        struct ag_req_reply rep;
        uint64_t to = GATE_TIMEOUT_NS;
        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &to, NULL);
        if (MsgSend(gate, &m, sizeof m, &rep, sizeof rep) == -1) {
            int e = errno;
            printf("DROP %s %s: %s\n", kind, m.id, strerror(e));
            if (e != ETIMEDOUT) { name_close(gate); gate = -1; }
            continue; /* no decision sent: the Mac's own timeout treats it as a decline */
        }
        if (!rep.has_decision) continue;
        rep.reason[sizeof rep.reason - 1] = 0;
        int len = snprintf(buf, sizeof buf, "DECISION %s %s %s\n", m.id, rep.allow ? "ALLOW" : "DECLINE",
                           rep.reason);
        for (int i = 0; i < 3; i++) sendto(s, buf, (size_t)len, 0, (struct sockaddr *)&from, flen);
    }
}
