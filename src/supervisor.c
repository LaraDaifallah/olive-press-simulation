/*
 * supervisor.c
 * Starts, monitors and safely shuts down the olive press processes.
 * Usage: ./supervisor <config_file> [bin_dir]
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <poll.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>

#include "common.h"
#include "utils.h"
#include "config.h"
#include "telemetry.h"
#include "faults.h"
#include "managed_shutdown.h"
#include "performance.h"

#define MAX_CHILDREN 32
#define MAX_CLEANERS 16
#define GRACE_MS 2000
#define QC_DRAIN_MS 5000

typedef struct {
    pid_t pid;
    char name[32];
    int alive;
    int status;
} Child;

static Child children[MAX_CHILDREN];
static int num_children = 0;

static int pipes[NUM_STAGES][2];
static int alarm_pipe[2];
static int ticket_pipe[2];   // supervisor gives reception one ticket per free place

static const char *prog_names[NUM_STAGES] = {
    "reception",
    "cleaning",
    "washing",
    "crushing",
    "malaxation",
    "pressing"
};

typedef enum {
    STOP_NONE = 0,
    STOP_DONE,
    STOP_USER,
    STOP_ALARMS,
    STOP_CHILD_FAILED,
    STOP_QC_DRAIN_FAILED,
    STOP_SHUTDOWN_FAILED
} StopReason;

static const char *stop_text[] = {
    "-",
    "all olives processed",
    "stopped by user (Ctrl+C)",
    "too many quality alarms",
    "a process died unexpectedly",
    "QC final drain failed or timed out",
    "child shutdown incomplete"
};

static volatile sig_atomic_t stop_reason = STOP_NONE;

static void on_sigint(int sig)
{
    (void) sig;
    if (stop_reason == STOP_NONE)
        stop_reason = STOP_USER;
}

// these two only wake up poll(), the loop then reads the pipes and reaps
static void wake_up(int sig)
{
    (void) sig;
}

static void catch_signal(int sig, void (*handler)(int))
{
    struct sigaction sa;

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = handler;
    sigfillset(&sa.sa_mask);
    sa.sa_flags = 0;

    if (sigaction(sig, &sa, NULL) == -1) {
        perror("sigaction");
        exit(4);
    }
}

static double t0;

static double monotonic_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0) return -1;
    return (double)ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

#define LOG(...) do { \
    printf("[%6.2fs] Supervisor: ", (now_ms() - t0) / 1000.0); \
    printf(__VA_ARGS__); \
    printf("\n"); \
    fflush(stdout); \
} while (0)

// Validate process limits before starting any children.
static int validate_process_limits(const Config *cfg)
{
    int total = 2; // QC and GUI

    if (cfg->workers[STAGE_RECEPTION] != 1) {
        fprintf(stderr,
                "Supervisor: exactly one Reception worker is required\n");
        return -1;
    }

    if (cfg->workers[STAGE_CLEANING] > MAX_CLEANERS) {
        fprintf(stderr,
                "Supervisor: maximum Cleaning workers is %d\n",
                MAX_CLEANERS);
        return -1;
    }

    for (int s = 0; s < NUM_STAGES; s++) {

        if (cfg->workers[s] < 1 ||
            cfg->workers[s] > MAX_CHILDREN - total) {

            fprintf(stderr,
                    "Supervisor: invalid worker count or child process limit exceeded\n");
            return -1;
        }

        total += cfg->workers[s];
    }

    return 0;
}

// Close all pipe ends except those required by the process.
static void close_pipes_except(int keep1, int keep2)
{
    int s, e;

    for (s = 0; s < NUM_STAGES; s++)
        for (e = 0; e < 2; e++)
            if (pipes[s][e] != keep1 &&
                pipes[s][e] != keep2)
                close(pipes[s][e]);

    for (e = 0; e < 2; e++)
        if (alarm_pipe[e] != keep1 &&
            alarm_pipe[e] != keep2)
            close(alarm_pipe[e]);
}

static void remove_fifos(void);

static void make_fifo(const char *path)
{
    unlink(path);

    if (mkfifo(path, 0666) == -1) {
        perror(path);
        remove_fifos();
        exit(5);
    }
}

static void remove_fifos(void)
{
    unlink(FIFO_QC);
    unlink(FIFO_GUI);
    unlink(FIFO_TELEMETRY);
}

// let reception put one more batch on the belt
static void give_ticket(void)
{
    // reception may be gone already, then the ticket is not needed
    if (write(ticket_pipe[1], "t", 1) == -1 && errno != EPIPE)
        perror("ticket");
}

// Start a child with a variable-length argument list.
static pid_t start_child_args(const char *name,
                              const char *bin_dir,
                              const char *prog,
                              int keep1,
                              int keep2,
                              char *const child_argv[])
{
    char path[256];
    pid_t pid;

    if (num_children == MAX_CHILDREN) {
        fprintf(stderr,
                "Supervisor: too many processes\n");
        exit(6);
    }

    snprintf(path, sizeof path, "%s/%s", bin_dir, prog);

    fflush(stdout);

    pid = fork();

    if (pid == -1) {
        perror("fork");
        exit(2);
    }

    if (pid == 0) {

        signal(SIGINT, SIG_IGN);

        close_pipes_except(keep1, keep2);

        execv(path, child_argv);

        perror("exec failure");
        _exit(127);
    }

    children[num_children].pid = pid;
    children[num_children].alive = 1;

    snprintf(children[num_children].name,
             sizeof children[0].name,
             "%s", name);

    num_children++;

    LOG("started %-12s PID %d", name, pid);

    return pid;
}

// Standard launcher for stages, QC and GUI.
static pid_t start_child(const char *name,
                         const char *bin_dir,
                         const char *prog,
                         const char *cfg_file,
                         int keep1,
                         int keep2,
                         const char *arg2,
                         const char *arg3)
{
    char *args[5];
    int n = 0;

    args[n++] = (char *) prog;
    args[n++] = (char *) cfg_file;

    if (arg2 != NULL)
        args[n++] = (char *) arg2;

    if (arg3 != NULL)
        args[n++] = (char *) arg3;

    args[n] = NULL;

    return start_child_args(
        name,
        bin_dir,
        prog,
        keep1,
        keep2,
        args
    );
}

// Reception receives the PID of every Cleaning worker.
static pid_t start_reception(const char *bin_dir,
                             const char *cfg_file,
                             int out_fd,
                             int ticket_fd,
                             const pid_t cleaners[],
                             int num_cleaners)
{
    char out_str[16];
    char ticket_str[16];
    char pid_strings[MAX_CLEANERS][32];

    char *args[MAX_CLEANERS + 5];

    int n = 0;

    snprintf(out_str, sizeof out_str, "%d", out_fd);
    snprintf(ticket_str, sizeof ticket_str, "%d", ticket_fd);

    args[n++] = "reception";
    args[n++] = (char *) cfg_file;
    args[n++] = out_str;
    args[n++] = ticket_str;

    for (int i = 0; i < num_cleaners; i++) {

        snprintf(pid_strings[i],
                 sizeof pid_strings[i],
                 "%ld",
                 (long) cleaners[i]);

        args[n++] = pid_strings[i];
    }

    args[n] = NULL;

    return start_child_args(
        "reception",
        bin_dir,
        "reception",
        out_fd,
        -1,
        args
    );
}

static Child *find_child(pid_t pid)
{
    int i;

    for (i = 0; i < num_children; i++)
        if (children[i].pid == pid)
            return &children[i];

    return NULL;
}

static int count_alive(void)
{
    int i, n = 0;

    for (i = 0; i < num_children; i++)
        n += children[i].alive && strcmp(children[i].name, "gui") != 0;

    return n;
}

// Reap finished children without blocking.
static int reap_children(int shutting_down)
{
    int status, failed = 0;
    pid_t pid;

    while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {

        Child *c = find_child(pid);

        if (c == NULL)
            continue;

        c->alive = 0;
        c->status = status;

        if (WIFEXITED(status) &&
            WEXITSTATUS(status) == 0) {

            LOG("%-12s finished normally", c->name);

        } else if (WIFEXITED(status)) {

            LOG("%-12s exited with error code %d",
                c->name, WEXITSTATUS(status));

            failed = 1;

        } else if (WIFSIGNALED(status)) {

            if (shutting_down &&
                (WTERMSIG(status) == SIG_SHUTDOWN ||
                 WTERMSIG(status) == SIGKILL)) {

                LOG("%-12s stopped", c->name);

            } else {

                LOG("%-12s was killed by signal %d",
                    c->name, WTERMSIG(status));

                failed = 1;
            }
        }
    }

    return failed;
}

// Graceful shutdown followed by forced termination if needed.
static int shutdown_children(void)
{
    ShutdownChild owned[MAX_CHILDREN] = {0};
    int map[MAX_CHILDREN], count = 0;
    for (int i = 0; i < num_children; i++) {
        if (strcmp(children[i].name, "gui") == 0) continue;
        map[count] = i;
        owned[count].pid = children[i].pid;
        owned[count].reaped = !children[i].alive;
        owned[count].status = children[i].status;
        count++;
    }
    // Normal event-loop reaping is over; only the helper owns waitpid now.
    int result = managed_shutdown(owned, (size_t)count, GRACE_MS, GRACE_MS);
    for (int j = 0; j < count; j++) {
        Child *c = &children[map[j]];
        c->alive = !owned[j].reaped;
        c->status = owned[j].status;
        if (owned[j].kill_sent) LOG("%-12s needed SIGKILL", c->name);
        if (!owned[j].reaped) LOG("%-12s remains unresolved, error=%d", c->name, owned[j].error);
    }
    return result;
}

static int production_alive(void)
{
    for (int i = 0; i < num_children; i++)
        if (children[i].alive && strcmp(children[i].name, "qc") != 0 &&
            strcmp(children[i].name, "gui") != 0) return 1;
    return 0;
}

/* Retain partial records on each nonblocking stream between poll iterations.
 * 1=record, 0=not ready, 2=clean EOF, -1=error/truncated EOF. */
