#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "input_validation.h"

static Config good(void)
{
    Config c = {0};
    c.chunk_kg = (FloatRange){10, 10};
    c.container_kg = (FloatRange){0, 100};
    c.oil_pct = (FloatRange){10, 20};
    c.veg_water_pct = (FloatRange){40, 50};
    for (int i = 0; i < NUM_STAGES; ++i) {
        c.workers[i] = 1;
        c.stage_time_ms[i] = (IntRange){0, 100};
        c.temp_c[i] = (FloatRange){20, 30};
        c.pressure_bar[i] = (FloatRange){1, 5};
    }
    return c;
}

#define BAD_CONFIG(change, expected) do { \
    Config c = base; change; \
    assert(validate_config(&c, &error) == -1); \
    assert(error.field && error.reason && strcmp(error.field, expected) == 0); \
} while (0)

int main(void)
{
    ValidationError error;
    Config base = good();
    assert(validate_config(&base, &error) == 0 && !error.field);
    BAD_CONFIG(c.chunk_kg.min = 0, "CHUNK_KG");
    BAD_CONFIG(c.container_kg.min = -1, "CONTAINER_KG");
    BAD_CONFIG(c.num_containers = -1, "NUM_CONTAINERS");
    BAD_CONFIG(c.sim_duration_sec = -1, "SIM_DURATION_SEC");
    BAD_CONFIG(c.max_alarms = -1, "MAX_ALARMS");
    BAD_CONFIG(c.fault_prob_pct = NAN, "FAULT_PROB_PCT");
    BAD_CONFIG(c.fault_prob_pct = 101, "FAULT_PROB_PCT");
    BAD_CONFIG(c.workers[3] = 0, "workers[]");
    BAD_CONFIG(c.stage_time_ms[0].min = -1, "stage_time_ms[]");
    BAD_CONFIG(c.stage_time_ms[0].max = INT_MAX, "stage_time_ms[]");
    BAD_CONFIG(c.temp_c[0].max = INFINITY, "temp_c[]");
    BAD_CONFIG(c.pressure_bar[0].min = -1, "pressure_bar[]");
    BAD_CONFIG(c.debris_pct.max = 101, "DEBRIS_PCT");
    BAD_CONFIG(c.wash_loss_pct.min = -1, "WASH_LOSS_PCT");
    BAD_CONFIG(c.water_per_kg.max = NAN, "WATER_PER_KG");
    BAD_CONFIG(c.oil_pct.max = 60, "OIL_PCT + VEG_WATER_PCT");
    assert(validate_config(NULL, &error) == -1);
    assert(validate_config(&base, NULL) == 0);

    Batch b = {.stage = STAGE_PRESSING, .initial_kg = 10,
        .oil_kg = 2, .veg_water_kg = 4, .pomace_kg = 3,
        .debris_kg = 0.5f, .start_ms = 1000, .end_ms = 2000};
    assert(validate_batch_completion(&b, &error) == 0);
    /* Quality anomalies must still reach QC, not vanish in structural filtering. */
    b.temp_c[STAGE_PRESSING] = NAN;
    b.pressure_bar[STAGE_PRESSING] = 9999;
    b.proc_time_ms[STAGE_PRESSING] = -1;
    assert(validate_batch_completion(&b, &error) == 0);
    b.oil_kg = 20;
    assert(validate_batch_completion(&b, &error) == -1 && !strcmp(error.field, "mass"));
    b.oil_kg = 2; b.weight_kg = 1;
    assert(validate_batch_completion(&b, &error) == -1);
    b.weight_kg = 0; b.end_ms = 999;
    assert(validate_batch_completion(&b, &error) == -1);
    b.end_ms = 2000; b.oil_kg = NAN;
    assert(validate_batch_completion(&b, &error) == -1);
    b.oil_kg = -1;
    assert(validate_batch_completion(&b, &error) == -1);
    b = (Batch){.stage = STAGE_RECEPTION, .initial_kg = 10, .weight_kg = 10};
    assert(validate_batch_completion(&b, &error) == 0);
    b.weight_kg = 11;
    assert(validate_batch_completion(&b, &error) == -1);
    b.weight_kg = 10; b.oil_kg = 1;
    assert(validate_batch_completion(&b, &error) == -1);
    b.oil_kg = 0; b.stage = (StageId)-1;
    assert(validate_batch_completion(&b, &error) == -1);
    assert(validate_batch_completion(NULL, &error) == -1);
    b = (Batch){.stage = STAGE_PRESSING}; /* Empty completion is arithmetic-valid. */
    assert(validate_batch_completion(&b, &error) == 0 && !error.field);
    puts("Input validation tests passed");
    return 0;
}
