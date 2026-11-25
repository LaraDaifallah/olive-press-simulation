/*
 * qc.c - Asoura Quality Control
 *
 * Monitors production readings, detects faults,
 * reports alarms and publishes production statistics
 * and official quality telemetry.
 *
 * Usage: ./qc <config_file> <alarm_fd>
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <poll.h>
#include <limits.h>

#include "common.h"
#include "config.h"
#include "utils.h"
#include "faults.h"
#include "performance.h"
#include "telemetry.h"

static volatile sig_atomic_t stop_requested = 0;
static volatile sig_atomic_t drain_requested = 0;

static void on_drain(int sig)
{
    (void)sig;
    drain_requested = 1;
}

static void on_shutdown(int sig)
{
    (void)sig;
    stop_requested = 1;
}

static const char *alarm_name(AlarmType type)
{
    switch (type) {

        case ALARM_TEMPERATURE:
            return "TEMPERATURE";

        case ALARM_PRESSURE:
            return "PRESSURE";

        case ALARM_TIMEOUT:
            return "PROCESSING TIME";

        case ALARM_STAGE_DOWN:
            return "STAGE DOWN";

        default:
            return "UNKNOWN";
    }
}

static int setup_signals(void)
{
    struct sigaction sa;

    memset(&sa, 0, sizeof sa);

    sa.sa_handler = on_shutdown;

    sigemptyset(&sa.sa_mask);

    signal(SIGINT, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);

    if (sigaction(SIG_SHUTDOWN, &sa, NULL) == -1)
        return -1;
    sa.sa_handler = on_drain;
    return sigaction(SIG_QC_DRAIN, &sa, NULL);
}

static void initialize_status(GuiStatus *status)
{
    memset(status, 0, sizeof *status);

    for (int s = 0; s < NUM_STAGES; s++) {

        status->state[s] = STATE_IDLE;
        status->current_batch[s] = -1;
    }
}

/*
 * Deliver the alarm through the supervisor pipe.
 * The signal notifies the supervisor of pending alarms.
 */
static int send_alarm(
    int alarm_fd,
    pid_t supervisor_pid,
    const AlarmMsg *alarm)
{
    ssize_t n;

    do {

        n = write(alarm_fd, alarm, sizeof *alarm);

    } while (n < 0 &&
             errno == EINTR &&
             !stop_requested);

    if (n != (ssize_t)sizeof *alarm)
        return -1;

    if (kill(supervisor_pid, SIG_QC_ALARM) == -1)
        return -1;

    return 0;
}

/* Publish production statistics without blocking QC. */
static void publish_status(
    int *gui_fd,
    const GuiStatus *status)
{
    if (*gui_fd == -1) {

        *gui_fd = open(
            FIFO_GUI,
            O_WRONLY | O_NONBLOCK | O_CLOEXEC
        );

        if (*gui_fd == -1)
            return;
    }

    ssize_t n = write(
        *gui_fd,
        status,
        sizeof *status
    );

    if (n == (ssize_t)sizeof *status)
        return;

    /*
     * A slow GUI may miss a snapshot.
     * Quality monitoring must continue.
     */
    if (n < 0 &&
        (errno == EAGAIN ||
         errno == EWOULDBLOCK ||
         errno == EINTR))
        return;

    close(*gui_fd);

    *gui_fd = -1;
}

