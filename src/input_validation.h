#ifndef INPUT_VALIDATION_H
#define INPUT_VALIDATION_H
#include "common.h"

/* Local diagnostics only. Contains pointers and must NOT be sent over IPC. */
typedef struct { const char *field; const char *reason; } ValidationError;
/* 0=valid, -1=invalid. Reports first error; never changes the input.
 * Call after parser defaults are filled, before starting child processes.
 * Zero containers/zero container weight are accepted as empty-run scenarios.
 * max_alarms=0 is accepted; its operational meaning remains team policy. */
int validate_config(const Config *cfg, ValidationError *error);
/* Checks structural/material invariants of a stage COMPLETION message.
 * Does not filter temperature/pressure/time anomalies: send those to QC.
 * A structurally valid completion is not automatically quality-approved. */
int validate_batch_completion(const Batch *batch, ValidationError *error);
#endif
