#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "faults.h"

int main(void)
{
    Config cfg = {0};
    for (int s = 0; s < NUM_STAGES; s++) {
        cfg.temp_c[s] = (FloatRange){20, 30};
        cfg.pressure_bar[s] = (FloatRange){1, 5};
        cfg.stage_time_ms[s] = (IntRange){10, 100};
    }
    for (int s = 0; s < NUM_STAGES; s++) {
        Batch normal = {.id = 7, .stage = (StageId)s};
        normal.temp_c[s] = 30; /* Limits themselves must be accepted. */
        normal.pressure_bar[s] = 1;
        normal.proc_time_ms[s] = 100;
        AlarmMsg alarms[3];
        assert(fault_detect(&normal, &cfg, alarms) == 0);
        assert(fault_maybe_inject(&normal, &cfg) == 0);
        for (int type = 0; type < 3; type++) {
            Batch bad = normal;
            assert(fault_force(&bad, &cfg, (AlarmType)type) == 1);
            assert(fault_detect(&bad, &cfg, alarms) == 1);
            assert(alarms[0].batch_id == 7 && alarms[0].stage == (StageId)s);
            assert(alarms[0].type == (AlarmType)type);
        }
        Batch bad = normal;
        bad.temp_c[s] = NAN;
        bad.pressure_bar[s] = 0;
        bad.proc_time_ms[s] = 101;
        assert(fault_detect(&bad, &cfg, alarms) == 3);
        cfg.fault_prob_pct = 100;
        srand(42);
        for (int i = 0; i < 100; i++) {
            bad = normal;
            assert(fault_maybe_inject(&bad, &cfg) == 1);
            assert(fault_detect(&bad, &cfg, alarms) == 1);
        }
        cfg.fault_prob_pct = 0;
    }
    Batch b = {.stage = STAGE_RECEPTION};
    cfg.fault_prob_pct = -1;
    assert(fault_maybe_inject(&b, &cfg) == -1);
    assert(fault_force(&b, &cfg, ALARM_STAGE_DOWN) == -1);
    assert(fault_force(NULL, &cfg, ALARM_TIMEOUT) == -1);
    puts("Fault tests passed");
    puts("Edge 3 passed: temperature, pressure and time anomalies are all detected");
    return 0;
}
