// stage_runner.c - the loop every stage shares: pipes, QC copies, signals.
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h> // open, O_WRONLY
#include <unistd.h>
#include <signal.h>
#include "stage_runner.h"
#include "config.h"
#include "utils.h"

// Changed by signal handlers, so they must be volatile sig_atomic_t.
static volatile sig_atomic_t stop_flag = 0;

// Belt signals are counted: if STOP and RESUME are both pending, their order is lost.
static volatile sig_atomic_t belt_stops = 0;
static volatile sig_atomic_t belt_resumes = 0;

#define BELT_RUNNING() (belt_stops <= belt_resumes)

static void on_shutdown(int sig)
{
    (void) sig;
    stop_flag = 1;
}

static void on_belt(int sig)
{
    if (sig == SIG_BELT_STOP)
        belt_stops++;
    else
        belt_resumes++;
}

int stage_should_stop(void)
{
    return stop_flag;
}

void stage_log(StageId id, const char *fmt, ...)
{
    va_list ap;
    printf("[%-10s pid %5d] ", stage_name(id), (int) getpid());
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    fflush(stdout); // print now, not when the buffer fills
}

void stage_process_init(StageId id)
{
    struct sigaction sa;

    signal(SIGINT, SIG_IGN); // only the Supervisor reacts to Ctrl+C
    signal(SIGPIPE, SIG_IGN); // a dead neighbour gives EPIPE instead of killing us

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_shutdown;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0; // no SA_RESTART: SIGTERM wakes a blocked read()
    if (sigaction(SIG_SHUTDOWN, &sa, NULL) == -1) {
        perror("sigaction SIG_SHUTDOWN");
        exit(1);
    }

    seed_random();
    (void) id;
}

// Waits until QC opens the FIFO for reading.
int qc_open(StageId id)
{
    int fd = open(FIFO_QC, O_WRONLY);
    if (fd == -1)
        stage_log(id, "warning: cannot open %s (%s), running without QC", FIFO_QC, strerror(errno));
    return fd;
}

// A Batch is smaller than PIPE_BUF, so the write is all or nothing.
int write_batch(int fd, const Batch *b)
{
    return write(fd, b, sizeof *b) == (ssize_t) sizeof *b ? 0 : -1;
}

// If QC is gone, stop sending copies but keep producing.
void qc_send(int *qc_fd, const Batch *b, StageId id)
{
    if (*qc_fd == -1)
        return;
    if (write_batch(*qc_fd, b) == -1) {
        stage_log(id, "warning: Quality Control is gone (%s), continuing without it", strerror(errno));
        close(*qc_fd);
        *qc_fd = -1;
    }
}

// 1 = got a batch, 0 = EOF, -1 = error.
static int read_batch(int fd, Batch *b)
{
    ssize_t n = read(fd, b, sizeof *b);
    if (n == (ssize_t) sizeof *b)
        return 1;
    if (n == 0)
        return 0;
    if (n > 0)
        errno = EPROTO; // half a batch: should never happen
    return -1;
}

// Cleaning only: belt signals stay blocked, so they can't cut usleep() short.
// They get in only at the check point and inside sigsuspend().
static sigset_t belt_set;
static sigset_t wait_mask;

static void belt_setup(void)
{
    struct sigaction sa;

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_belt;
    sigemptyset(&sa.sa_mask);
    sigaddset(&sa.sa_mask, SIG_BELT_STOP); // no nested belt handlers
    sigaddset(&sa.sa_mask, SIG_BELT_RESUME);
    sa.sa_flags = SA_RESTART;
    if (sigaction(SIG_BELT_STOP, &sa, NULL) == -1 || sigaction(SIG_BELT_RESUME, &sa, NULL) == -1) {
        perror("sigaction belt");
        exit(1);
    }

    sigemptyset(&belt_set);
    sigaddset(&belt_set, SIG_BELT_STOP);
    sigaddset(&belt_set, SIG_BELT_RESUME);
    sigprocmask(SIG_BLOCK, &belt_set, &wait_mask); // old mask saved for sigsuspend
    sigdelset(&wait_mask, SIG_BELT_STOP);
    sigdelset(&wait_mask, SIG_BELT_RESUME);
}

static void belt_check_point(StageId id)
{
    // Let pending belt signals in, then block again.
    sigprocmask(SIG_UNBLOCK, &belt_set, NULL);
    sigprocmask(SIG_BLOCK, &belt_set, NULL);

    if (BELT_RUNNING() || stop_flag)
        return;

    stage_log(id, "belt STOPPED -> air blower paused (STALL)");
    double t0 = now_ms();
    while (!BELT_RUNNING() && !stop_flag)
        sigsuspend(&wait_mask); // unblock and sleep in one step
    if (!stop_flag)
        stage_log(id, "belt RESUMED after %.0f ms -> cleaning continues", now_ms() - t0);
}

int run_stage(int argc, char *argv[], StageId id, StageFn work)
{
    Config cfg;
    Batch b;

    if (argc != 4) {
        fprintf(stderr, "usage: %s <config_file> <in_fd> <out_fd>\n", argv[0]);
        return 1;
    }

    stage_process_init(id);
    if (load_config(argv[1], &cfg) == -1)
        return 1;

    int in_fd = atoi(argv[2]);
    int out_fd = atoi(argv[3]);

    if (id == STAGE_CLEANING)
        belt_setup();

    int qc_fd = qc_open(id);
    int done = 0;
    int status = 0;
    int holding = -1; // id of the batch being processed

    stage_log(id, "ready (in_fd=%d, out_fd=%d)", in_fd, out_fd);

    while (!stop_flag) {
        holding = -1;
        int r = read_batch(in_fd, &b);
        if (r == 0) {
            stage_log(id, "previous stage closed the pipe (EOF) -> DRAIN: closing mine");
            break;
        }
        if (r == -1) {
            if (errno == EINTR)
                continue; // a signal: the loop re-checks stop_flag
            stage_log(id, "error reading: %s", strerror(errno));
            status = 1;
            break;
        }
        holding = b.id;

        // Cleaning: if the belt is stopped, hold this chunk until it resumes.
        if (id == STAGE_CLEANING) {
            belt_check_point(id);
            if (stop_flag)
                break;
        }

        work(&b, &cfg);
        if (stop_flag)
            break; // SIGTERM cut the work short: don't send a half-done batch

        // fault injection hook goes here

        qc_send(&qc_fd, &b, id);
        if (write_batch(out_fd, &b) == -1) {
            stage_log(id, "next stage is gone (%s), stopping", strerror(errno));
            status = 1;
            break;
        }
        holding = -1;
        done++;
        stage_log(id, "batch %3d done in %4d ms (%.1f C, %.1f bar, %.2f kg)",
                  b.id, b.proc_time_ms[id], b.temp_c[id], b.pressure_bar[id],
                  id == STAGE_PRESSING ? b.oil_kg : b.weight_kg);
    }

    if (stop_flag && holding >= 0)
        stage_log(id, "SIG_SHUTDOWN received -> FLUSH: half-done batch %d dropped", holding);
    else if (stop_flag)
        stage_log(id, "SIG_SHUTDOWN received, exiting");

    close(out_fd); // the next stage gets EOF
    close(in_fd);
    if (qc_fd != -1)
        close(qc_fd);

    stage_log(id, "finished, %d batches processed", done);
    return status;
}
