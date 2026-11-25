#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "fault_policy.h"

int main(void)
{
    FaultPolicy p;
    AlarmMsg a = {3, STAGE_CRUSHING, ALARM_PRESSURE, 99};
    assert(fault_policy_init(&p, -1) == -1);
    assert(fault_policy_init(&p, 0) == 0);
    assert(fault_policy_alarm(&p, &a) == FAULT_KEEP_RUNNING);
    assert(fault_policy_init(NULL, 1) == -1);
    assert(fault_policy_init(&p, 3) == 0);
    assert(fault_policy_mark_stopped(&p) == -1);
    assert(fault_policy_alarm(&p, &a) == FAULT_KEEP_RUNNING);
    assert(fault_policy_batch_flagged(&p, 3) == 1);
    assert(fault_policy_batch_flagged(&p, 4) == 0);
    assert(fault_policy_batch_flagged(&p, -1) == -1);
    assert(fault_policy_alarm(&p, &a) == FAULT_DUPLICATE && p.unique_alarms == 1);
    a.value = 100; /* Same symptom for same batch/stage still counted once. */
    assert(fault_policy_alarm(&p, &a) == FAULT_DUPLICATE);
    a.type = ALARM_TEMPERATURE;
    assert(fault_policy_alarm(&p, &a) == FAULT_KEEP_RUNNING);
    a.type = ALARM_TIMEOUT;
    assert(fault_policy_alarm(&p, &a) == FAULT_REQUEST_SHUTDOWN);
    assert(p.reason == FAULT_REASON_LIMIT && p.unique_alarms == 3);
    assert(fault_policy_stop(&p) == FAULT_ALREADY_STOPPING);
    assert(fault_policy_alarm(&p, &a) == FAULT_ALREADY_STOPPING);
    assert(p.unique_alarms == 3 && p.reason == FAULT_REASON_LIMIT);
    assert(fault_policy_mark_stopped(&p) == 0 && p.state == FAULT_STOPPED);
    assert(fault_policy_mark_stopped(&p) == -1);
    assert(fault_policy_init(&p, 1) == 0);
    assert(fault_policy_alarm(&p, &a) == FAULT_REQUEST_SHUTDOWN);
    assert(fault_policy_init(&p, 1000) == 0);
    a = (AlarmMsg){-1, STAGE_CLEANING, ALARM_STAGE_DOWN, 0};
    assert(fault_policy_alarm(&p, &a) == FAULT_REQUEST_SHUTDOWN);
    assert(p.reason == FAULT_REASON_STAGE_DOWN);
    assert(fault_policy_batch_flagged(&p, 0) == 0);
    assert(fault_policy_init(&p, 1000) == 0);
    a.type = ALARM_PRESSURE; /* Missing batch ID invalid for sensor alarms. */
    assert(fault_policy_alarm(&p, &a) == FAULT_REQUEST_SHUTDOWN);
    assert(p.reason == FAULT_REASON_INVALID_EVENT);
    assert(fault_policy_init(&p, 1000) == 0);
    a.batch_id = 1; a.value = NAN;
    assert(fault_policy_alarm(&p, &a) == FAULT_REQUEST_SHUTDOWN);
    assert(p.reason == FAULT_REASON_INVALID_EVENT);
    assert(fault_policy_init(&p, 1000) == 0);
    a.value = 99;
    for (int i = 0; i < FAULT_HISTORY_CAPACITY; ++i) {
        a.batch_id = i;
        assert(fault_policy_alarm(&p, &a) == FAULT_KEEP_RUNNING);
    }
    assert(fault_policy_alarm(&p, &a) == FAULT_DUPLICATE);
    a.batch_id++;
    assert(fault_policy_alarm(&p, &a) == FAULT_REQUEST_SHUTDOWN);
    assert(p.reason == FAULT_REASON_HISTORY_FULL);
    assert(fault_policy_init(&p, 3) == 0);
    assert(fault_policy_stop(&p) == FAULT_REQUEST_SHUTDOWN);
    assert(p.reason == FAULT_REASON_EXTERNAL_STOP);
    assert(fault_policy_alarm(NULL, &a) == FAULT_BAD_ARGUMENT);
    puts("Fault policy tests passed");
    puts("Edge 4 passed: duplicate alarms do not consume the unique-alarm limit");
    return 0;
}
