// stage_runner.h - shared code of the stage processes.
#ifndef STAGE_RUNNER_H
#define STAGE_RUNNER_H

#include "common.h"

typedef void (*StageFn)(Batch *b, const Config *cfg);

// main() of Cleaning .. Pressing. argv: <config_file> <in_fd> <out_fd>
int run_stage(int argc, char *argv[], StageId id, StageFn work);

// Ignores Ctrl+C and SIGPIPE, installs the SIGTERM handler, seeds rand.
void stage_process_init(StageId id);

// 1 after SIGTERM.
int stage_should_stop(void);

// Opens FIFO_QC for writing. Returns the fd, or -1.
int qc_open(StageId id);

// Sends a copy of the batch to QC. If QC is gone, sets *qc_fd = -1.
void qc_send(int *qc_fd, const Batch *b, StageId id);

// Writes one whole batch. 0 = OK, -1 = reader gone.
int write_batch(int fd, const Batch *b);

// Prints "[Stage pid] message".
void stage_log(StageId id, const char *fmt, ...);

#endif
