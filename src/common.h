/*
 * common.h
 * Shared definitions for the Olive Press simulation (ENCS4330 - Project #1).
 *
 * IMPORTANT: every struct here is FIXED-SIZE (no pointers), so a whole
 * struct can be sent through a pipe/FIFO with a single
 *     write(fd, &batch, sizeof(Batch));
 * and received with
 *     read(fd, &batch, sizeof(Batch));
 */
#ifndef COMMON_H
#define COMMON_H

/* ---------- Stage identifiers (order = order in the pipeline) ---------- */
typedef enum {
    STAGE_RECEPTION = 0,
    STAGE_CLEANING,
    STAGE_WASHING,
    STAGE_CRUSHING,
    STAGE_MALAXATION,
    STAGE_PRESSING,
    NUM_STAGES              /* = 6, handy for arrays */
} StageId;

/* ---------- Ranges loaded from the config file ---------- */
typedef struct { int   min, max; } IntRange;
typedef struct { float min, max; } FloatRange;

/* ---------- User-defined values (filled by the config-file parser) ---------- */
typedef struct {
    int        num_containers;              /* how many containers of olives   */
    FloatRange container_kg;                /* olives in each container (kg)   */
    FloatRange chunk_kg;                    /* kg moved by the belt each time  */

    IntRange   stage_time_ms[NUM_STAGES];   /* processing time of each stage   */
    FloatRange temp_c[NUM_STAGES];          /* temperature produced per stage  */
    FloatRange pressure_bar[NUM_STAGES];    /* pressure produced per stage     */

    FloatRange debris_pct;                  /* % removed by cleaning           */
    FloatRange wash_loss_pct;               /* % lost (soil) by washing        */
    FloatRange water_per_kg;                /* litres of water per kg washed   */
    FloatRange oil_pct;                     /* % of paste that becomes oil     */
    FloatRange veg_water_pct;               /* % of paste that becomes water   */
} Config;

/* ---------- One batch of olives travelling through the pipeline ---------- */
typedef struct {
    int     id;                         /* batch number                         */
    int     container_id;               /* which container it came from         */
    StageId stage;                      /* last stage that processed it         */

    float   initial_kg;                 /* weight when it left the container    */
    float   weight_kg;                  /* current weight (olives, then paste)  */
    float   debris_kg;                  /* removed in cleaning                  */
    float   water_used_l;               /* used in washing                      */

    float   oil_kg;                     /* outputs of pressing / separation     */
    float   veg_water_kg;
    float   pomace_kg;

    /* readings of each stage -> Quality Control checks these */
    float   temp_c[NUM_STAGES];
    float   pressure_bar[NUM_STAGES];
    int     proc_time_ms[NUM_STAGES];
} Batch;

/* ---------- A container (the Reception process owns it) ---------- */
typedef struct {
    int   id;
    float remaining_kg;                 /* the "sensor" reads this */
} Container;

#endif /* COMMON_H */
