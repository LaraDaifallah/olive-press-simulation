/*
 * test_stages.c - tests the stage logic in ONE process (no IPC).
 * The hard-coded values below are for testing only; the real program
 * loads them from the config file (Supervisor's job).
 */
#include <stdio.h>
#include "common.h"
#include "stages.h"
#include "utils.h"

static void test_config(Config *c)
{
    c->num_containers = 2;
    c->container_kg   = (FloatRange){ 40, 60 };
    c->chunk_kg       = (FloatRange){ 10, 20 };

    for (int s = 0; s < NUM_STAGES; s++) {
        c->stage_time_ms[s] = (IntRange){ 10, 50 };      /* fast for testing */
        c->temp_c[s]        = (FloatRange){ 18, 25 };
        c->pressure_bar[s]  = (FloatRange){ 1, 2 };
    }
    c->temp_c[STAGE_MALAXATION]       = (FloatRange){ 25, 30 };
    c->pressure_bar[STAGE_PRESSING]   = (FloatRange){ 100, 400 };

    c->debris_pct     = (FloatRange){ 1, 3 };
    c->wash_loss_pct  = (FloatRange){ 0.5f, 1 };
    c->water_per_kg   = (FloatRange){ 0.2f, 0.5f };
    c->oil_pct        = (FloatRange){ 15, 22 };
    c->veg_water_pct  = (FloatRange){ 40, 50 };
}

int main(void)
{
    Config cfg;
    Container cont;
    Batch b;
    int batch_id = 0;
    float total_oil = 0;

    seed_random();
    test_config(&cfg);

    printf("%-5s %-4s %8s %8s %8s %8s %8s %9s %11s\n",
           "Batch", "Cont", "In(kg)", "Paste", "Oil", "VegWat", "Pomace", "P(bar)", "Latency(ms)");

    for (int k = 0; k < cfg.num_containers; k++) {
        container_init(&cont, k, &cfg);

        while (stage_reception(&cont, &b, batch_id, &cfg)) {
            batch_id++;                 /* only count batches really loaded */
            stage_cleaning(&b, &cfg);
            stage_washing(&b, &cfg);
            stage_crushing(&b, &cfg);
            stage_malaxation(&b, &cfg);
            float paste = b.weight_kg;
            stage_pressing(&b, &cfg);

            printf("%-5d %-4d %8.2f %8.2f %8.2f %8.2f %8.2f %9.1f %11.0f\n",
                   b.id, b.container_id, b.initial_kg, paste,
                   b.oil_kg, b.veg_water_kg, b.pomace_kg,
                   b.pressure_bar[STAGE_PRESSING], b.end_ms - b.start_ms);
            total_oil += b.oil_kg;
        }
        printf("-- container %d empty -> belt stops --\n", k);
    }
    printf("Total oil: %.2f kg\n", total_oil);
    return 0;
}
