/* Headless regression fixture only. Production still launches src/gui.c.
 * Exit when actual Supervisor telemetry says production has finished. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include "telemetry.h"

int main(void)
{
    signal(SIGINT, SIG_IGN);
    int fd = open(FIFO_TELEMETRY, O_RDWR | O_NONBLOCK);
    if (fd < 0) { perror("test dashboard"); return 1; }
    struct timespec start, now;
    clock_gettime(CLOCK_MONOTONIC, &start);
    for (;;) {
        struct pollfd p = {fd, POLLIN, 0};
        int ready = poll(&p, 1, 100);
        if (ready < 0 && errno != EINTR) break;
        if (ready > 0 && (p.revents & POLLIN)) {
            TelemetryEvent event;
            ssize_t n = read(fd, &event, sizeof event);
            if (n == (ssize_t)sizeof event && event.type == EVENT_SYSTEM_FINISHED) {
                close(fd);
                return 0;
            }
        }
        clock_gettime(CLOCK_MONOTONIC, &now);
        if (now.tv_sec - start.tv_sec > 20) break;
    }
    close(fd);
    return 1;
}
