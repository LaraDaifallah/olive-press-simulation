/*
 * reception.c - Asoura reception process
 *
 * Handles olive containers, conveyor belt, container sensor,
 * batch production and live telemetry.
 *
 * Usage:
 * ./reception <config_file> <out_fd> <ticket_fd> <cleaning_pid> [more cleaning pids]
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <signal.h>

#include "stage_runner.h"
#include "stages.h"
#include "config.h"
#include "utils.h"
#include "faults.h"
#include "telemetry.h"

#define ME STAGE_RECEPTION
#define MAX_CLEANERS 16

static pid_t cleaners[MAX_CLEANERS];
static int num_cleaners = 0;

/* Send a belt signal to every Cleaning worker. */
static void tell_cleaning(int sig)
{
    for (int i = 0; i < num_cleaners; i++) {

        if (kill(cleaners[i], sig) == -1)

            stage_log(ME,
                      "warning: cannot signal Cleaning pid %d (%s)",
                      (int) cleaners[i], strerror(errno));
    }
}

// wait for a free place in the press before taking more olives
static int wait_ticket(int fd)
{
    char t;

    while (!stage_should_stop()) {

        ssize_t n = read(fd, &t, 1);

        if (n == 1)
            return 1;       // got a ticket

        if (n == 0)
            return 0;       // supervisor closed the tickets

        if (errno != EINTR)
            return 0;       // real error
    }

    return 0;
}