static int read_record(int fd, void *record, size_t size, size_t *used)
{
    while (*used < size) {
        ssize_t n = read(fd, (char *)record + *used, size - *used);
        if (n > 0) *used += (size_t)n;
        else if (n == 0) return *used == 0 ? 2 : -1;
        else if (errno == EINTR) continue;
        else if (errno == EAGAIN || errno == EWOULDBLOCK) return 0;
        else return -1;
    }
    *used = 0;
    return 1;
}

int main(int argc, char *argv[])
{
    Config cfg;

    const char *cfg_file, *bin_dir;

    char in_str[16];
    char out_str[16];
    char name[32];

    pid_t cleaning_pids[MAX_CLEANERS];
    int num_cleaners = 0;

    int s, w;

    Batch b;

    PerformanceStats stats;
    FaultPolicy policy;

    int alarms_per_stage[NUM_STAGES] = { 0 };

    AlarmMsg pending_alarm;
    size_t batch_bytes = 0, alarm_bytes = 0;
    int production_eof = 0, drain_requested = 0, qc_eof = 0;
    double drain_deadline = 0, production_end_ms = 0;

    if (argc < 2 || argc > 3) {

        fprintf(stderr,
                "Usage: %s <config_file> [bin_dir]\n",
                argv[0]);

        return EXIT_FAILURE;
    }

    cfg_file = argv[1];
    bin_dir = (argc == 3) ? argv[2] : ".";

    t0 = now_ms();

    // Use the actual shared configuration parser.
    if (load_config(cfg_file, &cfg) != 0) {

        fprintf(stderr,
                "Supervisor: failed to load config: %s\n",
                cfg_file);

        return EXIT_FAILURE;
    }

    if (validate_process_limits(&cfg) != 0)
        return EXIT_FAILURE;

    if (fault_policy_init(&policy, cfg.max_alarms) < 0 ||
        performance_init(&stats, t0) < 0) {
        fprintf(stderr, "Supervisor: invalid alarm policy or timing\n");
        return EXIT_FAILURE;
    }

    LOG("PID %d, config = %s", getpid(), cfg_file);

    // show what was read so a config change is easy to check
    LOG("workers: reception %d, cleaning %d, washing %d, crushing %d, "
        "malaxation %d, pressing %d",
        cfg.workers[STAGE_RECEPTION], cfg.workers[STAGE_CLEANING],
        cfg.workers[STAGE_WASHING], cfg.workers[STAGE_CRUSHING],
        cfg.workers[STAGE_MALAXATION], cfg.workers[STAGE_PRESSING]);
    LOG("containers: %d, batches inside the press at once: %d",
        cfg.num_containers, cfg.max_in_flight);

    // Install signal handlers before creating children.
    signal(SIGPIPE, SIG_IGN);
    catch_signal(SIGINT, on_sigint);
    catch_signal(SIG_QC_ALARM, wake_up);
    catch_signal(SIGCHLD, wake_up);

    // Create pipeline communication channels.
    for (s = 0; s < NUM_STAGES; s++)
        if (pipe(pipes[s]) == -1) {

            perror("pipe");
            exit(3);
        }

    if (pipe(alarm_pipe) == -1) {

        perror("pipe");
        exit(3);
    }

    make_fifo(FIFO_QC);
    make_fifo(FIFO_GUI);
    make_fifo(FIFO_TELEMETRY);

    // Start monitoring processes first.
    snprintf(out_str,
             sizeof out_str,
             "%d",
             alarm_pipe[1]);

    pid_t qc_pid = start_child(
        "qc",
        bin_dir,
        "qc",
        cfg_file,
        alarm_pipe[1],
        -1,
        out_str,
        NULL
    );

    start_child(
        "gui",
        bin_dir,
        "gui",
        cfg_file,
        -1,
        -1,
        NULL,
        NULL
    );

    // Start actual stage processes in reverse pipeline order.
    for (s = STAGE_PRESSING;
         s >= STAGE_CLEANING;
         s--) {

        int in_fd = pipes[s - 1][0];
        int out_fd = pipes[s][1];

        snprintf(in_str,
                 sizeof in_str,
                 "%d",
                 in_fd);

        snprintf(out_str,
                 sizeof out_str,
                 "%d",
                 out_fd);

        for (w = 1; w <= cfg.workers[s]; w++) {

            if (cfg.workers[s] > 1)

                snprintf(name,
                         sizeof name,
                         "%s#%d",
                         prog_names[s],
                         w);

            else

                snprintf(name,
                         sizeof name,
                         "%s",
                         prog_names[s]);

            pid_t pid = start_child(
                name,
                bin_dir,
                prog_names[s],
                cfg_file,
                in_fd,
                out_fd,
                in_str,
                out_str
            );

            // Store every Cleaning PID for belt synchronization.
            if (s == STAGE_CLEANING)
                cleaning_pids[num_cleaners++] = pid;
        }
    }

    // tickets are made after the stages so only reception gets the read end
    if (pipe(ticket_pipe) == -1) {

        perror("pipe");
        exit(3);
    }

    // reception must not keep the write end, it would give itself tickets
    if (fcntl(ticket_pipe[1], F_SETFD, FD_CLOEXEC) == -1 ||
        fcntl(ticket_pipe[1], F_SETFL, O_NONBLOCK) == -1) {

        perror("fcntl ticket pipe");
        exit(3);
    }

    // one ticket for every place in the press
    for (int t = 0; t < cfg.max_in_flight; t++)
        give_ticket();

    // Start Reception with all Cleaning worker PIDs.
    start_reception(
        bin_dir,
        cfg_file,
        pipes[STAGE_RECEPTION][1],
        ticket_pipe[0],
        cleaning_pids,
        num_cleaners
    );

    close(ticket_pipe[0]);

    // Keep only the final production pipe and QC alarm pipe.
    close_pipes_except(
        pipes[STAGE_PRESSING][0],
        alarm_pipe[0]
    );

    if (fcntl(alarm_pipe[0], F_SETFL, O_NONBLOCK) == -1 ||
        fcntl(pipes[STAGE_PRESSING][0], F_SETFL, O_NONBLOCK) == -1) {
        perror("fcntl alarm pipe");
        stop_reason = STOP_CHILD_FAILED;
    }

    telemetry_emit_system(EVENT_PROCESS_READY, NUM_STAGES, 0,
                          "Supervisor ready");

    double next_status_ms = now_ms() + 1000.0;

    struct pollfd inputs[2] = {
        { .fd = alarm_pipe[0], .events = POLLIN },
        { .fd = pipes[STAGE_PRESSING][0], .events = POLLIN }
    };

    /* Poll both channels; signals are notifications, not alarm counts. */
    while (stop_reason == STOP_NONE) {
        int ready = poll(inputs, 2, 100);
        if (ready < 0 && errno != EINTR) {
            perror("poll");
            if (stop_reason == STOP_NONE)
                stop_reason = STOP_CHILD_FAILED;
            break;
        }
        if (stop_reason != STOP_NONE)
            break;

        if (now_ms() >= next_status_ms) {
            telemetry_emit_system(EVENT_PROCESS_READY, NUM_STAGES, 0,
                                  "Supervisor running");
            next_status_ms = now_ms() + 1000.0;
        }

        if (!qc_eof) {
            int record;
            while ((record = read_record(alarm_pipe[0], &pending_alarm,
                                          sizeof pending_alarm, &alarm_bytes)) == 1) {
                FaultAction action = fault_policy_alarm(&policy, &pending_alarm);
                if (action == FAULT_DUPLICATE) {
                    LOG("duplicate alarm ignored: batch=%d stage=%d type=%d",
                        pending_alarm.batch_id, pending_alarm.stage, pending_alarm.type);
                    continue;
                }
                if (policy.reason != FAULT_REASON_INVALID_EVENT &&
                    policy.reason != FAULT_REASON_HISTORY_FULL) {
                    alarms_per_stage[pending_alarm.stage]++;
                    LOG("ALARM %zu/%d: batch %d, %s, type %d, value %.1f",
                        policy.unique_alarms, cfg.max_alarms, pending_alarm.batch_id,
                        stage_name(pending_alarm.stage), pending_alarm.type, pending_alarm.value);
                }
                if (action == FAULT_REQUEST_SHUTDOWN) {
                    LOG("fault policy: %s", fault_policy_reason(policy.reason));
                    if (stop_reason == STOP_NONE) stop_reason = STOP_ALARMS;
                    break;
                }
            }
            if (record == -1 && stop_reason == STOP_NONE) {
                LOG("alarm stream error or truncated message");
                stop_reason = STOP_CHILD_FAILED;
            } else if (record == 2) {
                qc_eof = 1;
                inputs[0].fd = -1;
                if (!drain_requested && stop_reason == STOP_NONE) {
                    LOG("QC alarm channel closed before a drain request");
                    stop_reason = STOP_CHILD_FAILED;
                }
            }
        }

        if (reap_children(0) && stop_reason == STOP_NONE)
            stop_reason = STOP_CHILD_FAILED;

        if (stop_reason != STOP_NONE)
            break;

        if (ready > 0 && (inputs[1].revents & (POLLIN | POLLHUP))) {
            int record = read_record(inputs[1].fd, &b, sizeof b, &batch_bytes);
            if (record == 1) {
                if (performance_record(&stats, &b) != 1) {
                    LOG("invalid completed-batch metrics");
                    stop_reason = STOP_CHILD_FAILED;
                    break;
                }
                LOG("batch %2d finished, oil = %.2f kg, latency = %.0f ms",
                    b.id, b.oil_kg, b.end_ms - b.start_ms);
                give_ticket();   // a place in the press is free again
            } else if (record == 2) {
                production_eof = 1;
                production_end_ms = now_ms();
                inputs[1].fd = -1;
                double current = monotonic_ms();
                if (current < 0) stop_reason = STOP_QC_DRAIN_FAILED;
                else drain_deadline = current + QC_DRAIN_MS;
            } else if (record == -1) {
                LOG("completion stream error or truncated message");
                stop_reason = STOP_CHILD_FAILED;
            }
        }
        /* Every stage must have exited: no writer can add a later QC record. */
        if (production_eof && stop_reason == STOP_NONE) {
            Child *qc_child = find_child(qc_pid);
            if (!drain_requested && !production_alive()) {
                if (!qc_child || !qc_child->alive || kill(qc_pid, SIG_QC_DRAIN) < 0) {
                    stop_reason = STOP_QC_DRAIN_FAILED;
                } else {
                    drain_requested = 1;
                    LOG("production writers finished; requesting final QC drain");
                }
            }
            if (drain_requested && qc_eof && qc_child && !qc_child->alive &&
                WIFEXITED(qc_child->status) && WEXITSTATUS(qc_child->status) == 0) {
                LOG("QC drain acknowledged: alarm pipe EOF and clean QC exit");
                stop_reason = STOP_DONE;
            } else if (stop_reason == STOP_NONE) {
                double current = monotonic_ms();
                if (current < 0 || current >= drain_deadline) {
                    LOG("timed out waiting for final QC drain");
                    stop_reason = STOP_QC_DRAIN_FAILED;
                }
            }
        }
        if (ready > 0 && ((inputs[0].revents | inputs[1].revents) &
                          (POLLERR | POLLNVAL))) {
            if (stop_reason == STOP_NONE)
                stop_reason = STOP_CHILD_FAILED;
        }
    }

    if (stop_reason == STOP_DONE && reap_children(0))
        stop_reason = STOP_CHILD_FAILED;

    double report_end_ms = production_end_ms > 0 ? production_end_ms : now_ms();
    if (policy.state == FAULT_RUNNING) fault_policy_stop(&policy);

    LOG("stopping: %s", stop_text[stop_reason]);
    char stop_message[96];
    snprintf(stop_message, sizeof stop_message, "%s; alarms=%zu",
             stop_text[stop_reason], policy.unique_alarms);
    telemetry_emit_system(EVENT_SYSTEM_STOPPING, NUM_STAGES,
                          stop_reason, stop_message);

    int shutdown_result = shutdown_children();
    if (shutdown_result != 0) {
        stop_reason = STOP_SHUTDOWN_FAILED;
        snprintf(stop_message, sizeof stop_message, "%s", stop_text[stop_reason]);
    } else {
        fault_policy_mark_stopped(&policy);
    }

    telemetry_emit_system(EVENT_SYSTEM_FINISHED, NUM_STAGES,
                          stop_reason, stop_message);
    telemetry_close();

    close(pipes[STAGE_PRESSING][0]);
    close(alarm_pipe[0]);
    close(ticket_pipe[1]);

    // Final report based on actual simulation results.
    printf("\n============== OLIVE PRESS REPORT ==============\n");

    printf(" Stop reason      : %s\n",
           stop_text[stop_reason]);

    printf(" Running time     : %.1f s\n",
           (report_end_ms - t0) / 1000.0);

    printf(" Batches finished : %zu\n", stats.batches_done);

    printf(" Olive oil        : %.2f kg\n",
           stats.total_oil_kg);

    printf(" Avg latency      : %.0f ms per batch\n", performance_avg_latency_ms(&stats));
    printf(" Throughput       : %.2f batches/min\n",
           performance_throughput_per_min(&stats, report_end_ms));
    printf(" Children alive   : %d (excluding final dashboard)\n", count_alive());

    printf(" Quality alarms   : %zu", policy.unique_alarms);

    for (s = 0; s < NUM_STAGES; s++)

        if (alarms_per_stage[s])

            printf("  [%s: %d]",
                   stage_name(s),
                   alarms_per_stage[s]);

    printf("\n================================================\n");

    fflush(stdout);

    /* Production has stopped. Keep the dashboard available for review. */
    for (int i = 0; i < num_children; i++) {
        if (children[i].alive && strcmp(children[i].name, "gui") == 0) {
            LOG("Production stopped. Close the dashboard to return to the shell.");
            int status;
            pid_t result;
            do {
                result = waitpid(children[i].pid, &status, 0);
            } while (result < 0 && errno == EINTR);
            children[i].alive = 0;
        }
    }

    remove_fifos();

    return (stop_reason == STOP_DONE ||
            stop_reason == STOP_USER) ? 0 : 1;
}
