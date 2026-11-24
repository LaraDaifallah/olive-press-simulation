/*
 * stage_runner.c - Asoura shared stage execution.
 *
 * Handles batch communication, process lifecycle,
 * belt synchronization, quality control and telemetry.
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>

#include "stage_runner.h"
#include "stages.h"
#include "config.h"
#include "utils.h"
#include "faults.h"
#include "telemetry.h"

/* Process state modified by signal handlers. */
static volatile sig_atomic_t stop_flag = 0;
static volatile sig_atomic_t belt_running = 1;

static sigset_t belt_set;

static void on_shutdown(int sig)
{
    (void) sig;
    stop_flag = 1;
}

static void on_belt(int sig)
{
    if (sig == SIG_BELT_STOP)
        belt_running = 0;

    else if (sig == SIG_BELT_RESUME)
        belt_running = 1;
}

int stage_should_stop(void)
{
    return stop_flag;
}

void stage_log(StageId id, const char *fmt, ...)
{
    va_list ap;

    printf("[%-10s pid %5d] ",
           stage_name(id), (int) getpid());

    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);

    printf("\n");
    fflush(stdout);
}

void stage_process_init(StageId id)
{
    struct sigaction sa;

    signal(SIGINT, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);

    memset(&sa, 0, sizeof sa);

    sa.sa_handler = on_shutdown;

    sigemptyset(&sa.sa_mask);

    sa.sa_flags = 0;

    if (sigaction(SIG_SHUTDOWN, &sa, NULL) == -1) {

        perror("sigaction SIG_SHUTDOWN");

        exit(1);
    }

    seed_random();

    (void) id;
}

/* Wait until Quality Control opens its FIFO. */
int qc_open(StageId id)
{
    int fd = open(FIFO_QC, O_WRONLY);

    if (fd == -1)

        stage_log(id,
                  "warning: cannot open %s (%s), running without QC",
                  FIFO_QC, strerror(errno));

    return fd;
}

/* Write one complete batch to a production pipe. */
int write_batch(int fd, const Batch *b)
{
    ssize_t n;

    do {

        n = write(fd, b, sizeof *b);

    } while (n < 0 &&
             errno == EINTR &&
             !stop_flag);

    if (n == (ssize_t) sizeof *b)
        return 0;

    if (n >= 0)
        errno = EPROTO;

    return -1;
}

/* Send a copy of the batch to Quality Control. */
void qc_send(int *qc_fd, const Batch *b, StageId id)
{
    if (*qc_fd == -1)
        return;

    if (write_batch(*qc_fd, b) == -1) {

        stage_log(id,
                  "warning: cannot send batch to Quality Control (%s)",
                  strerror(errno));

        close(*qc_fd);

        *qc_fd = -1;
    }
}

/*
 * Return values:
 *  1 = batch received
 *  0 = end of pipe
 * -1 = error
 */
static int read_batch(int fd, Batch *b)
{
    ssize_t n = read(fd, b, sizeof *b);

    if (n == (ssize_t) sizeof *b)
        return 1;

    if (n == 0)
        return 0;

    if (n > 0)
        errno = EPROTO;

    return -1;
}

/* Configure Cleaning conveyor synchronization. */
static void belt_setup(void)
{
    struct sigaction sa;

    memset(&sa, 0, sizeof sa);

    sa.sa_handler = on_belt;

    sigemptyset(&sa.sa_mask);

    sigaddset(&sa.sa_mask, SIG_BELT_STOP);
    sigaddset(&sa.sa_mask, SIG_BELT_RESUME);

    /*
     * Belt signals must be delivered while the worker
     * is processing a batch or waiting for input.
     */
    sa.sa_flags = 0;

    if (sigaction(SIG_BELT_STOP, &sa, NULL) == -1 ||
        sigaction(SIG_BELT_RESUME, &sa, NULL) == -1) {

        perror("sigaction belt");

        exit(1);
    }

    sigemptyset(&belt_set);

    sigaddset(&belt_set, SIG_BELT_STOP);
    sigaddset(&belt_set, SIG_BELT_RESUME);

    sigaddset(&belt_set, SIG_SHUTDOWN);

    sigprocmask(SIG_UNBLOCK, &belt_set, NULL);
}

/*
 * Wait for the conveyor to resume.
 *
 * Signal masking prevents a resume or shutdown signal
 * from being lost between the condition check and
 * sigsuspend().
 */
static void belt_check_point(StageId id, const Batch *b)
{
    sigset_t old_mask;
    sigset_t wait_mask;

    sigprocmask(SIG_BLOCK, &belt_set, &old_mask);

    if (belt_running || stop_flag) {

        sigprocmask(SIG_SETMASK, &old_mask, NULL);

        return;
    }

    telemetry_emit(EVENT_STAGE_PAUSE, id, b);

    stage_log(id,
              "belt STOPPED -> air blower paused (STALL)");

    double t0 = now_ms();

    wait_mask = old_mask;

    sigdelset(&wait_mask, SIG_BELT_STOP);
    sigdelset(&wait_mask, SIG_BELT_RESUME);
    sigdelset(&wait_mask, SIG_SHUTDOWN);

    while (!belt_running && !stop_flag)

        sigsuspend(&wait_mask);

    if (!stop_flag) {

        telemetry_emit(EVENT_STAGE_RESUME, id, b);

        stage_log(id,
                  "belt RESUMED after %.0f ms -> cleaning continues",
                  now_ms() - t0);
    }

    sigprocmask(SIG_SETMASK, &old_mask, NULL);
}

