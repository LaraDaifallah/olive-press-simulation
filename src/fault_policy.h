#ifndef FAULT_POLICY_H
#define FAULT_POLICY_H
#include <stddef.h>
#include "common.h"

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
FaultAction fault_policy_stop(FaultPolicy *policy); /* Ctrl+C/time/IPC failure */
/* 1=known sensor-faulted batch, 0=not in history, -1=bad arguments.
 * This is NOT quality approval: unknown/pending QC cannot be inferred safe. */
int fault_policy_batch_flagged(const FaultPolicy *policy, int batch_id);
/* Supervisor calls only after shutdown reports all owned children reaped. */
int fault_policy_mark_stopped(FaultPolicy *policy);
const char *fault_policy_reason(FaultStopReason reason);
#endif
