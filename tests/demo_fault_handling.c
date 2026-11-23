/* Isolated demonstrator, NOT the project's production Supervisor or QC. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>
#include "fault_policy.h"
#include "managed_shutdown.h"

static volatile sig_atomic_t alarm_notice;
static void notice(int number) { (void)number; alarm_notice = 1; }

static int receive_alarm(int fd, AlarmMsg *a)
{
    size_t used = 0;
    while (used < sizeof *a) {
        struct pollfd p = {.fd = fd, .events = POLLIN};
        int result = poll(&p, 1, 3000);
        if (result < 0 && errno == EINTR) continue;
        if (result <= 0) return -1;
        ssize_t n = read(fd, (char *)a + used, sizeof *a - used);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        used += (size_t)n;
    }
    return 0;
}

int main(void)
{
    alarm(15);
    setvbuf(stdout, NULL, _IONBF, 0);
    int channel[2];
    assert(pipe(channel) == 0);
    struct sigaction action = {0}, old;
    action.sa_handler = notice;
    sigemptyset(&action.sa_mask);
    assert(sigaction(SIG_QC_ALARM, &action, &old) == 0);
    FaultPolicy policy;
    assert(fault_policy_init(&policy, 2) == 0);
    pid_t parent = getpid();
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        close(channel[0]);
        /* Three messages, ONE notification: duplicate must not consume limit. */
        AlarmMsg events[] = {
            {7, STAGE_MALAXATION, ALARM_TEMPERATURE, 35},
            {7, STAGE_MALAXATION, ALARM_TEMPERATURE, 35},
            {8, STAGE_PRESSING, ALARM_PRESSURE, 500}
        };
        /* Notify once before the burst; parent waits/drains the actual pipe. */
        if (kill(parent, SIG_QC_ALARM) < 0) _exit(2);
        for (int i = 0; i < 3; ++i)
            if (write(channel[1], &events[i], sizeof events[i]) != sizeof events[i]) _exit(2);
        close(channel[1]);
        _exit(0);
    }
    close(channel[1]);
    for (int i = 0; i < 3; ++i) {
        AlarmMsg a;
        assert(receive_alarm(channel[0], &a) == 0);
        FaultAction result = fault_policy_alarm(&policy, &a);
        printf("Alarm batch=%d stage=%d type=%d value=%.1f: %s; unique=%zu\n",
               a.batch_id, a.stage, a.type, a.value,
               result == FAULT_DUPLICATE ? "duplicate ignored" :
               result == FAULT_REQUEST_SHUTDOWN ? "shutdown requested" : "recorded",
               policy.unique_alarms);
    }
    close(channel[0]);
    assert(policy.state == FAULT_STOPPING && policy.unique_alarms == 2);
    puts("Edge 5 passed: three messages, one notification, two unique alarms");
    ShutdownChild owned = {.pid = child};
    assert(managed_shutdown(&owned, 1, 1000, 3000) == 0);
    assert(fault_policy_mark_stopped(&policy) == 0);
    printf("State=STOPPED; reason=%s; child_reaped=%d; notification_seen=%d\n",
           fault_policy_reason(policy.reason), owned.reaped, (int)alarm_notice);
    /* Ensure no late SIGUSR1 has the default terminating action during restore. */
    sigset_t block;
    sigemptyset(&block);
    sigaddset(&block, SIG_QC_ALARM);
    assert(sigprocmask(SIG_BLOCK, &block, NULL) == 0);
    assert(sigaction(SIG_QC_ALARM, &old, NULL) == 0);
    alarm(0);
    return 0;
}
