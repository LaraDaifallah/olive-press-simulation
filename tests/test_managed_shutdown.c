#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>
#include "managed_shutdown.h"

static volatile sig_atomic_t stop_requested;
static void stop_handler(int number) { (void)number; stop_requested = 1; }

static pid_t spawn_worker(int stubborn)
{
    int ready[2];
    assert(pipe(ready) == 0);
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) {
        close(ready[0]);
        struct sigaction a = {0};
        a.sa_handler = stubborn ? SIG_IGN : stop_handler;
        sigemptyset(&a.sa_mask);
        if (sigaction(SIGTERM, &a, NULL) < 0) _exit(2);
        sigset_t mask, previous;
        sigemptyset(&mask);
        sigaddset(&mask, SIGTERM);
        if (!stubborn && sigprocmask(SIG_BLOCK, &mask, &previous) < 0) _exit(2);
        if (write(ready[1], "R", 1) != 1) _exit(2);
        close(ready[1]);
        if (stubborn) for (;;) pause();
        while (!stop_requested) sigsuspend(&previous);
        _exit(0);
    }
    close(ready[1]);
    struct pollfd p = {.fd = ready[0], .events = POLLIN};
    int result;
    do { result = poll(&p, 1, 3000); } while (result < 0 && errno == EINTR);
    assert(result > 0);
    char byte;
    assert(read(ready[0], &byte, 1) == 1 && byte == 'R');
    close(ready[0]);
    return pid;
}

int main(void)
{
    alarm(15);
    assert(managed_shutdown(NULL, 0, 0, 0) == 0);
    assert(managed_shutdown(NULL, 1, 0, 0) == -1);
    ShutdownChild invalid = {.pid = 0};
    assert(managed_shutdown(&invalid, 1, 0, 0) == -1);
    invalid.pid = -1;
    assert(managed_shutdown(&invalid, 1, 0, 0) == -1);
    ShutdownChild self = {.pid = getpid()};
    assert(managed_shutdown(&self, 1, 0, 0) == 1);
    assert(self.error == ECHILD && !self.term_sent && !self.kill_sent);
    puts("Shutdown ownership: invalid/group/non-child PIDs are not signalled");

    ShutdownChild children[] = {{.pid = spawn_worker(0)}, {.pid = spawn_worker(1)}};
    ShutdownChild duplicate[] = {{.pid = children[0].pid}, {.pid = children[0].pid}};
    assert(managed_shutdown(duplicate, 2, 100, 1000) == -1);
    assert(managed_shutdown(children, 2, -1, 1000) == -1);
    /* Long enough for VM scheduling; KILL path tested by ignored SIGTERM. */
    assert(managed_shutdown(children, 2, 1000, 3000) == 0);
    assert(children[0].reaped && WIFEXITED(children[0].status));
    assert(WEXITSTATUS(children[0].status) == 0 && children[0].term_sent);
    assert(!children[0].kill_sent);
    assert(children[1].reaped && WIFSIGNALED(children[1].status));
    assert(WTERMSIG(children[1].status) == SIGKILL && children[1].kill_sent);
    assert(managed_shutdown(children, 2, 0, 0) == 0);
    int status;
    errno = 0;
    assert(waitpid(children[0].pid, &status, WNOHANG) == -1 && errno == ECHILD);
    errno = 0;
    assert(waitpid(children[1].pid, &status, WNOHANG) == -1 && errno == ECHILD);
    alarm(0);
    puts("Managed shutdown tests passed: graceful exit, forced exit, reaping and repeated call");
    puts("Edge 6 passed: SIGTERM-ignoring worker is escalated and reaped");
    return 0;
}
