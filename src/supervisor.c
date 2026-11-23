/*
 * supervisor.c
 * the supervisor starts all the processes, watches them and stops them at the end
 * usage: ./supervisor <config_file> [bin_dir]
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
#include "performance.h"
#include "fault_policy.h"
#include "managed_shutdown.h"

#define MAX_CHILDREN   32
#define GRACE_MS       2000     // how long we wait after SIGTERM before SIGKILL

typedef struct {
    pid_t pid;
    char  name[32];
    int   alive;
    int   status;
} Child;

static Child children[MAX_CHILDREN];
static int   num_children = 0;

// pipes[s] goes from stage s to stage s+1, the last one comes back to us
static int pipes[NUM_STAGES][2];
static int alarm_pipe[2];       // qc writes the alarm details here

static const char *prog_names[NUM_STAGES] = {
    "reception", "cleaning", "washing", "crushing", "malaxation", "pressing"
};

typedef enum {
    STOP_NONE = 0,
    STOP_DONE,
    STOP_USER,
    STOP_TIME,
    STOP_ALARMS,
    STOP_CHILD_FAILED,
    STOP_SHUTDOWN_FAILED
} StopReason;

static const char *stop_text[] = {
    "-", "all olives processed", "stopped by user (Ctrl+C)",
    "simulation time is over", "too many quality alarms",
    "a process died unexpectedly", "child shutdown incomplete"
};

// the handlers only change a flag, we do the real work in main
// because printf and most functions are not safe inside a handler
static volatile sig_atomic_t stop_reason = STOP_NONE;
static volatile sig_atomic_t alarm_flag  = 0;
static volatile sig_atomic_t child_flag  = 0;

static void on_sigint(int sig)  { (void) sig; if (stop_reason == STOP_NONE) stop_reason = STOP_USER; }
static void on_sigalrm(int sig) { (void) sig; if (stop_reason == STOP_NONE) stop_reason = STOP_TIME; }
static void on_qc_alarm(int sig){ (void) sig; alarm_flag  = 1; }
static void on_sigchld(int sig) { (void) sig; child_flag  = 1; }

static void catch_signal(int sig, void (*handler)(int))
{
    struct sigaction sa;

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;            // no SA_RESTART so read() stops when a signal comes
    if (sigaction(sig, &sa, NULL) == -1) {
        perror("sigaction");
        exit(4);
    }
}

// print with the time since we started
static double t0;
#define LOG(...) do { printf("[%6.2fs] Supervisor: ", (now_ms() - t0) / 1000.0); \
                      printf(__VA_ARGS__); printf("\n"); fflush(stdout); } while (0)

// fixed values for now, we will use load_config() when the parser is ready
static void default_config(Config *cfg)
{
    int s;
    memset(cfg, 0, sizeof *cfg);
    cfg->num_containers   = 3;
    cfg->sim_duration_sec = 30;
    cfg->max_alarms       = 5;
    for (s = 0; s < NUM_STAGES; s++)
        cfg->workers[s] = 1;
    cfg->workers[STAGE_MALAXATION] = 2;    // malaxation is the slowest so it gets 2
}

// after fork the child has all the pipe ends, it closes the ones it doesnt use
// if we dont close them the next stage never gets EOF
static void close_pipes_except(int keep1, int keep2)
{
    int s, e;
    for (s = 0; s < NUM_STAGES; s++)
        for (e = 0; e < 2; e++)
            if (pipes[s][e] != keep1 && pipes[s][e] != keep2)
                close(pipes[s][e]);
    for (e = 0; e < 2; e++)
        if (alarm_pipe[e] != keep1 && alarm_pipe[e] != keep2)
            close(alarm_pipe[e]);
}

static void make_fifo(const char *path)
{
    unlink(path);               // in case an old one is still there
    if (mkfifo(path, 0666) == -1) {
        perror(path);
        exit(5);
    }
}

static void remove_fifos(void)
{
    unlink(FIFO_QC);
    unlink(FIFO_GUI);
}

// fork a child and exec its program
static pid_t start_child(const char *name, const char *bin_dir,
                         const char *prog, const char *cfg_file,
                         int keep1, int keep2,
                         const char *arg2, const char *arg3)
{
    char path[256];
    pid_t pid;

    if (num_children == MAX_CHILDREN) {
        fprintf(stderr, "Supervisor: too many processes\n");
        exit(6);
    }
    snprintf(path, sizeof path, "%s/%s", bin_dir, prog);

    fflush(stdout);             // so the child doesnt print our old output again
    pid = fork();

    if (pid == -1) {
        perror("fork");
        exit(2);
    }

    if (pid == 0) {
        signal(SIGINT, SIG_IGN);        // only the supervisor reacts to Ctrl+C
        close_pipes_except(keep1, keep2);

        execl(path, prog, cfg_file, arg2, arg3, (char *) NULL);
        perror("exec failure");         // we only get here if exec failed
        exit(127);
    }

    children[num_children].pid   = pid;
    children[num_children].alive = 1;
    snprintf(children[num_children].name, sizeof children[0].name, "%s", name);
    num_children++;

    LOG("started %-12s PID %d", name, pid);
    return pid;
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
        n += children[i].alive;
    return n;
}

// we check which children finished without blocking
// returns 1 if one of them died in a bad way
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

        if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
            LOG("%-12s finished normally", c->name);
        else if (WIFEXITED(status)) {
            LOG("%-12s exited with error code %d", c->name, WEXITSTATUS(status));
            failed = 1;
        }
        else if (WIFSIGNALED(status)) {
            if (shutting_down && (WTERMSIG(status) == SIG_SHUTDOWN ||
                                  WTERMSIG(status) == SIGKILL))
                LOG("%-12s stopped", c->name);
            else {
                LOG("%-12s was killed by signal %d", c->name, WTERMSIG(status));
                failed = 1;
            }
        }
    }
    return failed;
}

// we send SIGTERM first and give them time, whoever is still alive gets SIGKILL
static int shutdown_children(void)
{
    int i;
    ShutdownChild owned[MAX_CHILDREN] = {0};
    for (i = 0; i < num_children; i++) {
        owned[i].pid = children[i].pid;
        owned[i].reaped = !children[i].alive;
        owned[i].status = children[i].status;
    }
    /* The event loop is over: only this helper calls waitpid during shutdown. */
    int result = managed_shutdown(owned, (size_t)num_children, GRACE_MS, GRACE_MS);
    for (i = 0; i < num_children; i++) {
        children[i].alive = !owned[i].reaped;
        children[i].status = owned[i].status;
        if (owned[i].kill_sent)
            LOG("%-12s needed SIGKILL escalation", children[i].name);
        if (!owned[i].reaped)
            LOG("%-12s shutdown unresolved (error %d)", children[i].name, owned[i].error);
    }
    return result;
}

