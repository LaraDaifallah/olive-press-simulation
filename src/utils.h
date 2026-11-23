/*
 * utils.h
 * small helpers we use in all the processes
 */
#ifndef UTILS_H
#define UTILS_H

#include "common.h"

// every process calls it once at the start, if not they all get the same numbers
void  seed_random(void);

int   rand_int(IntRange r);       // random number between min and max
float rand_float(FloatRange r);

const char *stage_name(StageId s);

double now_ms(void);              // time now in ms

#endif