/* Monitor one completed production-stage operation. */
static int monitor_batch(
    const Batch *batch,
    const Config *cfg,
    PerformanceStats *stats,
    GuiStatus *status,
    int alarm_fd,
    pid_t supervisor_pid)
{
    AlarmMsg alarms[3];

    if (batch->stage < STAGE_RECEPTION ||
        batch->stage >= NUM_STAGES ||
        batch->id < 0) {

        fprintf(stderr,
                "[QC] Invalid batch received\n");

        return -1;
    }

    StageId stage = batch->stage;

    /*
     * These fields represent the latest monitored
     * stage operation, not live worker activity.
     */
    status->current_batch[stage] = batch->id;
    status->state[stage] = STATE_IDLE;

    /* Preserve the shared fault detection module. */
    int count = fault_detect(batch, cfg, alarms);

    if (count < 0) {

        fprintf(stderr,
                "[QC] Fault detection failed\n");

        return -1;
    }

    printf("[QC] Batch %d | %s | "
           "Temperature: %.1f C | "
           "Pressure: %.1f bar | "
           "Reported time: %d ms | %s\n",
           batch->id,
           stage_name(stage),
           batch->temp_c[stage],
           batch->pressure_bar[stage],
           batch->proc_time_ms[stage],
           count == 0 ? "NORMAL" : "ALARM");

    if (count > 0)
        status->state[stage] = STATE_ALARM;

    for (int i = 0; i < count; i++) {

        if (stop_requested)
            return 0;

        printf("[QC] ALARM | Batch %d | %s | "
               "%s | Value: %.2f\n",
               alarms[i].batch_id,
               stage_name(alarms[i].stage),
               alarm_name(alarms[i].type),
               alarms[i].value);

        /*
         * The supervisor remains responsible for
         * counting alarms and deciding when to stop.
         */
        if (send_alarm(
                alarm_fd,
                supervisor_pid,
                &alarms[i]) == -1) {

            if (stop_requested)
                return 0;

            perror("[QC] Alarm delivery failed");

            return -1;
        }

        if (status->alarms < INT_MAX)
            status->alarms++;

        /*
         * Publish the actual QC alarm after successful
         * delivery to the supervisor's alarm channel.
         *
         * This is observational telemetry, not another
         * fault detector or shutdown mechanism.
         */
        telemetry_emit_alarm(&alarms[i]);

        fflush(stdout);
    }

    /*
     * Preserve the shared performance module.
     * Only pressing-stage batches contribute
     * to completed production statistics.
     */
    int result = performance_record(stats, batch);

    if (result < 0) {

        fprintf(stderr,
                "[QC] Invalid performance data "
                "for batch %d\n",
                batch->id);

        return -1;
    }

    if (result == 1) {

        printf("[QC] PRODUCTION COMPLETE | "
               "Batch %d | Oil: %.2f kg | "
               "Latency: %.0f ms\n",
               batch->id,
               batch->oil_kg,
               batch->end_ms - batch->start_ms);
    }

    if (performance_update_gui(
            stats,
            now_ms(),
            status) == -1) {

        fprintf(stderr,
                "[QC] Cannot update production statistics\n");

        return -1;
    }

    fflush(stdout);

    return 0;
}

