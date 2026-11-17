/*
 * stages.c - processing logic of the 6 pipeline stages.
 */
#include <string.h>
#include <unistd.h>
#include "stages.h"
#include "utils.h"

/*
 * Common part of every stage:
 *   - pick a processing time, temperature and pressure from the config ranges
 *   - store them in the batch (Quality Control will check them later)
 *   - "work" (sleep) for that time
 */
static void simulate_work(StageId s, Batch *b, const Config *cfg)
{
    b->stage           = s;
    b->proc_time_ms[s] = rand_int(cfg->stage_time_ms[s]);
    b->temp_c[s]       = rand_float(cfg->temp_c[s]);
    b->pressure_bar[s] = rand_float(cfg->pressure_bar[s]);

    usleep((useconds_t) b->proc_time_ms[s] * 1000);   /* ms -> microseconds */
}

/* ======================= 1. Reception ======================= */

void container_init(Container *c, int id, const Config *cfg)
{
    c->id           = id;
    c->remaining_kg = rand_float(cfg->container_kg);
}

int sensor_has_olives(const Container *c)
{
    return c->remaining_kg > 0.0f;
}

/*
 * The conveyor belt moves one small chunk from the container.
 * Returns 1 if a chunk was loaded into *b, 0 if the container is empty
 * (=> the belt must stop, and Cleaning must be told to stop).
 */
int stage_reception(Container *c, Batch *b, int batch_id, const Config *cfg)
{
    if (!sensor_has_olives(c))
        return 0;

    float chunk = rand_float(cfg->chunk_kg);
    if (chunk > c->remaining_kg)          /* last chunk: take what is left */
        chunk = c->remaining_kg;
    c->remaining_kg -= chunk;

    memset(b, 0, sizeof *b);              /* fresh batch, all fields = 0 */
    b->id           = batch_id;
    b->container_id = c->id;
    b->initial_kg   = chunk;
    b->weight_kg    = chunk;
    b->start_ms     = now_ms();           /* latency starts here */

    simulate_work(STAGE_RECEPTION, b, cfg);
    return 1;
}

/* ======================= 2. Cleaning ======================= */
/* Air blower removes leaves, twigs and dust. */
void stage_cleaning(Batch *b, const Config *cfg)
{
    float removed = b->weight_kg * rand_float(cfg->debris_pct) / 100.0f;
    b->debris_kg  = removed;
    b->weight_kg -= removed;

    simulate_work(STAGE_CLEANING, b, cfg);
}

/* ======================= 3. Washing ======================= */
/* Removes soil; uses water proportional to the weight. */
void stage_washing(Batch *b, const Config *cfg)
{
    b->water_used_l = b->weight_kg * rand_float(cfg->water_per_kg);
    b->weight_kg   -= b->weight_kg * rand_float(cfg->wash_loss_pct) / 100.0f;

    simulate_work(STAGE_WASHING, b, cfg);
}

/* ======================= 4. Crushing ======================= */
/* Olives (with pits) become paste: same weight, different state. */
void stage_crushing(Batch *b, const Config *cfg)
{
    simulate_work(STAGE_CRUSHING, b, cfg);
}

/* ======================= 5. Malaxation ======================= */
/* Slow mixing so oil droplets merge; temperature matters here. */
void stage_malaxation(Batch *b, const Config *cfg)
{
    simulate_work(STAGE_MALAXATION, b, cfg);
}

/* ======================= 6. Pressing / Separation ======================= */
/* Paste is split into oil + vegetable water + pomace (the rest). */
void stage_pressing(Batch *b, const Config *cfg)
{
    float paste = b->weight_kg;

    b->oil_kg       = paste * rand_float(cfg->oil_pct)       / 100.0f;
    b->veg_water_kg = paste * rand_float(cfg->veg_water_pct) / 100.0f;
    b->pomace_kg    = paste - b->oil_kg - b->veg_water_kg;
    b->weight_kg    = 0.0f;                 /* nothing left as paste */

    simulate_work(STAGE_PRESSING, b, cfg);
    b->end_ms = now_ms();                   /* latency ends here */
}
