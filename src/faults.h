#ifndef FAULTS_H
#define FAULTS_H
#include <stddef.h>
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

// fault policy, the supervisor decides when alarms stop the press
/* Supervisor-local state, never an IPC message. One event-loop owner. */
#define FAULT_HISTORY_CAPACITY 128
typedef enum { FAULT_RUNNING, FAULT_STOPPING, FAULT_STOPPED } FaultRunState;
typedef enum {
    FAULT_KEEP_RUNNING, FAULT_DUPLICATE, FAULT_REQUEST_SHUTDOWN,
    FAULT_ALREADY_STOPPING, FAULT_BAD_ARGUMENT
} FaultAction;
typedef enum {
    FAULT_REASON_NONE, FAULT_REASON_LIMIT, FAULT_REASON_STAGE_DOWN,
    FAULT_REASON_INVALID_EVENT, FAULT_REASON_HISTORY_FULL,
    FAULT_REASON_EXTERNAL_STOP
} FaultStopReason;
typedef struct { int batch_id; StageId stage; AlarmType type; } FaultKey;
typedef struct {
    FaultRunState state;
    FaultStopReason reason;
    int alarm_limit;
    size_t unique_alarms;
    FaultKey history[FAULT_HISTORY_CAPACITY];
} FaultPolicy;

/* limit >=0. Use cfg.max_alarms after validating it for this policy.
 * limit=1 is the conservative demo: stop on the first valid alarm.
 * Zero disables the count threshold, matching the Supervisor's existing meaning.
 * Critical/invalid events and bounded history exhaustion still request stop. */
int fault_policy_init(FaultPolicy *policy, int limit);
FaultAction fault_policy_alarm(FaultPolicy *policy, const AlarmMsg *alarm);
FaultAction fault_policy_stop(FaultPolicy *policy); /* Ctrl+C or IPC failure */
/* Supervisor calls only after shutdown reports all owned children reaped. */
int fault_policy_mark_stopped(FaultPolicy *policy);
const char *fault_policy_reason(FaultStopReason reason);
#endif