int main(int argc, char *argv[])
{
    Config cfg;
    GuiStatus status;
    PerformanceStats stats;

    int qc_fd = -1;
    int gui_fd = -1;
    int result = EXIT_SUCCESS;

    if (argc != 3) {

        fprintf(stderr,
                "Usage: %s <config_file> <alarm_fd>\n",
                argv[0]);

        return EXIT_FAILURE;
    }

    char *end;

    errno = 0;

    long fd_value = strtol(argv[2], &end, 10);

    if (errno != 0 ||
        end == argv[2] ||
        *end != '\0' ||
        fd_value < 0 ||
        fd_value > INT_MAX) {

        fprintf(stderr,
                "[QC] Invalid alarm descriptor\n");

        return EXIT_FAILURE;
    }

    int alarm_fd = (int)fd_value;

    if (fcntl(alarm_fd, F_GETFD) == -1) {

        perror("[QC] Invalid alarm descriptor");

        return EXIT_FAILURE;
    }

    pid_t supervisor_pid = getppid();

    if (supervisor_pid <= 1)
        return EXIT_FAILURE;

    if (setup_signals() == -1) {

        perror("[QC] Signal setup failed");

        return EXIT_FAILURE;
    }

    if (load_config(argv[1], &cfg) != 0)
        return EXIT_FAILURE;

    initialize_status(&status);

    if (performance_init(&stats, now_ms()) == -1)
        return EXIT_FAILURE;

    /*
     * Linux FIFO opened in read/write mode:
     * prevents premature EOF between stage writers.
     * The Supervisor controls the QC lifetime.
     */
    qc_fd = open(
        FIFO_QC,
        O_RDWR | O_NONBLOCK | O_CLOEXEC
    );

    if (qc_fd == -1) {

        perror("[QC] Cannot open QC FIFO");

        return EXIT_FAILURE;
    }

    printf("[QC] Asoura Quality Control started\n");

    printf("[QC] Monitoring all %d production stages\n",
           NUM_STAGES);

    printf("[QC] Configured alarm limit: %d\n",
           cfg.max_alarms);

    fflush(stdout);

    /*
     * NUM_STAGES identifies a system-level event
     * rather than one of the six production stages.
     */
    telemetry_emit_system(
        EVENT_PROCESS_READY,
        NUM_STAGES,
        0,
        "Quality Control ready"
    );

    publish_status(&gui_fd, &status);

    struct pollfd input = {

        .fd = qc_fd,
        .events = POLLIN
    };

    while (!stop_requested) {

        /* Drain mode is requested only after all production writers exited.
         * Therefore an empty FIFO now proves the production stream is drained. */
        int ready = poll(&input, 1, drain_requested ? 0 : 200);

        if (ready < 0) {

            if (errno == EINTR)
                continue;

            perror("[QC] Poll failed");

            result = EXIT_FAILURE;

            break;
        }

        if (ready == 0) {

            if (drain_requested) {
                printf("[QC] Final drain complete; acknowledging via alarm-pipe EOF\n");
                break;
            }

            performance_update_gui(
                &stats,
                now_ms(),
                &status
            );

            publish_status(&gui_fd, &status);

            continue;
        }

        if (input.revents &
            (POLLERR | POLLNVAL | POLLHUP)) {

            fprintf(stderr,
                    "[QC] FIFO communication failure\n");

            result = EXIT_FAILURE;

            break;
        }

        if (!(input.revents & POLLIN))
            continue;

        Batch batch;

        ssize_t n = read(
            qc_fd,
            &batch,
            sizeof batch
        );

        if (n < 0 &&
            (errno == EINTR ||
             errno == EAGAIN ||
             errno == EWOULDBLOCK))
            continue;

        if (n != (ssize_t)sizeof batch) {

            fprintf(stderr,
                    "[QC] Incomplete batch message\n");

            result = EXIT_FAILURE;

            break;
        }

        if (monitor_batch(
                &batch,
                &cfg,
                &stats,
                &status,
                alarm_fd,
                supervisor_pid) == -1) {

            result = EXIT_FAILURE;

            break;
        }

        publish_status(&gui_fd, &status);
    }

    /* Publish the final observed QC state. */
    for (int s = 0; s < NUM_STAGES; s++) {

        status.state[s] = STATE_STOPPED;
        status.current_batch[s] = -1;
    }

    performance_update_gui(
        &stats,
        now_ms(),
        &status
    );

    publish_status(&gui_fd, &status);

    printf("\n========== ASOURA QC SUMMARY ==========\n");

    printf(" Completed batches : %zu\n",
           stats.batches_done);

    printf(" Produced oil      : %.2f kg\n",
           stats.total_oil_kg);

    printf(" Average latency   : %.2f ms\n",
           performance_avg_latency_ms(&stats));

    printf(" Alarms reported   : %d\n",
           status.alarms);

    printf("=======================================\n");

    fflush(stdout);

    char exit_message[96];

    snprintf(
        exit_message,
        sizeof exit_message,
        "QC finished: %zu completed batches, %d alarms reported",
        stats.batches_done,
        status.alarms
    );

    telemetry_emit_system(
        EVENT_PROCESS_EXIT,
        NUM_STAGES,
        result,
        exit_message
    );

    telemetry_close();

    if (gui_fd != -1)
        close(gui_fd);

    close(qc_fd);
    close(alarm_fd);

    return result;
}
