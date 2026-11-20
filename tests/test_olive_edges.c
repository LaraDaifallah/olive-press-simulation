#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include "stages.h"
#include "faults.h"

static Config fixed_config(void)
{
    Config c = {0};
    c.chunk_kg = (FloatRange){10, 10};
    c.container_kg = (FloatRange){25, 25};
    c.debris_pct = (FloatRange){2, 2};
    c.wash_loss_pct = (FloatRange){1, 1};
    c.water_per_kg = (FloatRange){0.3f, 0.3f};
    c.oil_pct = (FloatRange){20, 20};
    c.veg_water_pct = (FloatRange){45, 45};
    for (int s = 0; s < NUM_STAGES; ++s) {
        c.temp_c[s] = (FloatRange){20, 30};
        c.pressure_bar[s] = (FloatRange){1, 5};
        /* Zero-duration fixtures: these tests check mass accounting, not time. */
        c.stage_time_ms[s] = (IntRange){0, 0};
    }
    return c;
}

static void near(double got, double expected)
{
    assert(fabs(got - expected) <= 1e-5 * fmax(1.0, fabs(expected)));
}

static void reception_edges(void)
{
    Config c = fixed_config();
    Container cont;
    Batch b = {.id = 99};
    container_init(&cont, 3, &c);
    near(cont.remaining_kg, 25);
    double total = 0;
    const double expected[] = {10, 10, 5};
    for (int i = 0; i < 3; ++i) {
        assert(stage_reception(&cont, &b, i, &c) == 1);
        near(b.initial_kg, expected[i]);
        assert(b.id == i && b.container_id == 3);
        assert(b.stage == STAGE_RECEPTION);
        assert(b.oil_kg == 0 && b.end_ms == 0);
        assert(cont.remaining_kg >= 0);
        total += b.initial_kg;
    }
    near(total, 25);
    assert(!sensor_has_olives(&cont));
    assert(stage_reception(&cont, &b, 4, &c) == 0);
    cont.remaining_kg = 0;
    assert(stage_reception(&cont, &b, 5, &c) == 0);
    cont.remaining_kg = FLT_EPSILON;
    assert(stage_reception(&cont, &b, 6, &c) == 1);
    assert(b.initial_kg > 0 && cont.remaining_kg == 0);
    assert(stage_reception(&cont, &b, 7, &c) == 0);
    puts("Reception: empty, exact chunks, small final chunk and tiny remainder passed");
}

static void material_edges(void)
{
    Config c = fixed_config();
    const float weights[] = {0, FLT_EPSILON, 10, 10000};
    for (size_t i = 0; i < sizeof weights / sizeof *weights; ++i) {
        Batch b = {.id = 8, .container_id = 2, .weight_kg = weights[i]};
        stage_cleaning(&b, &c);
        near(b.debris_kg + b.weight_kg, weights[i]);
        double before_wash = b.weight_kg;
        stage_washing(&b, &c);
        near(b.water_used_l, before_wash * 0.3);
        near(b.weight_kg, before_wash * 0.99);
        double paste = b.weight_kg;
        stage_crushing(&b, &c);
        near(b.weight_kg, paste);
        stage_malaxation(&b, &c);
        near(b.weight_kg, paste);
        stage_pressing(&b, &c);
        assert(b.stage == STAGE_PRESSING && b.weight_kg == 0);
        assert(b.oil_kg >= 0 && b.veg_water_kg >= 0 && b.pomace_kg >= 0);
        near(b.oil_kg + b.veg_water_kg + b.pomace_kg, paste);
        assert(b.id == 8 && b.container_id == 2);
    }
    c.debris_pct = (FloatRange){100, 100};
    Batch b = {.weight_kg = 10};
    stage_cleaning(&b, &c);
    near(b.debris_kg, 10); near(b.weight_kg, 0);
    c.debris_pct = (FloatRange){0, 0};
    b.weight_kg = 10;
    stage_cleaning(&b, &c);
    near(b.debris_kg, 0); near(b.weight_kg, 10);
    c.wash_loss_pct = (FloatRange){100, 100};
    stage_washing(&b, &c);
    near(b.weight_kg, 0);
    c.oil_pct = (FloatRange){0, 0};
    c.veg_water_pct = (FloatRange){100, 100};
    b.weight_kg = 10;
    stage_pressing(&b, &c);
    near(b.oil_kg, 0); near(b.veg_water_kg, 10); near(b.pomace_kg, 0);
    puts("Materials: cleaning/washing limits, zero input and output mass balance passed");
}

static void equipment_reading_scenarios(void)
{
    /* Observable symptoms only: the current Batch contract has no motor,
     * water-level, belt-speed or contamination sensors. No claim of diagnosis. */
    const char *names[] = {
        "Reception belt delay symptom", "Cleaning blower delay symptom",
        "Washing pressure anomaly symptom", "Crushing overload pressure symptom",
        "Malaxation overheating symptom", "Pressing pressure-loss symptom"
    };
    Config c = fixed_config();
    for (int s = 0; s < NUM_STAGES; ++s) {
        Batch b = {.id = 10 + s, .stage = (StageId)s};
        b.temp_c[s] = 25; b.pressure_bar[s] = 2;
        AlarmType expected;
        if (s <= STAGE_CLEANING) {
            b.proc_time_ms[s] = 1;
            expected = ALARM_TIMEOUT;
        } else if (s == STAGE_MALAXATION) {
            b.temp_c[s] = 31;
            expected = ALARM_TEMPERATURE;
        } else {
            b.pressure_bar[s] = s == STAGE_PRESSING ? 0 : 6;
            expected = ALARM_PRESSURE;
        }
        AlarmMsg alarms[3];
        assert(fault_detect(&b, &c, alarms) == 1);
        assert(alarms[0].type == expected && alarms[0].stage == (StageId)s);
        assert(alarms[0].batch_id == b.id);
        printf("Reading scenario passed: %s\n", names[s]);
    }
}

int main(void)
{
    reception_edges();
    material_edges();
    equipment_reading_scenarios();
    return 0;
}
