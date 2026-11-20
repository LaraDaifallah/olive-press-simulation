/* Isolated Linux IPC fixtures adapted from course pipe/fifo/signal examples.
 * They never open FIFO_QC/FIFO_GUI or signal the team's running processes. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include "common.h"

static volatile sig_atomic_t notified;
static void notification(int signal_number)
{
    (void)signal_number;
    notified = 1;
}

/* 1=complete, 0=clean EOF, -1=error, -2=truncated message. */
static int read_message(int fd, void *message, size_t size)
{
    size_t used = 0;
    while (used < size) {
        ssize_t n = read(fd, (char *)message + used, size - used);
        if (n > 0) used += (size_t)n;
        else if (n == 0) return used ? -2 : 0;
        else if (errno != EINTR) return -1;
    }
    return 1;
}

static void pipe_edges(void)
{
    int p[2];
    assert(pipe(p) == 0);
    AlarmMsg sent = {9, STAGE_PRESSING, ALARM_PRESSURE, 401}, received;
    /* Force a message to arrive in pieces; read must assemble its bytes. */
    pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        close(p[0]);
        if (write(p[1], &sent, 1) != 1 ||
            write(p[1], (char *)&sent + 1, sizeof sent - 1) != sizeof sent - 1)
            _exit(1);
        close(p[1]);
        _exit(0);
    }
    close(p[1]);
    assert(read_message(p[0], &received, sizeof received) == 1);
    assert(received.batch_id == sent.batch_id && received.stage == sent.stage);
    assert(received.type == sent.type && received.value == sent.value);
    assert(read_message(p[0], &received, sizeof received) == 0);
    close(p[0]);
    int status;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);

    assert(pipe(p) == 0);
    assert(write(p[1], &sent, 1) == 1);
    close(p[1]);
    assert(read_message(p[0], &received, sizeof received) == -2);
    close(p[0]);

    struct sigaction ignore = {0}, old;
    ignore.sa_handler = SIG_IGN;
    sigemptyset(&ignore.sa_mask);
    assert(sigaction(SIGPIPE, &ignore, &old) == 0);
    assert(pipe(p) == 0);
    close(p[0]);
    errno = 0;
    assert(write(p[1], &sent, sizeof sent) == -1 && errno == EPIPE);
    close(p[1]);
    assert(sigaction(SIGPIPE, &old, NULL) == 0);
    puts("Pipe: fragmented input, EOF, truncated message and broken reader passed");
}

static void fifo_edges(void)
{
    char directory[] = "/tmp/olive-test-XXXXXX";
    assert(mkdtemp(directory));
    char path[128];
    assert(snprintf(path, sizeof path, "%s/channel", directory) < (int)sizeof path);
    assert(mkfifo(path, 0600) == 0);
    errno = 0;
    assert(mkfifo(path, 0600) == -1 && errno == EEXIST);
    errno = 0;
    assert(open(path, O_WRONLY | O_NONBLOCK) == -1 && errno == ENXIO);
    int reader = open(path, O_RDONLY | O_NONBLOCK);
    assert(reader >= 0);
    int writer = open(path, O_WRONLY | O_NONBLOCK);
    assert(writer >= 0);
    AlarmMsg sent = {11, STAGE_WASHING, ALARM_TIMEOUT, 101}, received;
    assert(write(writer, &sent, sizeof sent) == sizeof sent);
    struct pollfd ready = {.fd = reader, .events = POLLIN};
    assert(poll(&ready, 1, 1000) == 1 && (ready.revents & POLLIN));
    assert(read_message(reader, &received, sizeof received) == 1);
    assert(received.batch_id == sent.batch_id && received.type == sent.type);
    close(writer);
    assert(read_message(reader, &received, sizeof received) == 0);
    close(reader);
    assert(unlink(path) == 0);
    assert(rmdir(directory) == 0);
    puts("FIFO: existing path, missing reader, message and cleanup passed");
}

static void signal_edges(void)
{
    struct sigaction action = {0}, old;
    action.sa_handler = notification;
    sigemptyset(&action.sa_mask);
    assert(sigaction(SIGUSR1, &action, &old) == 0);
    sigset_t block, previous;
    sigemptyset(&block);
    sigaddset(&block, SIGUSR1);
    assert(sigprocmask(SIG_BLOCK, &block, &previous) == 0);
    assert(raise(SIGUSR1) == 0);
    assert(notified == 0);
    /* sigsuspend atomically unmasks while waiting: no check-then-pause race. */
    sigset_t waiting = previous;
    sigdelset(&waiting, SIGUSR1);
    while (!notified) sigsuspend(&waiting);
    assert(sigprocmask(SIG_SETMASK, &previous, NULL) == 0);
    assert(sigaction(SIGUSR1, &old, NULL) == 0);
    puts("Signal: blocked notification, pending delivery and flag handler passed");
}

int main(void)
{
    /* Bound unexpected hangs; only this isolated test process is affected. */
    alarm(10);
    pipe_edges();
    fifo_edges();
    signal_edges();
    alarm(0);
    return 0;
}