int main(int argc, char *argv[])
{
    Config cfg;
    Container cont;
    Batch b;

    if (argc < 5) {

        fprintf(stderr,
                "usage: %s <config_file> <out_fd> <ticket_fd> "
                "<cleaning_pid> [pid ...]\n",
                argv[0]);

        return 1;
    }

    stage_process_init(ME);

    signal(SIGPIPE, SIG_IGN);

    if (load_config(argv[1], &cfg) == -1)
        return 1;

    int out_fd = atoi(argv[2]);
    int ticket_fd = atoi(argv[3]);

    for (int i = 4;
         i < argc && num_cleaners < MAX_CLEANERS;
         i++) {

        long pid = strtol(argv[i], NULL, 10);

        /* Never signal an invalid PID or a process group. */
        if (pid <= 0) {

            stage_log(ME,
                      "error: bad cleaning pid '%s'",
                      argv[i]);

            return 1;
        }

        cleaners[num_cleaners++] = (pid_t) pid;
    }

    int qc_fd = qc_open(ME);

    int batch_id = 0;
    int batches_sent = 0;
    int status = 0;

    int belt_running = 0;
    int containers_emptied = 0;

    stage_log(ME,
              "ready: %d containers, %d Cleaning worker(s)",
              cfg.num_containers, num_cleaners);

    telemetry_emit_system(
        EVENT_PROCESS_READY,
        ME,
        0,
        "Reception process ready"
    );

    for (int k = 0;
         k < cfg.num_containers && !stage_should_stop();
         k++) {

        /* Preserve the original container initialization. */
        container_init(&cont, k, &cfg);

        float container_initial_kg = cont.remaining_kg;

        /* Publish the actual loaded container. */
        telemetry_emit_container(
            EVENT_CONTAINER_LOADED,
            &cont,
            container_initial_kg
        );

        stage_log(ME,
                  "container %d loaded: %.1f kg",
                  k, cont.remaining_kg);

        /* Resume only after the new container is loaded. */
        if (k > 0)
            tell_cleaning(SIG_BELT_RESUME);

        belt_running = 1;

        telemetry_emit(
            EVENT_BELT_RESUME,
            ME,
            NULL
        );

        stage_log(ME,
                  "belt ROTATING, container %d",
                  k);

        /* Process batches while the container contains olives. */
        while (!stage_should_stop() &&
               cont.remaining_kg > 0.0f) {

            // the belt waits here when the press is full
            if (!wait_ticket(ticket_fd))
                break;

            memset(&b, 0, sizeof b);

            b.id = batch_id;
            b.container_id = k;
            b.stage = ME;

            telemetry_emit(
                EVENT_STAGE_START,
                ME,
                &b
            );

            /* Execute the original reception logic. */
            if (!stage_reception(&cont, &b, batch_id, &cfg)) {

                telemetry_emit(
                    EVENT_BATCH_DROPPED,
                    ME,
                    &b
                );

                if (cont.remaining_kg > 0.0f &&
                    !stage_should_stop()) {

                    stage_log(
                        ME,
                        "error: reception failed before container was empty"
                    );

                    status = 1;
                    goto end;
                }

                break;
            }

            /*
             * Publish the actual remaining container mass,
             * including batches removed before a shutdown.
             */
            telemetry_emit_container(
                EVENT_CONTAINER_UPDATED,
                &cont,
                container_initial_kg
            );

            if (stage_should_stop()) {

                telemetry_emit(
                    EVENT_BATCH_DROPPED,
                    ME,
                    &b
                );

                break;
            }

            /* Preserve the shared fault injection logic. */
            int fault_result = fault_maybe_inject(&b, &cfg);

            if (fault_result < 0) {

                stage_log(ME,
                          "error: fault injection failed for batch %d",
                          b.id);

                telemetry_emit(
                    EVENT_BATCH_DROPPED,
                    ME,
                    &b
                );

                status = 1;
                goto end;
            }

            if (fault_result == 1) {

                stage_log(ME,
                          "FAULT INJECTED: batch %d, "
                          "temperature=%.1f C, pressure=%.1f bar, "
                          "reported time=%d ms",
                          b.id,
                          b.temp_c[ME],
                          b.pressure_bar[ME],
                          b.proc_time_ms[ME]);
            }

            /* Publish actual completed stage measurements. */
            telemetry_emit(
                EVENT_STAGE_END,
                ME,
                &b
            );

            batch_id++;

            /* Send actual readings to Quality Control. */
            qc_send(&qc_fd, &b, ME);

            /* Transfer the batch to the Cleaning process. */
            if (write_batch(out_fd, &b) == -1) {

                stage_log(ME,
                          "Cleaning is gone (%s), stopping",
                          strerror(errno));

                telemetry_emit(
                    EVENT_BATCH_DROPPED,
                    ME,
                    &b
                );

                status = 1;
                goto end;
            }

            batches_sent++;

            /*
             * A transfer event is published only after
             * a successful write to the production pipe.
             */
            telemetry_emit(
                EVENT_BATCH_SENT,
                ME,
                &b
            );

            stage_log(ME,
                      "batch %3d on the belt: %.2f kg "
                      "(container %d, %.1f kg left)",
                      b.id,
                      b.initial_kg,
                      k,
                      cont.remaining_kg);
        }

        if (cont.remaining_kg <= 0.0f) {

            containers_emptied++;

            telemetry_emit_container(
                EVENT_CONTAINER_EMPTY,
                &cont,
                container_initial_kg
            );

            stage_log(ME,
                      "sensor: container %d EMPTY",
                      k);
        }

        if (stage_should_stop())
            break;

        /* Stop the belt after the current container is empty. */
        belt_running = 0;

        if (k < cfg.num_containers - 1) {

            tell_cleaning(SIG_BELT_STOP);

            telemetry_emit(
                EVENT_BELT_STOP,
                ME,
                NULL
            );

            stage_log(ME,
                      "belt STOPPED, swapping container "
                      "(SIG_BELT_STOP sent)");

            /* Preserve the configured container swap delay. */
            usleep((useconds_t)
                   rand_int(cfg.stage_time_ms[ME]) * 1000);

            if (stage_should_stop())
                break;

            /*
             * Cleaning resumes at the beginning of the next
             * iteration, after the new container is loaded.
             */

        } else {

            /*
             * Final container exhausted.
             * No more incoming olives.
             * Preserve downstream draining of existing batches.
             */
            telemetry_emit(
                EVENT_BELT_STOP,
                ME,
                NULL
            );

            stage_log(ME,
                      "belt STOPPED, final container empty");
        }
    }

end:

    if (belt_running) {

        telemetry_emit(
            EVENT_BELT_STOP,
            ME,
            NULL
        );
    }

    if (stage_should_stop()) {

        stage_log(ME,
                  "SIG_SHUTDOWN received, exiting");

    } else if (status == 0) {

        stage_log(ME,
                  "all containers empty, "
                  "closing the belt pipe (EOF)");
    }

    close(out_fd);
    close(ticket_fd);

    if (qc_fd != -1)
        close(qc_fd);

    char exit_message[96];

    snprintf(
        exit_message,
        sizeof exit_message,
        "Reception finished: %d batches sent, %d/%d containers emptied",
        batches_sent,
        containers_emptied,
        cfg.num_containers
    );

    telemetry_emit_system(
        EVENT_PROCESS_EXIT,
        ME,
        status,
        exit_message
    );

    telemetry_close();

    stage_log(ME,
              "finished, %d batches sent, "
              "%d/%d containers emptied",
              batches_sent,
              containers_emptied,
              cfg.num_containers);

    return status;
}