// reception.c - containers, belt and sensor.
// ./reception <config_file> <out_fd> <cleaning_pid> [more cleaning pids]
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

#define ME STAGE_RECEPTION
#define MAX_CLEANERS 16

static pid_t cleaners[MAX_CLEANERS];
static int num_cleaners = 0;

// Sends a belt signal to every Cleaning worker.
static void tell_cleaning(int sig)
{
    for (int i = 0; i < num_cleaners; i++) {
        if (kill(cleaners[i], sig) == -1)
            stage_log(ME, "warning: cannot signal Cleaning pid %d (%s)",
                      (int) cleaners[i], strerror(errno));
    }
}

int main(int argc, char *argv[])
{
    Config cfg;
    Container cont;
    Batch b;

    if (argc < 4) {
        fprintf(stderr, "usage: %s <config_file> <out_fd> <cleaning_pid> [pid ...]\n",
                argv[0]);
        return 1;
    }

    stage_process_init(ME);
    if (load_config(argv[1], &cfg) == -1)
        return 1;

    int out_fd = atoi(argv[2]);

    for (int i = 3; i < argc && num_cleaners < MAX_CLEANERS; i++) {
        long pid = strtol(argv[i], NULL, 10);
        // pid <= 0 is dangerous: kill(0, sig) would signal the whole group
        if (pid <= 0) {
            stage_log(ME, "error: bad cleaning pid '%s'", argv[i]);
            return 1;
        }
        cleaners[num_cleaners++] = (pid_t) pid;
    }

    int qc_fd = qc_open(ME);
    int batch_id = 0;
    int status = 0;

    stage_log(ME, "ready: %d containers, %d Cleaning worker(s)",
              cfg.num_containers, num_cleaners);

    for (int k = 0; k < cfg.num_containers && !stage_should_stop(); k++) {
        container_init(&cont, k, &cfg);
        stage_log(ME, "container %d loaded: %.1f kg, belt rotating", k, cont.remaining_kg);

        // belt: one chunk per batch until the sensor says "empty"
        while (!stage_should_stop() && stage_reception(&cont, &b, batch_id, &cfg)) {
            if (stage_should_stop())
                break; // SIGTERM during the belt move
            batch_id++;
            qc_send(&qc_fd, &b, ME);
            if (write_batch(out_fd, &b) == -1) {
                stage_log(ME, "Cleaning is gone (%s), stopping", strerror(errno));
                status = 1;
                goto end;
            }
            stage_log(ME, "batch %3d on the belt: %.2f kg (container %d, %.1f kg left)",
                      b.id, b.initial_kg, k, cont.remaining_kg);
        }
        if (stage_should_stop())
            break;

        stage_log(ME, "sensor: container %d EMPTY", k);

        if (k < cfg.num_containers - 1) {
            // belt stops while the next container is put in place
            tell_cleaning(SIG_BELT_STOP);
            stage_log(ME, "belt STOPPED, swapping container (SIG_BELT_STOP sent)");
            // swap time uses RECEPTION_TIME_MS
            usleep((useconds_t) rand_int(cfg.stage_time_ms[ME]) * 1000);
            tell_cleaning(SIG_BELT_RESUME);
            stage_log(ME, "belt RESUMED (SIG_BELT_RESUME sent)");
        }
    }

end:
    if (stage_should_stop())
        stage_log(ME, "SIG_SHUTDOWN received, exiting");
    else if (status == 0)
        stage_log(ME, "all containers empty, closing the belt pipe (EOF)");

    close(out_fd); // -> Cleaning gets EOF, the pipeline drains
    if (qc_fd != -1)
        close(qc_fd);
    stage_log(ME, "finished, %d batches sent", batch_id);
    return status;
}
