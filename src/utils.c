/*
 * utils.c - random helpers (based on the instructor's rand.c / srand.c).
 */
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
#include "utils.h"

void seed_random(void)
{
    /* getpid() differs for every process, time() differs for every run */
    srand((unsigned) (getpid() ^ time(NULL)));
}

int rand_int(IntRange r)
{
    if (r.max <= r.min)                 /* range of one value */
        return r.min;
    /* +1 so that max itself can be produced (the lab example excludes it) */
    return r.min + rand() % (r.max - r.min + 1);
}

float rand_float(FloatRange r)
{
    if (r.max <= r.min)
        return r.min;
    return r.min + (r.max - r.min) * ((float) rand() / (float) RAND_MAX);
}

double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);   /* same clock in every process */
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

const char *stage_name(StageId s)
{
    static const char *names[NUM_STAGES] = {
        "Reception", "Cleaning", "Washing",
        "Crushing", "Malaxation", "Pressing"
    };
    return (s >= 0 && s < NUM_STAGES) ? names[s] : "Unknown";
}
