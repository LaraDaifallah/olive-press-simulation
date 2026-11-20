/* Contract boundary tests: independent of the unfinished process pipeline. */
#include <assert.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "faults.h"
#include "performance.h"
#include "production_summary.h"

static void fault_edges(void)
{
    Config c = {0};
    AlarmMsg a[3];
    for (int s = 0; s < NUM_STAGES; ++s) {
        c.temp_c[s] = (FloatRange){20, 30};
        c.pressure_bar[s] = (FloatRange){1, 5};
        c.stage_time_ms[s] = (IntRange){10, 100};
    }
    for (int s = 0; s < NUM_STAGES; ++s) {
        Batch b = {.id = 12, .stage = (StageId)s};
        b.temp_c[s] = 20; b.pressure_bar[s] = 5; b.proc_time_ms[s] = 100;
        assert(fault_detect(&b, &c, a) == 0);
        b.temp_c[s] = nextafterf(20, -INFINITY);
        assert(fault_detect(&b, &c, a) == 1 && a[0].type == ALARM_TEMPERATURE);
        b.temp_c[s] = nextafterf(30, INFINITY);
        assert(fault_detect(&b, &c, a) == 1);
        b.temp_c[s] = 25;
        b.pressure_bar[s] = nextafterf(1, -INFINITY);
        assert(fault_detect(&b, &c, a) == 1 && a[0].type == ALARM_PRESSURE);
        b.pressure_bar[s] = nextafterf(5, INFINITY);
        assert(fault_detect(&b, &c, a) == 1);
        b.pressure_bar[s] = 2;
        b.proc_time_ms[s] = -1;
        assert(fault_detect(&b, &c, a) == 1 && a[0].type == ALARM_TIMEOUT);
        b.proc_time_ms[s] = 100;
        b.temp_c[s] = INFINITY; b.pressure_bar[s] = -INFINITY;
        assert(fault_detect(&b, &c, a) == 2);
        b.temp_c[s] = 25; b.pressure_bar[s] = 2;
        Batch before = b;
        assert(fault_maybe_inject(&b, &c) == 0);
        assert(memcmp(&b, &before, sizeof b) == 0);
        for (int type = 0; type < 3; ++type) {
            b = before;
            assert(fault_force(&b, &c, (AlarmType)type) == 1);
            for (int other = 0; other < NUM_STAGES; ++other) {
                if (other == s) continue;
                assert(b.temp_c[other] == before.temp_c[other]);
                assert(b.pressure_bar[other] == before.pressure_bar[other]);
                assert(b.proc_time_ms[other] == before.proc_time_ms[other]);
            }
        }
    }
    Batch b = {.stage = STAGE_RECEPTION};
    const float bad_prob[] = {-1, 101, NAN, INFINITY};
    for (size_t i = 0; i < sizeof bad_prob / sizeof *bad_prob; ++i) {
        c.fault_prob_pct = bad_prob[i];
        assert(fault_maybe_inject(&b, &c) == -1);
    }
    c.fault_prob_pct = 0;
    c.temp_c[0] = (FloatRange){30, 20};
    assert(fault_force(&b, &c, ALARM_TEMPERATURE) == -1);
    c.temp_c[0] = (FloatRange){25, 25};
    b.temp_c[0] = 25; b.pressure_bar[0] = 2; b.proc_time_ms[0] = 50;
    assert(fault_detect(&b, &c, a) == 0);
    c.stage_time_ms[0].max = INT_MAX;
    Batch before = b;
    assert(fault_force(&b, &c, ALARM_TIMEOUT) == -1);
    assert(memcmp(&b, &before, sizeof b) == 0);
    c.temp_c[0] = (FloatRange){0, FLT_MAX};
    assert(fault_force(&b, &c, ALARM_TEMPERATURE) == -1);
    b.stage = (StageId)-1;
    assert(fault_detect(&b, &c, a) == -1);
    assert(fault_detect(NULL, &c, a) == -1);
    assert(fault_detect(&before, NULL, a) == -1);
    assert(fault_detect(&before, &c, NULL) == -1);
    puts("Fault boundary cases passed");
}

static void performance_edges(void)
{
    PerformanceStats s;
    assert(performance_init(&s, 0) == 0);
    Batch b = {.stage = STAGE_PRESSING, .start_ms = 0, .end_ms = 0, .oil_kg = 0};
    assert(performance_record(&s, &b) == 1);
    assert(performance_avg_latency_ms(&s) == 0);
    assert(performance_throughput_per_min(&s, 0) == 0);
    PerformanceStats before = s;
    const double bad[] = {-1, NAN, INFINITY};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) {
        b.end_ms = bad[i];
        assert(performance_record(&s, &b) == -1);
        assert(memcmp(&s, &before, sizeof s) == 0);
    }
    b.end_ms = 1; b.oil_kg = NAN;
    assert(performance_record(&s, &b) == -1);
    b.oil_kg = INFINITY;
    assert(performance_record(&s, &b) == -1);
    assert(performance_record(&s, NULL) == -1);
    assert(performance_init(&s, -1) == -1);
    assert(performance_init(&s, INFINITY) == -1);
    s.batches_done = (size_t)-1;
    b.oil_kg = 1;
    assert(performance_record(&s, &b) == -1);
    GuiStatus g = {.alarms = 3}, saved = g;
    assert(performance_update_gui(&s, 1000, &g) == -1);
    assert(memcmp(&g, &saved, sizeof g) == 0);
    s = before;
    s.total_oil_kg = (double)FLT_MAX * 2;
    assert(performance_update_gui(&s, 1000, &g) == -1);
    assert(memcmp(&g, &saved, sizeof g) == 0);
    s = before;
    assert(performance_update_gui(&s, NAN, &g) == -1);
    assert(performance_update_gui(&s, 1000, NULL) == -1);
    assert(performance_speedup(-1, 2) == 0);
    assert(performance_speedup(2, INFINITY) == 0);
    assert(performance_speedup(DBL_MAX, DBL_MIN) == 0);
    puts("Performance boundary cases passed");
}

static void summary_edges(void)
{
    ProductionRecord rows[1003]; /* Uneven work split for 2/4 threads. */
    for (size_t i = 0; i < 1003; ++i)
        rows[i] = (ProductionRecord){(double)(i % 17), (double)(i % 7) / 10};
    const size_t counts[] = {0, 1, 3, 1003};
    for (size_t i = 0; i < sizeof counts / sizeof *counts; ++i) {
        ProductionTotals a = production_summary_serial(rows, counts[i]);
        ProductionTotals b = production_summary_parallel(rows, counts[i]);
        assert(fabs(a.latency_ms - b.latency_ms) <= 1e-9 * fmax(1, fabs(a.latency_ms)));
        assert(fabs(a.oil_kg - b.oil_kg) <= 1e-9 * fmax(1, fabs(a.oil_kg)));
    }
    puts("OpenMP boundary cases passed");
}

int main(void)
{
    fault_edges();
    performance_edges();
    summary_edges();
    return 0;
}
