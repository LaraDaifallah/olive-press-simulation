/*
 * stages.h - pure processing logic of the 6 pipeline stages.
 *
 * These functions do NOT know about pipes, FIFOs or signals.
 * Each stage process will simply do:
 *
 *     while (read(in_fd, &b, sizeof b) == sizeof b) {
 *         stage_xxx(&b, &cfg);          // <-- logic from this file
 *         write(out_fd, &b, sizeof b);
 *     }
 */
#ifndef STAGES_H
#define STAGES_H

#include "common.h"

/* ---- Reception ---- */
void container_init(Container *c, int id, const Config *cfg);
int  sensor_has_olives(const Container *c);   /* 1 = keep belt rotating, 0 = stop */
int  stage_reception(Container *c, Batch *b, int batch_id, const Config *cfg);

/* ---- Stages 2..6 ---- */
void stage_cleaning  (Batch *b, const Config *cfg);
void stage_washing   (Batch *b, const Config *cfg);
void stage_crushing  (Batch *b, const Config *cfg);
void stage_malaxation(Batch *b, const Config *cfg);
void stage_pressing  (Batch *b, const Config *cfg);

#endif /* STAGES_H */