/* Nonblocking stream framing. 1=record, 0=not ready, 2=EOF, -1=error.
 * Keep partial bytes between poll iterations, independently for each pipe. */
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
    char in_str[16], out_str[16], pid_str[16], name[32];
    pid_t cleaning_pid = -1;
    int s, w;

    // for the report
    Batch b;
    int   alarms_per_stage[NUM_STAGES] = { 0 };
    PerformanceStats stats;
    FaultPolicy policy;
    AlarmMsg pending_alarm;
    size_t batch_bytes = 0, alarm_bytes = 0;

    if (argc < 2 || argc > 3) {
        fprintf(stderr, "Usage: %s <config_file> [bin_dir]\n", argv[0]);
        exit(1);
    }
    cfg_file = argv[1];
    bin_dir  = (argc == 3) ? argv[2] : ".";
    t0 = now_ms();

    default_config(&cfg);
    if (performance_init(&stats, t0) < 0 || fault_policy_init(&policy, cfg.max_alarms) < 0) {
        fprintf(stderr, "Supervisor: invalid metrics or alarm-limit configuration\n");
        return 1;
    }
    LOG("PID %d, config = %s", getpid(), cfg_file);

    // we set the handlers before we create any child
    catch_signal(SIGINT,       on_sigint);
    catch_signal(SIGALRM,      on_sigalrm);
    catch_signal(SIG_QC_ALARM, on_qc_alarm);
    catch_signal(SIGCHLD,      on_sigchld);

    for (s = 0; s < NUM_STAGES; s++)
        if (pipe(pipes[s]) == -1) { perror("pipe"); exit(3); }
    if (pipe(alarm_pipe) == -1)     { perror("pipe"); exit(3); }
    make_fifo(FIFO_QC);
    make_fifo(FIFO_GUI);

    // qc and gui first because they read from the fifos
    snprintf(out_str, sizeof out_str, "%d", alarm_pipe[1]);
    start_child("qc",  bin_dir, "qc",  cfg_file, alarm_pipe[1], -1, out_str, NULL);
    start_child("gui", bin_dir, "gui", cfg_file, -1, -1, NULL, NULL);

    // we start from the end of the line because reception needs the pid of cleaning
    // stage s reads from pipes[s-1] and writes to pipes[s]
    for (s = STAGE_PRESSING; s >= STAGE_CLEANING; s--) {
        int in_fd  = pipes[s - 1][0];
        int out_fd = pipes[s][1];

        snprintf(in_str,  sizeof in_str,  "%d", in_fd);
        snprintf(out_str, sizeof out_str, "%d", out_fd);

        for (w = 1; w <= cfg.workers[s]; w++) {
            if (cfg.workers[s] > 1)
                snprintf(name, sizeof name, "%s#%d", prog_names[s], w);
            else
                snprintf(name, sizeof name, "%s", prog_names[s]);

            pid_t pid = start_child(name, bin_dir, prog_names[s], cfg_file,
                                    in_fd, out_fd, in_str, out_str);
            if (s == STAGE_CLEANING && cleaning_pid == -1)
                cleaning_pid = pid;
        }
    }

    snprintf(out_str, sizeof out_str, "%d", pipes[STAGE_RECEPTION][1]);
    snprintf(pid_str, sizeof pid_str, "%d", cleaning_pid);
    start_child("reception", bin_dir, "reception", cfg_file,
                pipes[STAGE_RECEPTION][1], -1, out_str, pid_str);

    // we only keep the end of the last pipe and the alarm pipe
    close_pipes_except(pipes[STAGE_PRESSING][0], alarm_pipe[0]);
    int batch_fd = pipes[STAGE_PRESSING][0];
    int alarm_fd = alarm_pipe[0];
    if (fcntl(alarm_fd, F_SETFL, O_NONBLOCK) < 0 ||
        fcntl(batch_fd, F_SETFL, O_NONBLOCK) < 0) {
        perror("fcntl");
        stop_reason = STOP_CHILD_FAILED;
    }

    if (cfg.sim_duration_sec > 0)
        alarm(cfg.sim_duration_sec);

    struct pollfd inputs[2] = {{alarm_fd, POLLIN, 0}, {batch_fd, POLLIN, 0}};
    while (stop_reason == STOP_NONE) {
        if (child_flag) {
            child_flag = 0;
            if (reap_children(0) && stop_reason == STOP_NONE)
                stop_reason = STOP_CHILD_FAILED;
        }
        if (stop_reason != STOP_NONE) break;
        /* A signal can arrive before poll: a finite timeout prevents a lost wakeup.
         * Pipe readiness, not alarm_flag, determines which messages are read. */
        int ready = poll(inputs, 2, 100);
        if (ready < 0) {
            if (errno == EINTR) continue;
            perror("poll"); stop_reason = STOP_CHILD_FAILED; break;
        }
        if (stop_reason != STOP_NONE) break;
        alarm_flag = 0; /* advisory only; never a count of events */
        if (inputs[0].revents & (POLLIN | POLLHUP)) {
            int result;
            while ((result = read_record(alarm_fd, &pending_alarm,
                                          sizeof pending_alarm, &alarm_bytes)) == 1) {
                FaultAction decision = fault_policy_alarm(&policy, &pending_alarm);
                if (decision == FAULT_DUPLICATE) {
                    LOG("duplicate QC alarm ignored: batch %d, stage %d, type %d",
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
                if (decision == FAULT_REQUEST_SHUTDOWN) {
                    LOG("fault policy: %s", fault_policy_reason(policy.reason));
                    stop_reason = STOP_ALARMS;
                    break;
                }
            }
            if (result == -1 && stop_reason == STOP_NONE) {
                LOG("alarm pipe error or truncated message");
                stop_reason = STOP_CHILD_FAILED;
            } else if (result == 2) {
                inputs[0].fd = -1; /* Avoid repeatedly polling a closed channel. */
                if (stop_reason == STOP_NONE) {
                    LOG("QC alarm channel closed unexpectedly");
                    stop_reason = STOP_CHILD_FAILED;
                }
            }
        }
        if (stop_reason == STOP_NONE && (inputs[1].revents & (POLLIN | POLLHUP))) {
            int result;
            while ((result = read_record(batch_fd, &b, sizeof b, &batch_bytes)) == 1) {
                if (performance_record(&stats, &b) != 1) {
                    LOG("invalid Pressing completion"); stop_reason = STOP_CHILD_FAILED; break;
                }
                LOG("batch %2d finished, oil = %.2f kg, latency = %.0f ms",
                    b.id, b.oil_kg, b.end_ms - b.start_ms);
            }
            if (stop_reason == STOP_NONE && result == 2) stop_reason = STOP_DONE;
            else if (stop_reason == STOP_NONE && result == -1) {
                LOG("batch pipe error or truncated message"); stop_reason = STOP_CHILD_FAILED;
            }
        }
        if (stop_reason == STOP_NONE &&
            ((inputs[0].revents | inputs[1].revents) & (POLLERR | POLLNVAL)))
            stop_reason = STOP_CHILD_FAILED;
    }

    // A failed child and the last EOF can arrive together; check known exits first.
    if (stop_reason == STOP_DONE && reap_children(0)) stop_reason = STOP_CHILD_FAILED;
    double run_end_ms = now_ms(); /* Exclude shutdown grace time from throughput. */
    alarm(0);                   // so the timer doesnt go off while we are stopping
    if (policy.state == FAULT_RUNNING) fault_policy_stop(&policy);
    LOG("stopping: %s", stop_text[stop_reason]);
    int shutdown_result = shutdown_children();
    close(pipes[STAGE_PRESSING][0]);
    close(alarm_pipe[0]);
    remove_fifos();
    if (shutdown_result == 0) fault_policy_mark_stopped(&policy);
    else stop_reason = STOP_SHUTDOWN_FAILED;

    printf("\n============== OLIVE PRESS REPORT ==============\n");
    printf(" Stop reason      : %s\n", stop_text[stop_reason]);
    printf(" Running time     : %.1f s\n", (run_end_ms - t0) / 1000.0);
    printf(" Batches finished : %zu\n", stats.batches_done);
    printf(" Olive oil        : %.2f kg\n", stats.total_oil_kg);
    printf(" Avg latency      : %.0f ms per batch\n", performance_avg_latency_ms(&stats));
    printf(" Throughput       : %.2f batches/min\n", performance_throughput_per_min(&stats, run_end_ms));
    printf(" Children alive   : %d\n", count_alive());
    printf(" Quality alarms   : %zu", policy.unique_alarms);
    for (s = 0; s < NUM_STAGES; s++)
        if (alarms_per_stage[s])
            printf("  [%s: %d]", stage_name(s), alarms_per_stage[s]);
    printf("\n================================================\n");

    return (stop_reason == STOP_DONE || stop_reason == STOP_TIME ||
            stop_reason == STOP_USER) ? 0 : 1;
}
