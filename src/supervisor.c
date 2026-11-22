/*
 * supervisor.c - the Supervisor process (Lara)
 *
 * Step 1: create one child process per stage and wait for all of them.
 * Based on the instructor's fork3.c
 */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>

#define NUM_STAGES 6

int main(void)
{
    const char *names[NUM_STAGES] = { "Reception", "Cleaning", "Washing",
                                      "Crushing", "Malaxation", "Pressing" };
    pid_t pid, pid_array[NUM_STAGES];
    int i, status;

    printf("Supervisor PID = %d\n", getpid());

    for (i = 0; i < NUM_STAGES; i++) {
        fflush(stdout);                          /* empty the buffer before copying */
        pid = fork();

        if (pid == -1) {                         /* fork failed */
            perror("fork");
            exit(1);
        }
        else if (pid == 0) {                     /* ---- child ---- */
            printf("  [%-10s] started, PID = %d\n", names[i], getpid());
            sleep(1 + i % 3);                    /* pretend to work */
            printf("  [%-10s] done\n", names[i]);
            exit(0);                             /* child MUST exit here */
        }
        else {                                   /* ---- parent ---- */
            pid_array[i] = pid;
        }
    }

    /* parent: wait for every child */
    for (i = 0; i < NUM_STAGES; i++) {
        if (waitpid(pid_array[i], &status, 0) == pid_array[i])
            printf("Supervisor: %s (PID %d) finished, exit code = %d\n",
                   names[i], pid_array[i], WEXITSTATUS(status));
    }

    printf("Supervisor: all stages finished\n");
    return 0;
}