/* Cooperative checkpoint used during simulated processing. */
static int processing_checkpoint(StageId id, const Batch *b)
{
    if (stop_flag)
        return 0;

    if (id == STAGE_CLEANING)
        belt_check_point(id, b);

    return !stop_flag;
}

/* Shared execution engine for all downstream stages. */
int run_stage(int argc, char *argv[], StageId id, StageFn work)
{
    Config cfg;
    Batch b;

    if (argc != 4) {

        fprintf(stderr,
                "usage: %s <config_file> <in_fd> <out_fd>\n",
                argv[0]);

        return 1;
    }

    stage_process_init(id);

    if (id == STAGE_CLEANING)
        belt_setup();

    stages_set_checkpoint(processing_checkpoint);

    if (load_config(argv[1], &cfg) == -1)
        return 1;

    int in_fd = atoi(argv[2]);
    int out_fd = atoi(argv[3]);

    int qc_fd = qc_open(id);

    int done = 0;
    int status = 0;
    int holding = -1;

    stage_log(id,
              "ready (in_fd=%d, out_fd=%d)",
              in_fd, out_fd);

    /* Register the actual worker in the GUI. */
    telemetry_emit_system(
        EVENT_PROCESS_READY,
        id,
        0,
        "Stage worker ready"
    );

    while (!stop_flag) {

        holding = -1;

        /*
         * Cleaning must not begin receiving new work
         * while the conveyor is stopped.
         */
        if (id == STAGE_CLEANING) {

            belt_check_point(id, NULL);

            if (stop_flag)
                break;
        }

        int r = read_batch(in_fd, &b);

        if (r == 0) {

            stage_log(id,
                      "previous stage closed the pipe (EOF) "
                      "-> DRAIN: closing mine");

            break;
        }

        if (r == -1) {

            if (errno == EINTR)
                continue;

            stage_log(id,
                      "error reading: %s",
                      strerror(errno));

            status = 1;

            break;
        }

        holding = b.id;

        /*
         * The batch has actually arrived from the
         * previous production stage.
         */
        telemetry_emit(
            EVENT_BATCH_RECEIVED,
            id,
            &b
        );

        if (id == STAGE_CLEANING) {

            belt_check_point(id, &b);

            if (stop_flag)
                break;
        }

        if (stop_flag)
            break;

        /* Record the actual start of processing. */
        telemetry_emit(
            EVENT_STAGE_START,
            id,
            &b
        );

        /* Preserve the original stage processing function. */
        work(&b, &cfg);

        if (stop_flag)
            break;

        /*
         * Do not complete Cleaning while the
         * conveyor is currently stopped.
         */
        if (id == STAGE_CLEANING) {

            belt_check_point(id, &b);

            if (stop_flag)
                break;
        }

        /* Preserve the shared fault injection module. */
        int fault_result = fault_maybe_inject(&b, &cfg);

        if (fault_result < 0) {

            stage_log(id,
                      "error: fault injection failed for batch %d",
                      b.id);

            status = 1;

            break;
        }

        if (fault_result == 1) {

            stage_log(id,
                      "FAULT INJECTED: batch %d, "
                      "temperature=%.1f C, pressure=%.1f bar, "
                      "reported time=%d ms",
                      b.id,
                      b.temp_c[id],
                      b.pressure_bar[id],
                      b.proc_time_ms[id]);
        }

        /* Publish completed measurements and material data. */
        telemetry_emit(
            EVENT_STAGE_END,
            id,
            &b
        );

        /* Forward actual sensor readings to Quality Control. */
        qc_send(&qc_fd, &b, id);

        if (stop_flag)
            break;

        /* Forward the batch to the next production stage. */
        if (write_batch(out_fd, &b) == -1) {

            stage_log(id,
                      "cannot forward batch %d (%s)",
                      b.id,
                      strerror(errno));

            if (!stop_flag)
                status = 1;

            break;
        }

        /*
         * Publish transfer confirmation only after
         * the production pipe write succeeds.
         */
        telemetry_emit(
            EVENT_BATCH_SENT,
            id,
            &b
        );

        holding = -1;

        done++;

        stage_log(id,
                  "batch %3d done in %4d ms "
                  "(%.1f C, %.1f bar, %.2f kg)",
                  b.id,
                  b.proc_time_ms[id],
                  b.temp_c[id],
                  b.pressure_bar[id],
                  id == STAGE_PRESSING
                      ? b.oil_kg
                      : b.weight_kg);
    }

    /* Report a batch that could not be forwarded. */
    if (holding >= 0) {

        telemetry_emit(
            EVENT_BATCH_DROPPED,
            id,
            &b
        );

        if (stop_flag) {

            stage_log(id,
                      "SIG_SHUTDOWN received -> FLUSH: "
                      "batch %d dropped",
                      holding);

        } else {

            stage_log(id,
                      "FLUSH: batch %d dropped after stage error",
                      holding);
        }

    } else if (stop_flag) {

        stage_log(id,
                  "SIG_SHUTDOWN received, exiting");
    }

    close(out_fd);
    close(in_fd);

    if (qc_fd != -1)
        close(qc_fd);

    char exit_message[96];

    snprintf(
        exit_message,
        sizeof exit_message,
        "%s worker finished: %d batches forwarded",
        stage_name(id),
        done
    );

    telemetry_emit_system(
        EVENT_PROCESS_EXIT,
        id,
        status,
        exit_message
    );

    telemetry_close();

    stage_log(id,
              "finished, %d batches processed",
              done);

    return status;
}