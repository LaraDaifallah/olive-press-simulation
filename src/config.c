// config.c - reads the settings file into a Config, using a table of keys.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stddef.h> // offsetof
#include <strings.h> // strcasecmp
#include "config.h"

#define MAX_LINE 256
#define MAX_KEY 64

// "<STAGE>_WORKERS = auto" is stored as -1, then replaced by balance_workers().
#define AUTO_WORKERS (-1)

// Safety limit for auto workers.
#define MAX_AUTO_WORKERS 8

typedef enum { T_INT, T_FLOAT, T_INT_RANGE, T_FLOAT_RANGE } ValueType;

typedef struct {
    const char *key;
    ValueType type;
    size_t offset; // position of the field inside Config
} KeyDef;

// Keys that are not per-stage
static const KeyDef global_keys[] = {
    { "NUM_CONTAINERS", T_INT, offsetof(Config, num_containers) },
    { "SIM_DURATION_SEC", T_INT, offsetof(Config, sim_duration_sec) },
    { "MAX_ALARMS", T_INT, offsetof(Config, max_alarms) },
    { "FAULT_PROB_PCT", T_FLOAT, offsetof(Config, fault_prob_pct) },
    { "CONTAINER_KG", T_FLOAT_RANGE, offsetof(Config, container_kg) },
    { "CHUNK_KG", T_FLOAT_RANGE, offsetof(Config, chunk_kg) },
    { "DEBRIS_PCT", T_FLOAT_RANGE, offsetof(Config, debris_pct) },
    { "WASH_LOSS_PCT", T_FLOAT_RANGE, offsetof(Config, wash_loss_pct) },
    { "WATER_PER_KG", T_FLOAT_RANGE, offsetof(Config, water_per_kg) },
    { "OIL_PCT", T_FLOAT_RANGE, offsetof(Config, oil_pct) },
    { "VEG_WATER_PCT", T_FLOAT_RANGE, offsetof(Config, veg_water_pct) },
};
#define NUM_GLOBAL_KEYS (int) (sizeof global_keys / sizeof global_keys[0])

// Per-stage keys are "<STAGE><suffix>", e.g. CRUSHING_TIME_MS
static const char *stage_prefix[NUM_STAGES] = {
    "RECEPTION", "CLEANING", "WASHING", "CRUSHING", "MALAXATION", "PRESSING"
};

void config_defaults(Config *c)
{
    memset(c, 0, sizeof *c);

    c->num_containers = 3;
    c->sim_duration_sec = 120;
    c->max_alarms = 5;
    c->fault_prob_pct = 0;

    c->container_kg = (FloatRange) { 200, 300 };
    c->chunk_kg = (FloatRange) { 10, 20 };

    for (int s = 0; s < NUM_STAGES; s++) {
        c->workers[s] = 1; // missing key = 1 worker
        c->stage_time_ms[s] = (IntRange) { 500, 1000 };
        c->temp_c[s] = (FloatRange) { 15, 30 };
        c->pressure_bar[s] = (FloatRange) { 1, 2 };
    }
    c->temp_c[STAGE_MALAXATION] = (FloatRange) { 18, 27 };

    c->debris_pct = (FloatRange) { 1, 3 };
    c->wash_loss_pct = (FloatRange) { 0.5f, 1 };
    c->water_per_kg = (FloatRange) { 0.2f, 0.5f };
    c->oil_pct = (FloatRange) { 12, 18 };
    c->veg_water_pct = (FloatRange) { 40, 50 };
}

// Removes spaces at both ends
static char *trim(char *s)
{
    while (isspace((unsigned char) *s))
        s++;
    char *end = s + strlen(s);
    while (end > s && isspace((unsigned char) end[-1]))
        *--end = '\0';
    return s;
}

// Reads "a" or "a-b" into min/max ("a" gives min = max). Returns 0 if OK, -1 if not.
static int parse_range(const char *text, float *min, float *max)
{
    char *end;

    *min = strtof(text, &end);
    if (end == text)
        return -1; // no number at all

    while (isspace((unsigned char) *end))
        end++;

    if (*end == '\0') { // single value
        *max = *min;
        return 0;
    }
    if (*end != '-')
        return -1;

    const char *second = end + 1;
    *max = strtof(second, &end);
    if (end == second)
        return -1;
    while (isspace((unsigned char) *end))
        end++;
    if (*end != '\0')
        return -1; // garbage after the range

    return (*min <= *max) ? 0 : -1; // "300-200" is an error
}

// Stores the value into the field at cfg + offset.
static int store(Config *cfg, ValueType type, size_t offset, const char *text)
{
    char *field = (char *) cfg + offset;
    float lo, hi;

    if (parse_range(text, &lo, &hi) < 0)
        return -1;

    switch (type) {
    case T_INT:
        if (lo != hi)
            return -1; // a range is not allowed here
        *(int *) field = (int) lo;
        break;
    case T_FLOAT:
        if (lo != hi)
            return -1;
        *(float *) field = lo;
        break;
    case T_INT_RANGE:
        ((IntRange *) field)->min = (int) lo;
        ((IntRange *) field)->max = (int) hi;
        break;
    case T_FLOAT_RANGE:
        ((FloatRange *) field)->min = lo;
        ((FloatRange *) field)->max = hi;
        break;
    }
    return 0;
}

