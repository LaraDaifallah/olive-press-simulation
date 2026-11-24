#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <sys/wait.h>
#include "managed_shutdown.h"

static double clock_ms(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) < 0) return -1;
    return (double)t.tv_sec * 1000 + t.tv_nsec / 1e6;
}

/* 1=alive, 0=reaped, -1=not safely owned/other error. */
static int inspect(ShutdownChild *c)
{
    if (c->reaped) return 0;
    if (c->error) return -1;
    pid_t result;
    do { result = waitpid(c->pid, &c->status, WNOHANG); }
    while (result < 0 && errno == EINTR);
    if (result == c->pid) { c->reaped = 1; return 0; }
    if (result < 0) { c->error = errno; return -1; }
    return 1;
}

static void send_to_live(ShutdownChild *c, int signal_number)
{
    if (inspect(c) != 1) return;
    if (kill(c->pid, signal_number) == 0) {
        if (signal_number == SIGTERM) c->term_sent = 1;
        else c->kill_sent = 1;
    } else if (errno != ESRCH) {
        c->error = errno;
    }
}

static int wait_bounded(ShutdownChild *children, size_t count, int duration_ms)
{
    double start = clock_ms();
    if (start < 0) return -1;
    for (;;) {
        int live = 0;
        for (size_t i = 0; i < count; ++i)
            if (inspect(&children[i]) == 1) live = 1;
        if (!live) return 0;
        double now = clock_ms();
        if (now < 0) return -1;
        if (now - start >= duration_ms) return 0;
        struct timespec pause = {0, 1000000}; /* 1 ms; recheck deadline on EINTR */
        nanosleep(&pause, NULL);
    }
}

int managed_shutdown(ShutdownChild *children, size_t count,
                     int grace_ms, int kill_wait_ms)
{
    if ((!children && count) || grace_ms < 0 || kill_wait_ms < 0) return -1;
    /* Validate entire list before any side effect, including duplicate PIDs. */
    for (size_t i = 0; i < count; ++i) {
        if (children[i].pid <= 0) return -1;
        for (size_t j = 0; j < i; ++j)
            if (children[i].pid == children[j].pid) return -1;
    }
    if (!count) return 0;
    if (clock_ms() < 0) return -1;
    for (size_t i = 0; i < count; ++i)
        if (!children[i].term_sent) send_to_live(&children[i], SIGTERM);
    if (wait_bounded(children, count, grace_ms) < 0) return -1;
    for (size_t i = 0; i < count; ++i)
        if (!children[i].kill_sent) send_to_live(&children[i], SIGKILL);
    if (wait_bounded(children, count, kill_wait_ms) < 0) return -1;
    for (size_t i = 0; i < count; ++i)
        if (!children[i].reaped) return 1;
    return 0;
}
