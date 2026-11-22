/*
 * stub_stage.c - FAKE stage / QC / GUI programs, for testing the Supervisor
 * before the real ones (Shatha, Aroob) are ready.
 *
 * ONE source file, built under several names (stubs/reception, stubs/cleaning,
 * ..., stubs/qc, stubs/gui). It looks at its own name (argv[0]) to know which
 * role to play, and follows the argument order of the team contract (README).
 *
 * It does NOT contain the real stage logic. It only moves batches around so the
 * Supervisor's fork/exec, pipes, FIFOs and signals can be tested.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <errno.h>
#include "common.h"
#include "utils.h"

#define STUB_BATCHES 8          /* batches produced by the fake reception */

static const char *role;

static void stage_loop(int in_fd, int out_fd, StageId stage)
{
    Batch b;
    int is_pressing = (stage == STAGE_PRESSING);
    int qc_fd = open(FIFO_QC, O_WRONLY);

    while (read(in_fd, &b, sizeof(Batch)) == sizeof(Batch)) {
        usleep(100000 + rand() % 200000);          /* 0.1 - 0.3 s of "work" */
        b.stage = stage;
        if (is_pressing) {
            b.oil_kg = b.weight_kg * 0.18f;
            b.end_ms = now_ms();
        }
        if (qc_fd != -1)
            write(qc_fd, &b, sizeof(Batch));
        write(out_fd, &b, sizeof(Batch));
    }
    close(out_fd);                                 /* next stage gets EOF */
    if (qc_fd != -1)
        close(qc_fd);
}

static void reception(int out_fd)
{
    Batch b;
    int k, qc_fd = open(FIFO_QC, O_WRONLY);

    for (k = 0; k < STUB_BATCHES; k++) {
        memset(&b, 0, sizeof b);
        b.id         = k;
        b.initial_kg = b.weight_kg = 10.0f + rand() % 10;
        b.start_ms   = now_ms();
        usleep(200000);
        if (qc_fd != -1)
            write(qc_fd, &b, sizeof(Batch));
        write(out_fd, &b, sizeof(Batch));
    }
    close(out_fd);
    if (qc_fd != -1)
        close(qc_fd);
}

/* Fake QC: drains FIFO_QC; every 3rd batch raises an alarm to the Supervisor */
static void qc(int alarm_fd)
{
    Batch b;
    AlarmMsg a;
    int n = 0;          /* alarms raised */
    int qc_fd = open(FIFO_QC, O_RDONLY);

    if (qc_fd == -1) { perror("stub qc: open FIFO_QC"); exit(2); }

    while (read(qc_fd, &b, sizeof(Batch)) == sizeof(Batch)) {
        if (b.stage == STAGE_RECEPTION && getenv("STUB_ALARMS")) {
            n++;
            a.batch_id = b.id;
            a.stage    = STAGE_MALAXATION;
            a.type     = ALARM_TEMPERATURE;
            a.value    = 45.0f;
            write(alarm_fd, &a, sizeof a);         /* details first ...      */
            kill(getppid(), SIG_QC_ALARM);         /* ... then ring the bell */
        }
    }
    close(qc_fd);
    pause();                                       /* wait for SIG_SHUTDOWN */
}

int main(int argc, char *argv[])
{
    role = strrchr(argv[0], '/') ? strrchr(argv[0], '/') + 1 : argv[0];
    seed_random();

    /* optional crash test: STUB_CRASH=<role> makes that role die after 1 s */
    if (getenv("STUB_CRASH") && strcmp(getenv("STUB_CRASH"), role) == 0) {
        sleep(1);
        fprintf(stderr, "  [stub %s] simulating a crash\n", role);
        abort();
    }

    if (strcmp(role, "reception") == 0 && argc == 4)
        reception(atoi(argv[2]));
    else if (strcmp(role, "qc") == 0 && argc == 3)
        qc(atoi(argv[2]));
    else if (strcmp(role, "gui") == 0)
        pause();
    else if (argc == 4) {
        int s;
        for (s = STAGE_CLEANING; s < NUM_STAGES; s++)
            if (strcasecmp(role, stage_name(s)) == 0)
                stage_loop(atoi(argv[2]), atoi(argv[3]), (StageId) s);
    }
    else {
        fprintf(stderr, "stub %s: wrong arguments (%d)\n", role, argc);
        exit(1);
    }
    return 0;
}
