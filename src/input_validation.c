#include <limits.h>
#include <math.h>
#include "input_validation.h"

static int fail(ValidationError *e, const char *field, const char *reason)
{
    if (e) *e = (ValidationError){field, reason};
    return -1;
}

static int ordered(FloatRange r)
{
    return isfinite(r.min) && isfinite(r.max) && r.min <= r.max;
}

static int percent(FloatRange r)
{
    return ordered(r) && r.min >= 0 && r.max <= 100;
}

int validate_config(const Config *c, ValidationError *e)
{
    if (e) *e = (ValidationError){0};
    if (!c) return fail(e, "config", "null pointer");
    if (c->num_containers < 0) return fail(e, "NUM_CONTAINERS", "must be nonnegative");
    if (c->sim_duration_sec < 0) return fail(e, "SIM_DURATION_SEC", "must be nonnegative");
    if (c->max_alarms < 0) return fail(e, "MAX_ALARMS", "must be nonnegative");
    if (!isfinite(c->fault_prob_pct) || c->fault_prob_pct < 0 || c->fault_prob_pct > 100)
        return fail(e, "FAULT_PROB_PCT", "must be finite and in [0,100]");
    if (!ordered(c->container_kg) || c->container_kg.min < 0)
        return fail(e, "CONTAINER_KG", "must be finite, ordered and nonnegative");
    if (!ordered(c->chunk_kg) || c->chunk_kg.min <= 0)
        return fail(e, "CHUNK_KG", "must be finite, ordered and strictly positive");
    for (int s = 0; s < NUM_STAGES; ++s) {
        if (c->workers[s] < 1) return fail(e, "workers[]", "each stage needs at least one worker");
        IntRange t = c->stage_time_ms[s];
        if (t.min < 0 || t.min > t.max)
            return fail(e, "stage_time_ms[]", "must be ordered and nonnegative");
        /* Protect existing unsigned milliseconds*1000 and rand range arithmetic.
         * This is a software arithmetic bound, not a physical machine limit. */
        if ((unsigned long long)t.max > UINT_MAX / 1000U)
            return fail(e, "stage_time_ms[]", "too large for current stage sleep conversion");
        if (!ordered(c->temp_c[s]))
            return fail(e, "temp_c[]", "must be finite and ordered");
        if (!ordered(c->pressure_bar[s]) || c->pressure_bar[s].min < 0)
            return fail(e, "pressure_bar[]", "must be finite, ordered and nonnegative");
    }
    if (!percent(c->debris_pct)) return fail(e, "DEBRIS_PCT", "must be an ordered range in [0,100]");
    if (!percent(c->wash_loss_pct)) return fail(e, "WASH_LOSS_PCT", "must be an ordered range in [0,100]");
    if (!ordered(c->water_per_kg) || c->water_per_kg.min < 0)
        return fail(e, "WATER_PER_KG", "must be finite, ordered and nonnegative");
    if (!percent(c->oil_pct)) return fail(e, "OIL_PCT", "must be an ordered range in [0,100]");
    if (!percent(c->veg_water_pct)) return fail(e, "VEG_WATER_PCT", "must be an ordered range in [0,100]");
    if ((double)c->oil_pct.max + c->veg_water_pct.max > 100)
        return fail(e, "OIL_PCT + VEG_WATER_PCT", "maximum percentages can produce negative pomace");
    return 0;
}

int validate_batch_completion(const Batch *b, ValidationError *e)
{
    if (e) *e = (ValidationError){0};
    if (!b) return fail(e, "batch", "null pointer");
    if (b->stage < STAGE_RECEPTION || b->stage >= NUM_STAGES)
        return fail(e, "stage", "unknown stage ID");
    if (b->id < 0 || b->container_id < 0)
        return fail(e, "IDs", "batch/container IDs must be nonnegative");
    const float values[] = {b->initial_kg, b->weight_kg, b->debris_kg,
        b->water_used_l, b->oil_kg, b->veg_water_kg, b->pomace_kg};
    for (unsigned i = 0; i < sizeof values / sizeof *values; ++i)
        if (!isfinite(values[i]) || values[i] < 0)
            return fail(e, "material values", "weights and water use must be finite and nonnegative");
    if (!isfinite(b->start_ms) || b->start_ms < 0)
        return fail(e, "start_ms", "must be finite and nonnegative");
    if (!isfinite(b->end_ms) || b->end_ms < 0)
        return fail(e, "end_ms", "must be finite and nonnegative");
    double tolerance = 1e-5 * fmax(1, b->initial_kg);
    if (b->stage != STAGE_PRESSING) {
        if (b->end_ms != 0 || b->oil_kg != 0 || b->veg_water_kg != 0 || b->pomace_kg != 0)
            return fail(e, "completion outputs", "final outputs/end time appear before Pressing");
        if ((double)b->weight_kg + b->debris_kg > b->initial_kg + tolerance)
            return fail(e, "mass", "remaining material plus debris exceeds original input");
    } else {
        if (b->end_ms < b->start_ms)
            return fail(e, "end_ms", "completion precedes start");
        if (b->weight_kg > tolerance)
            return fail(e, "weight_kg", "unseparated paste remains in a completed Pressing message");
        double total = (double)b->oil_kg + b->veg_water_kg + b->pomace_kg + b->debris_kg;
        if (total > b->initial_kg + tolerance)
            return fail(e, "mass", "outputs plus debris exceed original input");
    }
    /* Missing mass can include wash loss; no exact lower bound without snapshots. */
    return 0;
}
