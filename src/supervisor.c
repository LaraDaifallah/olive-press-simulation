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
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>

#include "common.h"
#include "utils.h"
#include "config.h"
#include "telemetry.h"

#define MAX_CHILDREN 32
#define MAX_CLEANERS 16
#define GRACE_MS 2000

typedef struct {
    pid_t pid;
    char name[32];
    int alive;
} Child;

static Child children[MAX_CHILDREN];
static int num_children = 0;

static int pipes[NUM_STAGES][2];
static int alarm_pipe[2];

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
    STOP_TIME,
    STOP_ALARMS,
    STOP_CHILD_FAILED
} StopReason;

static const char *stop_text[] = {
    "-",
    "all olives processed",
    "stopped by user (Ctrl+C)",
    "simulation time is over",
    "too many quality alarms",
    "a process died unexpectedly"
};

static volatile sig_atomic_t stop_reason = STOP_NONE;
static volatile sig_atomic_t alarm_flag = 0;
static volatile sig_atomic_t child_flag = 0;

static void on_sigint(int sig)
{
    (void) sig;
    if (stop_reason == STOP_NONE)
        stop_reason = STOP_USER;
}

static void on_sigalrm(int sig)
{
    (void) sig;
    if (stop_reason == STOP_NONE)
        stop_reason = STOP_TIME;
}

static void on_qc_alarm(int sig)
{
    (void) sig;
    alarm_flag = 1;
}

static void on_sigchld(int sig)
{
    (void) sig;
    child_flag = 1;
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
                             const pid_t cleaners[],
                             int num_cleaners)
{
    char out_str[16];
    char pid_strings[MAX_CLEANERS][32];

    char *args[MAX_CLEANERS + 4];

    int n = 0;

    snprintf(out_str, sizeof out_str, "%d", out_fd);

    args[n++] = "reception";
    args[n++] = (char *) cfg_file;
    args[n++] = out_str;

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
static void shutdown_children(void)
{
    int i;
    double deadline;

    for (i = 0; i < num_children; i++)
        if (children[i].alive && strcmp(children[i].name, "gui") != 0)
            kill(children[i].pid, SIG_SHUTDOWN);

    deadline = now_ms() + GRACE_MS;

    while (count_alive() > 0 &&
           now_ms() < deadline) {

        reap_children(1);
        usleep(50000);
    }

    for (i = 0; i < num_children; i++)
        if (children[i].alive && strcmp(children[i].name, "gui") != 0) {

            LOG("%-12s did not stop, sending SIGKILL",
                children[i].name);

            kill(children[i].pid, SIGKILL);
        }

    while (count_alive() > 0) {

        reap_children(1);
        usleep(10000);
    }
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

    int batches_done = 0;
    int total_alarms = 0;

    int alarms_per_stage[NUM_STAGES] = { 0 };

    float total_oil = 0;
    float total_latency = 0;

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

    LOG("PID %d, config = %s", getpid(), cfg_file);

    // Install signal handlers before creating children.
    signal(SIGPIPE, SIG_IGN);
    catch_signal(SIGINT, on_sigint);
    catch_signal(SIGALRM, on_sigalrm);
    catch_signal(SIG_QC_ALARM, on_qc_alarm);
    catch_signal(SIGCHLD, on_sigchld);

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

    start_child(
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

    // Start Reception with all Cleaning worker PIDs.
    start_reception(
        bin_dir,
        cfg_file,
        pipes[STAGE_RECEPTION][1],
        cleaning_pids,
        num_cleaners
    );

    // Keep only the final production pipe and QC alarm pipe.
    close_pipes_except(
        pipes[STAGE_PRESSING][0],
        alarm_pipe[0]
    );

    if (fcntl(alarm_pipe[0], F_SETFL, O_NONBLOCK) == -1) {
        perror("fcntl alarm pipe");
        stop_reason = STOP_CHILD_FAILED;
    }

    if (cfg.sim_duration_sec > 0)
        alarm(cfg.sim_duration_sec);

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

        alarm_flag = 0;
        AlarmMsg a;
        ssize_t n;
        while ((n = read(alarm_pipe[0], &a, sizeof a)) == (ssize_t)sizeof a) {
            total_alarms++;
            if (a.stage >= STAGE_RECEPTION && a.stage < NUM_STAGES)
                alarms_per_stage[a.stage]++;
            LOG("ALARM %d/%d from QC: batch %d, %s, type %d, value %.1f",
                total_alarms, cfg.max_alarms, a.batch_id,
                (a.stage >= STAGE_RECEPTION && a.stage < NUM_STAGES)
                    ? stage_name(a.stage) : "unknown", a.type, a.value);
        }
        if (cfg.max_alarms > 0 && total_alarms >= cfg.max_alarms &&
            stop_reason == STOP_NONE)
            stop_reason = STOP_ALARMS;

        child_flag = 0;
        if (reap_children(0) && stop_reason == STOP_NONE)
            stop_reason = STOP_CHILD_FAILED;

        if (stop_reason != STOP_NONE)
            break;

        if (ready > 0 && (inputs[1].revents & (POLLIN | POLLHUP))) {
            n = read(inputs[1].fd, &b, sizeof b);
            if (n == (ssize_t)sizeof b) {
                batches_done++;
                total_oil += b.oil_kg;
                total_latency += (float)(b.end_ms - b.start_ms);
                LOG("batch %2d finished, oil = %.2f kg, latency = %.0f ms",
                    b.id, b.oil_kg, b.end_ms - b.start_ms);
            } else if (n == 0 && stop_reason == STOP_NONE) {
                stop_reason = STOP_DONE;
            } else if (n != 0 && (n > 0 || errno != EINTR)) {
                if (stop_reason == STOP_NONE)
                    stop_reason = STOP_CHILD_FAILED;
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

    alarm(0);

    LOG("stopping: %s", stop_text[stop_reason]);
    char stop_message[96];
    snprintf(stop_message, sizeof stop_message, "%s; alarms=%d",
             stop_text[stop_reason], total_alarms);
    telemetry_emit_system(EVENT_SYSTEM_STOPPING, NUM_STAGES,
                          stop_reason, stop_message);

    shutdown_children();

    telemetry_emit_system(EVENT_SYSTEM_FINISHED, NUM_STAGES,
                          stop_reason, stop_message);
    telemetry_close();

    close(pipes[STAGE_PRESSING][0]);
    close(alarm_pipe[0]);

    // Final report based on actual simulation results.
    printf("\n============== OLIVE PRESS REPORT ==============\n");

    printf(" Stop reason      : %s\n",
           stop_text[stop_reason]);

    printf(" Running time     : %.1f s\n",
           (now_ms() - t0) / 1000.0);

    printf(" Batches finished : %d\n",
           batches_done);

    printf(" Olive oil        : %.2f kg\n",
           total_oil);

    if (batches_done > 0)

        printf(" Avg latency      : %.0f ms per batch\n",
               total_latency / batches_done);

    printf(" Quality alarms   : %d",
           total_alarms);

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
            stop_reason == STOP_TIME ||
            stop_reason == STOP_USER) ? 0 : 1;
}
