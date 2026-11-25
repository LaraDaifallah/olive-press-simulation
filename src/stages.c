/*
 * stages.c
 * What each stage of the press does to a batch.
 *
 * Original production logic with interruptible
 * processing-time simulation.
 */

#include <string.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>

#include "stages.h"
#include "utils.h"

/*
 * Optional processing checkpoint.
 *
 * Standalone tests can run without a checkpoint.
 * Production workers can register a checkpoint
 * for shutdown and conveyor synchronization.
 */

typedef int (*WorkCheckpoint)(StageId, const Batch *);

static WorkCheckpoint work_checkpoint = NULL;

void stages_set_checkpoint(
    int (*checkpoint)(StageId, const Batch *))
{
    work_checkpoint = checkpoint;
}

/*
 * Simulate active processing time.
 *
 * Time spent waiting for the conveyor is excluded
 * from the required processing duration.
 */
static void simulate_processing_time(
    StageId s,
    const Batch *b,
    int duration_ms)
{
    const long slice_ms = 10;

    long remaining_ms = duration_ms;

    while (remaining_ms > 0) {

        if (work_checkpoint != NULL &&
            !work_checkpoint(s, b))
            return;

        long current_ms =
            remaining_ms < slice_ms
                ? remaining_ms
                : slice_ms;

        struct timespec requested;
        struct timespec remaining;

        requested.tv_sec = current_ms / 1000;

        requested.tv_nsec =
            (current_ms % 1000) * 1000000L;

        while (nanosleep(
                   &requested,
                   &remaining) == -1) {

            if (errno != EINTR)
                return;

            if (work_checkpoint != NULL &&
                !work_checkpoint(s, b))
                return;

            requested = remaining;
        }

        remaining_ms -= current_ms;
    }

    if (work_checkpoint != NULL)
        work_checkpoint(s, b);
}

/*
 * Every stage generates its processing time,
 * temperature and pressure from the configuration.
 */
static void simulate_work(
    StageId s,
    Batch *b,
    const Config *cfg)
{
    b->stage = s;

    b->proc_time_ms[s] =
        rand_int(cfg->stage_time_ms[s]);

    b->temp_c[s] =
        rand_float(cfg->temp_c[s]);

    b->pressure_bar[s] =
        rand_float(cfg->pressure_bar[s]);

    simulate_processing_time(
        s,
        b,
        b->proc_time_ms[s]
    );
}

/* Initialize a container using the configured mass range. */
void container_init(
    Container *c,
    int id,
    const Config *cfg)
{
    c->id = id;

    c->remaining_kg =
        rand_float(cfg->container_kg);
}

/* Container sensor. */
int sensor_has_olives(const Container *c)
{
    return c->remaining_kg > 0.0f;
}

/*
 * Reception:
 * Extract a small batch from the container.
 */
int stage_reception(
    Container *c,
    Batch *b,
    int batch_id,
    const Config *cfg)
{
    if (!sensor_has_olives(c))
        return 0;

    float chunk = rand_float(cfg->chunk_kg);

    /* Preserve the final partial batch. */
    if (chunk > c->remaining_kg)
        chunk = c->remaining_kg;

    c->remaining_kg -= chunk;

    memset(b, 0, sizeof *b);

    b->id = batch_id;
    b->container_id = c->id;

    b->initial_kg = chunk;
    b->weight_kg = chunk;

    b->start_ms = now_ms();

    simulate_work(
        STAGE_RECEPTION,
        b,
        cfg
    );

    return 1;
}

/*
 * Cleaning:
 * Remove leaves, dust and other light debris.
 */
void stage_cleaning(
    Batch *b,
    const Config *cfg)
{
    float removed =
        b->weight_kg *
        rand_float(cfg->debris_pct) / 100.0f;

    b->debris_kg = removed;

    b->weight_kg -= removed;

    simulate_work(
        STAGE_CLEANING,
        b,
        cfg
    );
}

/*
 * Washing:
 * Consume water and remove remaining impurities.
 */
void stage_washing(
    Batch *b,
    const Config *cfg)
{
    b->water_used_l =
        b->weight_kg *
        rand_float(cfg->water_per_kg);

    b->weight_kg -=
        b->weight_kg *
        rand_float(cfg->wash_loss_pct) / 100.0f;

    simulate_work(
        STAGE_WASHING,
        b,
        cfg
    );
}

/*
 * Crushing:
 * Convert olives into paste without changing mass.
 */
void stage_crushing(
    Batch *b,
    const Config *cfg)
{
    simulate_work(
        STAGE_CRUSHING,
        b,
        cfg
    );
}

/*
 * Malaxation:
 * Slowly mix the olive paste.
 */
void stage_malaxation(
    Batch *b,
    const Config *cfg)
{
    simulate_work(
        STAGE_MALAXATION,
        b,
        cfg
    );
}

/*
 * Pressing:
 * Separate the paste into oil, vegetable water
 * and solid pomace.
 */
void stage_pressing(
    Batch *b,
    const Config *cfg)
{
    float paste = b->weight_kg;

    b->oil_kg =
        paste *
        rand_float(cfg->oil_pct) / 100.0f;

    b->veg_water_kg =
        paste *
        rand_float(cfg->veg_water_pct) / 100.0f;

    b->pomace_kg =
        paste -
        b->oil_kg -
        b->veg_water_kg;

    b->weight_kg = 0.0f;

    simulate_work(
        STAGE_PRESSING,
        b,
        cfg
    );

    b->end_ms = now_ms();
}