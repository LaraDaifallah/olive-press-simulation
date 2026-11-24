#ifndef MANAGED_SHUTDOWN_H
#define MANAGED_SHUTDOWN_H
#include <stddef.h>
#include <sys/types.h>

typedef struct {
    pid_t pid;
    int reaped;
    int status; /* waitpid status, valid when reaped */
    int error;  /* errno for failures */
    int term_sent;
    int kill_sent;
} ShutdownChild;

/* Caller supplies only its direct child PIDs, zero-initializes metadata, and is
 * the SOLE waitpid owner. Do not use SIGCHLD auto-reap or a competing reaper.
 * Only exact positive PIDs are signalled; no process groups or unrelated PIDs.
 * TERM -> bounded wait -> KILL for survivors -> bounded reap wait.
 * Returns 0 if every listed child is reaped, 1 if unresolved/error, -1 on invalid
 * arguments or clock failure. Call from event loop, never a signal handler.
 * Does NOT close descriptors/unlink FIFOs: Supervisor owns that lifecycle. */
int managed_shutdown(ShutdownChild *children, size_t count,
                     int grace_ms, int kill_wait_ms);
#endif
