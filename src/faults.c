#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include "faults.h"

static int valid(const Batch *b, const Config *c)
{
    if (!b || !c || b->stage < STAGE_RECEPTION || b->stage >= NUM_STAGES)
        return 0;
    StageId s = b->stage;
    return isfinite(c->temp_c[s].min) && isfinite(c->temp_c[s].max) &&
           c->temp_c[s].min <= c->temp_c[s].max &&
           isfinite(c->pressure_bar[s].min) && isfinite(c->pressure_bar[s].max) &&
           c->pressure_bar[s].min <= c->pressure_bar[s].max &&
           c->stage_time_ms[s].min >= 0 &&
           c->stage_time_ms[s].min <= c->stage_time_ms[s].max;
}

/* Deliberately exceed an upper limit with a visible margin. */
static int above(float maximum, float *result)
{
    double value = (double)maximum + fmax(1.0, fabs((double)maximum) * 0.1);
    if (value > FLT_MAX)
        return -1;
    *result = (float)value;
    return *result > maximum ? 1 : -1;
}

int fault_force(Batch *b, const Config *c, AlarmType type)
{
    if (!valid(b, c))
        return -1;
    StageId s = b->stage;
    float value;
    switch (type) {
    case ALARM_TEMPERATURE:
        if (above(c->temp_c[s].max, &value) < 0) return -1;
        b->temp_c[s] = value;
        return 1;
    case ALARM_PRESSURE:
        if (above(c->pressure_bar[s].max, &value) < 0) return -1;
        b->pressure_bar[s] = value;
        return 1;
    case ALARM_TIMEOUT:
        if (c->stage_time_ms[s].max == INT_MAX) return -1;
        b->proc_time_ms[s] = c->stage_time_ms[s].max + 1;
        return 1;
    default:
        return -1;
    }
}

int fault_maybe_inject(Batch *b, const Config *c)
{
    if (!valid(b, c) || !isfinite(c->fault_prob_pct) ||
        c->fault_prob_pct < 0 || c->fault_prob_pct > 100)
        return -1;
    if (c->fault_prob_pct == 0)
        return 0;
    /* RAND_MAX + 1.0 keeps the draw strictly below 100. */
    if ((double)rand() / (RAND_MAX + 1.0) * 100.0 >= c->fault_prob_pct)
        return 0;
    return fault_force(b, c, (AlarmType)(rand() % 3));
}

int fault_detect(const Batch *b, const Config *c, AlarmMsg alarms[3])
{
    if (!valid(b, c) || !alarms)
        return -1;
    StageId s = b->stage;
    int n = 0;
    if (!isfinite(b->temp_c[s]) || b->temp_c[s] < c->temp_c[s].min ||
        b->temp_c[s] > c->temp_c[s].max)
        alarms[n++] = (AlarmMsg){b->id, s, ALARM_TEMPERATURE, b->temp_c[s]};
    if (!isfinite(b->pressure_bar[s]) ||
        b->pressure_bar[s] < c->pressure_bar[s].min ||
        b->pressure_bar[s] > c->pressure_bar[s].max)
        alarms[n++] = (AlarmMsg){b->id, s, ALARM_PRESSURE, b->pressure_bar[s]};
    if (b->proc_time_ms[s] < 0 || b->proc_time_ms[s] > c->stage_time_ms[s].max)
        alarms[n++] = (AlarmMsg){b->id, s, ALARM_TIMEOUT, (float)b->proc_time_ms[s]};
    return n;
}

// fault policy, used by the supervisor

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
