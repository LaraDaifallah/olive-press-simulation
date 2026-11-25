#include <math.h>
#include "fault_policy.h"

static FaultAction stop(FaultPolicy *p, FaultStopReason reason)
{
    p->state = FAULT_STOPPING;
    p->reason = reason;
    return FAULT_REQUEST_SHUTDOWN;
}

int fault_policy_init(FaultPolicy *p, int limit)
{
    if (!p || limit < 0) return -1;
    *p = (FaultPolicy){.state = FAULT_RUNNING, .alarm_limit = limit};
    return 0;
}

FaultAction fault_policy_alarm(FaultPolicy *p, const AlarmMsg *a)
{
    if (!p) return FAULT_BAD_ARGUMENT;
    if (p->state != FAULT_RUNNING) return FAULT_ALREADY_STOPPING;
    if (!a || a->stage < STAGE_RECEPTION || a->stage >= NUM_STAGES ||
        a->type < ALARM_TEMPERATURE || a->type > ALARM_STAGE_DOWN ||
        !isfinite(a->value) || a->batch_id < -1 ||
        (a->type != ALARM_STAGE_DOWN && a->batch_id < 0))
        return stop(p, FAULT_REASON_INVALID_EVENT);
    /* A lost process is critical regardless of sensor alarm threshold. */
    if (a->type == ALARM_STAGE_DOWN) {
        p->unique_alarms++;
        return stop(p, FAULT_REASON_STAGE_DOWN);
    }
    for (size_t i = 0; i < p->unique_alarms; ++i) {
        FaultKey k = p->history[i];
        if (k.batch_id == a->batch_id && k.stage == a->stage && k.type == a->type)
            return FAULT_DUPLICATE;
    }
    /* Do not evict old keys and silently allow double counting. */
    if (p->unique_alarms == FAULT_HISTORY_CAPACITY)
        return stop(p, FAULT_REASON_HISTORY_FULL);
    p->history[p->unique_alarms++] = (FaultKey){a->batch_id, a->stage, a->type};
    if (p->alarm_limit > 0 && p->unique_alarms >= (size_t)p->alarm_limit)
        return stop(p, FAULT_REASON_LIMIT);
    return FAULT_KEEP_RUNNING;
}

FaultAction fault_policy_stop(FaultPolicy *p)
{
    if (!p) return FAULT_BAD_ARGUMENT;
    if (p->state != FAULT_RUNNING) return FAULT_ALREADY_STOPPING;
    return stop(p, FAULT_REASON_EXTERNAL_STOP);
}

int fault_policy_mark_stopped(FaultPolicy *p)
{
    if (!p || p->state != FAULT_STOPPING) return -1;
    p->state = FAULT_STOPPED;
    return 0;
}

int fault_policy_batch_flagged(const FaultPolicy *p, int batch_id)
{
    if (!p || batch_id < 0) return -1;
    /* A stage-down event can increment the count without a history entry. */
    size_t stored = p->unique_alarms;
    if (p->reason == FAULT_REASON_STAGE_DOWN && stored) --stored;
    for (size_t i = 0; i < stored; ++i)
        if (p->history[i].batch_id == batch_id) return 1;
    return 0;
}

const char *fault_policy_reason(FaultStopReason reason)
{
    switch (reason) {
    case FAULT_REASON_NONE: return "none";
    case FAULT_REASON_LIMIT: return "unique alarm limit reached";
    case FAULT_REASON_STAGE_DOWN: return "stage process lost";
    case FAULT_REASON_INVALID_EVENT: return "invalid alarm event";
    case FAULT_REASON_HISTORY_FULL: return "alarm deduplication history exhausted";
    case FAULT_REASON_EXTERNAL_STOP: return "external stop or communication failure";
    default: return "unknown reason";
    }
}
