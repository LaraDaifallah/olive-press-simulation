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
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include "common.h"
#include "utils.h"

#define MAX_CHILDREN   32
#define GRACE_MS       2000     // how long we wait after SIGTERM before SIGKILL

typedef struct {
    pid_t pid;
    char  name[32];
    int   alive;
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
    STOP_CHILD_FAILED
} StopReason;

static const char *stop_text[] = {
    "-", "all olives processed", "stopped by user (Ctrl+C)",
    "simulation time is over", "too many quality alarms",
    "a process died unexpectedly"
};

// the handlers only change a flag, we do the real work in main
// because printf and most functions are not safe inside a handler
static volatile sig_atomic_t stop_reason = STOP_NONE;
static volatile sig_atomic_t alarm_flag  = 0;
static volatile sig_atomic_t child_flag  = 0;

static void on_sigint(int sig)  { (void) sig; stop_reason = STOP_USER; }
static void on_sigalrm(int sig) { (void) sig; stop_reason = STOP_TIME; }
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
static void shutdown_children(void)
{
    int i;
    double deadline;

    for (i = 0; i < num_children; i++)
        if (children[i].alive)
            kill(children[i].pid, SIG_SHUTDOWN);

    deadline = now_ms() + GRACE_MS;
    while (count_alive() > 0 && now_ms() < deadline) {
        reap_children(1);
        usleep(50000);
    }

    for (i = 0; i < num_children; i++)
        if (children[i].alive) {
            LOG("%-12s did not stop, sending SIGKILL", children[i].name);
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
    char in_str[16], out_str[16], pid_str[16], name[32];
    pid_t cleaning_pid = -1;
    int s, w;

    // for the report
    Batch b;
    int   batches_done = 0, total_alarms = 0;
    int   alarms_per_stage[NUM_STAGES] = { 0 };
    float total_oil = 0, total_latency = 0;

    if (argc < 2 || argc > 3) {
        fprintf(stderr, "Usage: %s <config_file> [bin_dir]\n", argv[0]);
        exit(1);
    }
    cfg_file = argv[1];
    bin_dir  = (argc == 3) ? argv[2] : ".";
    t0 = now_ms();

    default_config(&cfg);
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
    fcntl(alarm_pipe[0], F_SETFL, O_NONBLOCK);

    if (cfg.sim_duration_sec > 0)
        alarm(cfg.sim_duration_sec);

    while (stop_reason == STOP_NONE) {
        ssize_t n = read(pipes[STAGE_PRESSING][0], &b, sizeof(Batch));

        if (n == sizeof(Batch)) {
            batches_done++;
            total_oil     += b.oil_kg;
            total_latency += (float) (b.end_ms - b.start_ms);
            LOG("batch %2d finished, oil = %.2f kg, latency = %.0f ms",
                b.id, b.oil_kg, b.end_ms - b.start_ms);
        }
        else if (n == 0) {
            stop_reason = STOP_DONE;        // pressing closed the pipe, the line is empty
        }
        else if (errno != EINTR) {
            perror("read");
            stop_reason = STOP_CHILD_FAILED;
        }

        // qc rang, we read all the alarms that are waiting in the pipe
        if (alarm_flag) {
            AlarmMsg a;
            alarm_flag = 0;
            while (read(alarm_pipe[0], &a, sizeof a) == sizeof a) {
                total_alarms++;
                if (a.stage >= 0 && a.stage < NUM_STAGES)
                    alarms_per_stage[a.stage]++;
                LOG("ALARM %d/%d from QC: batch %d, %s, type %d, value %.1f",
                    total_alarms, cfg.max_alarms, a.batch_id,
                    stage_name(a.stage), a.type, a.value);
            }
            if (cfg.max_alarms > 0 && total_alarms >= cfg.max_alarms)
                stop_reason = STOP_ALARMS;
        }

        if (child_flag) {
            child_flag = 0;
            // a dead process is more important than "the line is empty"
            if (reap_children(0) && (stop_reason == STOP_NONE || stop_reason == STOP_DONE))
                stop_reason = STOP_CHILD_FAILED;
        }
    }

    // a stage can die and close its pipe before we got the SIGCHLD,
    // so when the line looks empty we check once more that nobody died
    if (stop_reason == STOP_DONE && reap_children(0))
        stop_reason = STOP_CHILD_FAILED;

    alarm(0);                   // so the timer doesnt go off while we are stopping
    LOG("stopping: %s", stop_text[stop_reason]);
    shutdown_children();
    close(pipes[STAGE_PRESSING][0]);
    close(alarm_pipe[0]);
    remove_fifos();

    printf("\n============== OLIVE PRESS REPORT ==============\n");
    printf(" Stop reason      : %s\n", stop_text[stop_reason]);
    printf(" Running time     : %.1f s\n", (now_ms() - t0) / 1000.0);
    printf(" Batches finished : %d\n", batches_done);
    printf(" Olive oil        : %.2f kg\n", total_oil);
    if (batches_done > 0)
        printf(" Avg latency      : %.0f ms per batch\n", total_latency / batches_done);
    printf(" Quality alarms   : %d", total_alarms);
    for (s = 0; s < NUM_STAGES; s++)
        if (alarms_per_stage[s])
            printf("  [%s: %d]", stage_name(s), alarms_per_stage[s]);
    printf("\n================================================\n");

    return (stop_reason == STOP_DONE || stop_reason == STOP_TIME ||
            stop_reason == STOP_USER) ? 0 : 1;
}
