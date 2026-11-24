/*
 * stages.h
 *
 * Defines the production stages and an optional
 * processing checkpoint for runtime synchronization.
 *
 * Stage functions remain independent of pipes,
 * signals and telemetry.
 */

#ifndef STAGES_H
#define STAGES_H

#include "common.h"

/*
 * Register an optional processing checkpoint.
 *
 * Return 1 to continue processing.
 * Return 0 to interrupt processing.
 *
 * A NULL callback disables checkpoint monitoring.
 */
void stages_set_checkpoint(
    int (*checkpoint)(StageId, const Batch *)
);

/* Container and reception operations. */
void container_init(
    Container *c,
    int id,
    const Config *cfg
);

int sensor_has_olives(const Container *c);

int stage_reception(
    Container *c,
    Batch *b,
    int batch_id,
    const Config *cfg
);

/* Production stages. */
void stage_cleaning(Batch *b, const Config *cfg);

void stage_washing(Batch *b, const Config *cfg);

void stage_crushing(Batch *b, const Config *cfg);

void stage_malaxation(Batch *b, const Config *cfg);

void stage_pressing(Batch *b, const Config *cfg);

#endif