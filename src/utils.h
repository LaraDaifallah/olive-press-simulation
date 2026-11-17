/*
 * utils.h - random helpers.
 */
#ifndef UTILS_H
#define UTILS_H

#include "common.h"

/* Call ONCE at the start of EVERY process (after fork/exec),
 * otherwise all children generate the same "random" numbers. */
void  seed_random(void);

int   rand_int(IntRange r);       /* uniform in [min, max] (max included) */
float rand_float(FloatRange r);   /* uniform in [min, max]                */

const char *stage_name(StageId s);

double now_ms(void);              /* current time in milliseconds (wall clock) */

#endif /* UTILS_H */
