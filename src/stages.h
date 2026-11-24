/*
 * stages.h
 * what each stage does to a batch, there is no pipes or signals here
 * each stage process reads a batch, calls its function and writes the batch to the next one
 */
#ifndef STAGES_H
#define STAGES_H

#include "common.h"

void container_init(Container *c, int id, const Config *cfg);
int  sensor_has_olives(const Container *c);   // 1 if the container still has olives
int  stage_reception(Container *c, Batch *b, int batch_id, const Config *cfg);

void stage_cleaning  (Batch *b, const Config *cfg);
void stage_washing   (Batch *b, const Config *cfg);
void stage_crushing  (Batch *b, const Config *cfg);
void stage_malaxation(Batch *b, const Config *cfg);
void stage_pressing  (Batch *b, const Config *cfg);

#endif
