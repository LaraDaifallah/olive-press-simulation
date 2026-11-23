#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "performance.h"

static void near(double actual, double expected)
{
    assert(fabs(actual - expected) < 0.0001);
}

int main(void)
{
    PerformanceStats stats;
    assert(performance_init(&stats, 1000) == 0);
    near(performance_avg_latency_ms(&stats), 0);
    near(performance_throughput_per_min(&stats, 1000), 0);
    near(performance_throughput_per_min(&stats, 61000), 0);

    Batch batch = { .id = 2, .stage = STAGE_WASHING,
                    .start_ms = 2000, .end_ms = 5000, .oil_kg = 3 };
    assert(performance_record(&stats, &batch) == 0);
    assert(stats.batches_done == 0);

    batch.stage = STAGE_PRESSING;
    assert(performance_record(&stats, &batch) == 1);
    /* A lower ID can arrive later when parallel workers finish out of order. */
    batch.id = 1;
    batch.start_ms = 1000;
    batch.end_ms = 6000;
    batch.oil_kg = 5;
    assert(performance_record(&stats, &batch) == 1);
    assert(stats.batches_done == 2);
    near(performance_avg_latency_ms(&stats), 4000);
    near(stats.total_oil_kg, 8);
    near(performance_throughput_per_min(&stats, 61000), 2);
    puts("Edge 2 passed: batch 2 finishes before batch 1; totals and averages stay correct");

    GuiStatus gui = { .alarms = 4 };
    gui.state[STAGE_WASHING] = STATE_ALARM;
    gui.current_batch[STAGE_WASHING] = 7;
    assert(performance_update_gui(&stats, 61000, &gui) == 0);
    assert(gui.batches_done == 2 && gui.alarms == 4);
    assert(gui.state[STAGE_WASHING] == STATE_ALARM);
    assert(gui.current_batch[STAGE_WASHING] == 7);
    near(gui.total_oil_kg, 8);
    near(gui.avg_latency_ms, 4000);
    near(gui.throughput_per_min, 2);

    batch.end_ms = 500;  /* Rejected without changing accumulated statistics. */
    assert(performance_record(&stats, &batch) == -1);
    batch.end_ms = NAN;
    assert(performance_record(&stats, &batch) == -1);
    batch.end_ms = 6000;
    batch.oil_kg = -1;
    assert(performance_record(&stats, &batch) == -1);
    assert(stats.batches_done == 2);
    near(stats.total_oil_kg, 8);
    batch.oil_kg = 5;
    batch.start_ms = 999;
    assert(performance_record(&stats, &batch) == -1);
    batch.start_ms = 1000;
    batch.stage = (StageId)NUM_STAGES;
    assert(performance_record(&stats, &batch) == -1);
    near(performance_avg_latency_ms(&stats), 4000);
    near(performance_throughput_per_min(&stats, NAN), 0);
    assert(performance_update_gui(&stats, 999, &gui) == -1);
    assert(performance_init(NULL, 0) == -1);
    assert(performance_init(&stats, NAN) == -1);
    assert(performance_record(NULL, &batch) == -1);
    near(performance_speedup(10000, 2500), 4);
    near(performance_speedup(2500, 10000), 0.25);
    near(performance_speedup(10000, 0), 0);
    near(performance_speedup(NAN, 1), 0);
    puts("Performance tests passed");
    return 0;
}
