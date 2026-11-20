#ifndef FAULTS_H
#define FAULTS_H
#include "common.h"

/* Force one abnormal reading at batch->stage; useful for repeatable tests.
 * Returns 1 on injection, -1 for invalid inputs. No sleep or IPC here. */
int fault_force(Batch *batch, const Config *cfg, AlarmType type);
/* Uses the existing rand()/srand() style. Call seed_random() once per process.
 * Returns 0 for no fault, 1 for injection, -1 for invalid input.
 * Call after stage processing, before its QC and downstream writes. */
int fault_maybe_inject(Batch *batch, const Config *cfg);
/* Checks current stage only. Stores up to 3 alarms, returns count or -1.
 * Detection helper for QC; does not choose a shutdown/recovery policy. */
int fault_detect(const Batch *batch, const Config *cfg, AlarmMsg alarms[3]);
#endif