// Finds where a key is stored: sets type and offset, returns 0, or -1 if unknown.
static int find_key(const char *key, ValueType *type, size_t *offset)
{
    for (int i = 0; i < NUM_GLOBAL_KEYS; i++) {
        if (strcmp(key, global_keys[i].key) == 0) {
            *type = global_keys[i].type;
            *offset = global_keys[i].offset;
            return 0;
        }
    }

    // per-stage keys
    char name[MAX_KEY];
    for (int s = 0; s < NUM_STAGES; s++) {
        snprintf(name, sizeof name, "%s_TIME_MS", stage_prefix[s]);
        if (strcmp(key, name) == 0) {
            *type = T_INT_RANGE;
            *offset = offsetof(Config, stage_time_ms) + s * sizeof(IntRange);
            return 0;
        }
        snprintf(name, sizeof name, "%s_TEMP_C", stage_prefix[s]);
        if (strcmp(key, name) == 0) {
            *type = T_FLOAT_RANGE;
            *offset = offsetof(Config, temp_c) + s * sizeof(FloatRange);
            return 0;
        }
        snprintf(name, sizeof name, "%s_PRESSURE", stage_prefix[s]);
        if (strcmp(key, name) == 0) {
            *type = T_FLOAT_RANGE;
            *offset = offsetof(Config, pressure_bar) + s * sizeof(FloatRange);
            return 0;
        }
        snprintf(name, sizeof name, "%s_WORKERS", stage_prefix[s]);
        if (strcmp(key, name) == 0) {
            *type = T_INT;
            *offset = offsetof(Config, workers) + s * sizeof(int);
            return 0;
        }
    }
    return -1;
}

// Checks values that would break the simulation.
static int check(const Config *c, const char *path)
{
    int ok = 1;

    if (c->num_containers < 0) {
        fprintf(stderr, "%s: NUM_CONTAINERS must be >= 0\n", path);
        ok = 0;
    }
    if (c->chunk_kg.min <= 0) {
        fprintf(stderr, "%s: CHUNK_KG must be > 0\n", path);
        ok = 0;
    }
    if (c->fault_prob_pct < 0 || c->fault_prob_pct > 100) {
        fprintf(stderr, "%s: FAULT_PROB_PCT must be 0..100\n", path);
        ok = 0;
    }
    if (c->workers[STAGE_RECEPTION] != 1) {
        // two Receptions would each empty every container: olives counted twice
        fprintf(stderr, "%s: RECEPTION_WORKERS must be 1 (there is one belt)\n", path);
        ok = 0;
    }
    for (int s = 0; s < NUM_STAGES; s++) {
        if (c->workers[s] < 1) {
            fprintf(stderr, "%s: %s_WORKERS must be >= 1\n", path, stage_prefix[s]);
            ok = 0;
        }
        if (c->stage_time_ms[s].min < 0) {
            fprintf(stderr, "%s: %s_TIME_MS must be >= 0\n", path, stage_prefix[s]);
            ok = 0;
        }
    }
    return ok ? 0 : -1;
}

// Average of a range: what a stage takes "usually"
static double avg_ms(IntRange r)
{
    return (r.min + r.max) / 2.0;
}

// Auto workers: enough for each stage to keep up with the belt.
// k = avg(stage time) / avg(belt time), rounded up.
static void balance_workers(Config *c)
{
    double belt = avg_ms(c->stage_time_ms[STAGE_RECEPTION]);
    if (belt < 1)
        belt = 1; // avoid dividing by 0

    for (int s = 0; s < NUM_STAGES; s++) {
        if (c->workers[s] != AUTO_WORKERS)
            continue;
        double need = avg_ms(c->stage_time_ms[s]);
        int k = (int) (need / belt); // round UP: 1.2 workers -> 2
        if (k * belt < need)
            k++;
        if (s == STAGE_RECEPTION || k < 1)
            k = 1; // one belt = one Reception
        if (k > MAX_AUTO_WORKERS)
            k = MAX_AUTO_WORKERS;
        c->workers[s] = k;
    }
}

