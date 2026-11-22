/*
 * supervisor.c - the Supervisor process (Lara)
 *
 * Usage:   ./supervisor <config_file> [bin_dir]
 *          bin_dir = folder with the stage programs (default ".")
 *
 * Step 1: fork one child per process and wait for all  (instructor's fork3.c)
 * Step 2: each child exec()s its real program; the stages are connected by
 *         pipes whose fd numbers are passed as arguments  (exec1.c, pipe2.c)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include "common.h"
#include "utils.h"

/* Every child we start: the 6 stages (possibly several workers each), QC, GUI */
#define MAX_CHILDREN 32

typedef struct {
    pid_t pid;
    char  name[32];             /* "malaxation#2", "qc", ... for messages  */
    int   alive;
} Child;

static Child children[MAX_CHILDREN];
static int   num_children = 0;

/* pipes[s] carries batches from stage s to stage s+1.
 * pipes[STAGE_PRESSING] carries finished batches from Pressing to us.      */
static int pipes[NUM_STAGES][2];

static const char *prog_names[NUM_STAGES] = {
    "reception", "cleaning", "washing", "crushing", "malaxation", "pressing"
};

/* ------------------------------------------------------------------ */
/* Temporary config: replaced by load_config() when the parser is ready */
static void default_config(Config *cfg)
{
    int s;
    memset(cfg, 0, sizeof *cfg);
    cfg->num_containers   = 3;
    cfg->sim_duration_sec = 30;
    cfg->max_alarms       = 5;
    for (s = 0; s < NUM_STAGES; s++)
        cfg->workers[s] = 1;
    cfg->workers[STAGE_MALAXATION] = 2;    /* bottleneck stage gets 2 workers */
}

/* ------------------------------------------------------------------ */
/* Close every pipe end, except the two given (-1 = keep none).
 * After fork() the child has a copy of ALL pipe ends; the ones it does not
 * use must be closed, otherwise the next stage never sees EOF.             */
static void close_pipes_except(int keep1, int keep2)
{
    int s, e;
    for (s = 0; s < NUM_STAGES; s++)
        for (e = 0; e < 2; e++)
            if (pipes[s][e] != keep1 && pipes[s][e] != keep2)
                close(pipes[s][e]);
}

/* fork() + exec() one program. arg1..arg3 may be NULL. */
static pid_t start_child(const char *name, const char *bin_dir,
                         const char *prog, const char *cfg_file,
                         int keep1, int keep2,
                         const char *arg2, const char *arg3)
{
    char path[256];
    pid_t pid;

    snprintf(path, sizeof path, "%s/%s", bin_dir, prog);

    fflush(stdout);                     /* do not duplicate buffered output */
    pid = fork();

    if (pid == -1) {
        perror("fork");
        exit(2);
    }

    if (pid == 0) {                     /* ---------- child ---------- */
        signal(SIGINT, SIG_IGN);        /* only the Supervisor handles Ctrl+C */
        close_pipes_except(keep1, keep2);

        execl(path, prog, cfg_file, arg2, arg3, (char *) NULL);
        perror("exec failure");         /* only reached if exec failed */
        exit(127);
    }

    /* ---------- parent ---------- */
    children[num_children].pid   = pid;
    children[num_children].alive = 1;
    snprintf(children[num_children].name, sizeof children[0].name, "%s", name);
    num_children++;

    printf("Supervisor: started %-12s PID %d\n", name, pid);
    return pid;
}

/* ------------------------------------------------------------------ */
int main(int argc, char *argv[])
{
    Config cfg;
    const char *cfg_file, *bin_dir;
    char in_str[16], out_str[16], pid_str[16], name[32];
    pid_t cleaning_pid = -1;
    int s, w, i, status;

    if (argc < 2 || argc > 3) {
        fprintf(stderr, "Usage: %s <config_file> [bin_dir]\n", argv[0]);
        exit(1);
    }
    cfg_file = argv[1];
    bin_dir  = (argc == 3) ? argv[2] : ".";

    default_config(&cfg);               /* TODO: load_config(cfg_file, &cfg) */

    printf("Supervisor PID = %d, config = %s\n", getpid(), cfg_file);

    /* 1. create the chain of pipes */
    for (s = 0; s < NUM_STAGES; s++)
        if (pipe(pipes[s]) == -1) {
            perror("pipe");
            exit(3);
        }

    /* 2. start the stages from the END of the line backwards:
     *    Cleaning must exist before Reception, which needs its PID.
     *    Stage s reads pipes[s-1][0] and writes pipes[s][1].              */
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
            if (s == STAGE_CLEANING)
                cleaning_pid = pid;
        }
    }

    /* Reception: writes pipes[0][1], needs Cleaning's PID for the belt signals */
    snprintf(out_str, sizeof out_str, "%d", pipes[STAGE_RECEPTION][1]);
    snprintf(pid_str, sizeof pid_str, "%d", cleaning_pid);
    start_child("reception", bin_dir, "reception", cfg_file,
                pipes[STAGE_RECEPTION][1], -1, out_str, pid_str);

    /* 3. the Supervisor keeps ONLY the read end of the last pipe */
    close_pipes_except(pipes[STAGE_PRESSING][0], -1);

    /* 4. collect finished batches until Pressing closes the pipe (EOF) */
    {
        Batch b;
        int   done = 0;
        float oil  = 0;

        while (read(pipes[STAGE_PRESSING][0], &b, sizeof(Batch)) == sizeof(Batch)) {
            done++;
            oil += b.oil_kg;
            printf("Supervisor: batch %2d finished, oil = %.2f kg, latency = %.0f ms\n",
                   b.id, b.oil_kg, b.end_ms - b.start_ms);
        }
        printf("Supervisor: pipeline empty -> %d batches, %.2f kg oil\n", done, oil);
    }

    /* 5. wait for every child */
    for (i = 0; i < num_children; i++)
        if (waitpid(children[i].pid, &status, 0) == children[i].pid) {
            children[i].alive = 0;
            printf("Supervisor: %-12s exited, code = %d\n",
                   children[i].name, WEXITSTATUS(status));
        }

    printf("Supervisor: all processes finished\n");
    return 0;
}
