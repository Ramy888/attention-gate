/* Day-2 probe: do user events from trace_logf() land in a tracelogger capture? */
#include <stdio.h>
#include <sys/trace.h>
#include <time.h>

int main(void) {
    for (int i = 0; i < 20; i++) {
        if (trace_logf(100, "gate req=%d outcome=%s", i, (i % 3) ? "ALLOW" : "DECLINE") == -1) {
            perror("trace_logf");
            return 1;
        }
        nanosleep(&(struct timespec){0, 100000000}, NULL);
    }
    puts("emitted 20 user events");
    return 0;
}