int load_config(const char *path, Config *cfg)
{
    char line[MAX_LINE];
    int line_no = 0;
    int errors = 0;

    config_defaults(cfg);

    FILE *f = fopen(path, "r");
    if (f == NULL) {
        perror(path);
        return -1;
    }

    while (fgets(line, sizeof line, f) != NULL) {
        line_no++;

        char *hash = strchr(line, '#'); // cut the comment
        if (hash != NULL)
            *hash = '\0';

        char *text = trim(line);
        if (*text == '\0')
            continue; // empty line

        char *eq = strchr(text, '=');
        if (eq == NULL) {
            fprintf(stderr, "%s:%d: missing '='\n", path, line_no);
            errors++;
            continue;
        }
        *eq = '\0';
        char *key = trim(text);
        char *value = trim(eq + 1);

        ValueType type;
        size_t offset;
        if (find_key(key, &type, &offset) < 0) {
            // unknown key: warn but keep going (maybe a key of a newer version)
            fprintf(stderr, "%s:%d: warning: unknown key '%s' ignored\n",
                    path, line_no, key);
            continue;
        }
        size_t w0 = offsetof(Config, workers);
        int is_workers = offset >= w0 && offset < w0 + NUM_STAGES * sizeof(int);
        if (is_workers && strcasecmp(value, "auto") == 0) {
            *(int *) ((char *) cfg + offset) = AUTO_WORKERS;
            continue;
        }
        if (store(cfg, type, offset, value) < 0) {
            fprintf(stderr, "%s:%d: bad value '%s' for %s\n",
                    path, line_no, value, key);
            errors++;
        }
    }
    fclose(f);

    if (errors > 0)
        return -1;
    balance_workers(cfg); // turns every "auto" into a number
    return check(cfg, path);
}

void config_print(const Config *c, FILE *out)
{
    fprintf(out, "NUM_CONTAINERS = %d\n", c->num_containers);
    fprintf(out, "SIM_DURATION_SEC = %d\n", c->sim_duration_sec);
    fprintf(out, "MAX_ALARMS = %d\n", c->max_alarms);
    fprintf(out, "FAULT_PROB_PCT = %g\n", c->fault_prob_pct);
    fprintf(out, "CONTAINER_KG = %g-%g\n", c->container_kg.min, c->container_kg.max);
    fprintf(out, "CHUNK_KG = %g-%g\n", c->chunk_kg.min, c->chunk_kg.max);
    for (int s = 0; s < NUM_STAGES; s++) {
        fprintf(out, "%-10s time %d-%d ms, temp %g-%g C, pressure %g-%g bar, workers %d\n",
                stage_prefix[s],
                c->stage_time_ms[s].min, c->stage_time_ms[s].max,
                c->temp_c[s].min, c->temp_c[s].max,
                c->pressure_bar[s].min, c->pressure_bar[s].max,
                c->workers[s]);
    }
    fprintf(out, "DEBRIS_PCT = %g-%g\n", c->debris_pct.min, c->debris_pct.max);
    fprintf(out, "WASH_LOSS_PCT = %g-%g\n", c->wash_loss_pct.min, c->wash_loss_pct.max);
    fprintf(out, "WATER_PER_KG = %g-%g\n", c->water_per_kg.min, c->water_per_kg.max);
    fprintf(out, "OIL_PCT = %g-%g\n", c->oil_pct.min, c->oil_pct.max);
    fprintf(out, "VEG_WATER_PCT = %g-%g\n", c->veg_water_pct.min, c->veg_water_pct.max);
}

// Predicts the run like a CPU pipeline:
// total = fill (one batch through all stages) + (batches - 1) * bottleneck + swaps.
double config_predict(const Config *c, FILE *out)
{
    double kg = (c->container_kg.min + c->container_kg.max) / 2.0;
    double chunk = (c->chunk_kg.min + c->chunk_kg.max) / 2.0;
    int per_container = (int) (kg / chunk);
    if (per_container * chunk < kg)
        per_container++; // last smaller chunk
    int batches = c->num_containers * per_container;

    double fill = 0, interval = 0;
    int slow = 0;
    for (int s = 0; s < NUM_STAGES; s++) {
        double t = avg_ms(c->stage_time_ms[s]);
        double per_batch = t / c->workers[s]; // k workers share the load
        fill += t;
        if (per_batch > interval) {
            interval = per_batch;
            slow = s;
        }
    }
    double swaps = (c->num_containers > 1 ? c->num_containers - 1 : 0)
                   * avg_ms(c->stage_time_ms[STAGE_RECEPTION]);
    double total = batches > 0 ? fill + (batches - 1) * interval + swaps : 0;
    double serial = batches * fill;

    if (out != NULL) {
        fprintf(out, "Prediction from the config (before running):\n");
        fprintf(out, "  batches            ~%d  (%d containers x ~%d chunks)\n",
                batches, c->num_containers, per_container);
        fprintf(out, "  bottleneck         %s: %.0f ms per batch / %d worker(s) = %.0f ms\n",
                stage_prefix[slow], avg_ms(c->stage_time_ms[slow]),
                c->workers[slow], interval);
        fprintf(out, "  fill time          %.1f s  (first batch out)\n", fill / 1000);
        fprintf(out, "  then               one batch every ~%.0f ms\n", interval);
        fprintf(out, "  total              ~%.1f s   (without pipeline: ~%.1f s, speedup ~%.1fx)\n",
                total / 1000, serial / 1000, total > 0 ? serial / total : 0);
    }
    return total;
}
