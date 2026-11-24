/*
 * stages.c
 * what each stage of the press does to a batch
 */
#include <string.h>
#include <unistd.h>
#include "stages.h"
#include "utils.h"

// every stage takes a random time, temperature and pressure from the config
// we save them in the batch so qc can check them, then we sleep like we are working
static void simulate_work(StageId s, Batch *b, const Config *cfg)
{
    b->stage           = s;
    b->proc_time_ms[s] = rand_int(cfg->stage_time_ms[s]);
    b->temp_c[s]       = rand_float(cfg->temp_c[s]);
    b->pressure_bar[s] = rand_float(cfg->pressure_bar[s]);

    usleep((useconds_t) b->proc_time_ms[s] * 1000);
}


void container_init(Container *c, int id, const Config *cfg)
{
    c->id           = id;
    c->remaining_kg = rand_float(cfg->container_kg);
}

int sensor_has_olives(const Container *c)
{
    return c->remaining_kg > 0.0f;
}

// the belt takes a small part from the container
// returns 0 when the container is empty so the belt has to stop
int stage_reception(Container *c, Batch *b, int batch_id, const Config *cfg)
{
    if (!sensor_has_olives(c))
        return 0;

    float chunk = rand_float(cfg->chunk_kg);
    if (chunk > c->remaining_kg)          // last part, we take what is left
        chunk = c->remaining_kg;
    c->remaining_kg -= chunk;

    memset(b, 0, sizeof *b);
    b->id           = batch_id;
    b->container_id = c->id;
    b->initial_kg   = chunk;
    b->weight_kg    = chunk;
    b->start_ms     = now_ms();           // we use it to measure the latency

    simulate_work(STAGE_RECEPTION, b, cfg);
    return 1;
}

// the air blower removes leaves and dust
void stage_cleaning(Batch *b, const Config *cfg)
{
    float removed = b->weight_kg * rand_float(cfg->debris_pct) / 100.0f;
    b->debris_kg  = removed;
    b->weight_kg -= removed;

    simulate_work(STAGE_CLEANING, b, cfg);
}

// washing removes the soil, more olives need more water
void stage_washing(Batch *b, const Config *cfg)
{
    b->water_used_l = b->weight_kg * rand_float(cfg->water_per_kg);
    b->weight_kg   -= b->weight_kg * rand_float(cfg->wash_loss_pct) / 100.0f;

    simulate_work(STAGE_WASHING, b, cfg);
}

// the olives become paste, the weight stays the same
void stage_crushing(Batch *b, const Config *cfg)
{
    simulate_work(STAGE_CRUSHING, b, cfg);
}

// slow mixing so the small oil drops join together
void stage_malaxation(Batch *b, const Config *cfg)
{
    simulate_work(STAGE_MALAXATION, b, cfg);
}

// we split the paste into oil, water and pomace
void stage_pressing(Batch *b, const Config *cfg)
{
    float paste = b->weight_kg;

    b->oil_kg       = paste * rand_float(cfg->oil_pct)       / 100.0f;
    b->veg_water_kg = paste * rand_float(cfg->veg_water_pct) / 100.0f;
    b->pomace_kg    = paste - b->oil_kg - b->veg_water_kg;
    b->weight_kg    = 0.0f;

    simulate_work(STAGE_PRESSING, b, cfg);
    b->end_ms = now_ms();
}
