/*
 * common.h
 * Shared definitions for the Olive Press simulation (ENCS4330 - Project #1).
 *
 * >>> THIS FILE IS THE TEAM CONTRACT. Do not change it alone. <<<
 *
 * Every struct here is FIXED-SIZE (no pointers), so a whole struct can be
 * sent through a pipe/FIFO with a single
 *     write(fd, &batch, sizeof(Batch));
 * and received with
 *     read(fd, &batch, sizeof(Batch));
 */
#ifndef COMMON_H
#define COMMON_H

#include <signal.h>
#include <limits.h>             /* PIPE_BUF */

/* ======================================================================
 *  1. Names shared by everyone (use these macros, never the raw values)
 * ====================================================================== */

/* FIFOs: created by the Supervisor (mkfifo), removed at shutdown (unlink) */
#define FIFO_QC         "/tmp/olive_qc_fifo"    /* 6 stages -> Quality Control */
#define FIFO_GUI        "/tmp/olive_gui_fifo"   /* Quality Control -> GUI      */

/* Signals */
#define SIG_BELT_STOP   SIGUSR1     /* Reception -> Cleaning : belt stopped    */
#define SIG_BELT_RESUME SIGUSR2     /* Reception -> Cleaning : belt resumed    */
#define SIG_QC_ALARM    SIGUSR1     /* QC -> Supervisor : read AlarmMsg pipe   */
#define SIG_SHUTDOWN    SIGTERM     /* Supervisor -> everyone : clean exit     */
/* Also used by the Supervisor only: SIGINT (Ctrl+C), SIGALRM (sim time
 * over), SIGCHLD (a child died). ALL children must ignore SIGINT. */

/* ======================================================================
 *  2. Stages
 * ====================================================================== */
typedef enum {
    STAGE_RECEPTION = 0,
    STAGE_CLEANING,
    STAGE_WASHING,
    STAGE_CRUSHING,
    STAGE_MALAXATION,
    STAGE_PRESSING,
    NUM_STAGES              /* = 6, handy for arrays */
} StageId;

/* ======================================================================
 *  3. Configuration (filled by the config-file parser)
 * ====================================================================== */
typedef struct { int   min, max; } IntRange;
typedef struct { float min, max; } FloatRange;

typedef struct {
    /* simulation control */
    int        num_containers;              /* NUM_CONTAINERS                  */
    int        sim_duration_sec;            /* SIM_DURATION_SEC  (0 = no limit)*/
    int        max_alarms;                  /* MAX_ALARMS -> shutdown          */
    float      fault_prob_pct;              /* FAULT_PROB_PCT per batch/stage  */
    int        workers[NUM_STAGES];         /* <STAGE>_WORKERS (default 1)     */

    /* reception */
    FloatRange container_kg;                /* CONTAINER_KG                    */
    FloatRange chunk_kg;                    /* CHUNK_KG                        */

    /* per stage: <STAGE>_TIME_MS, <STAGE>_TEMP_C, <STAGE>_PRESSURE */
    IntRange   stage_time_ms[NUM_STAGES];
    FloatRange temp_c[NUM_STAGES];          /* NORMAL range (QC checks this)   */
    FloatRange pressure_bar[NUM_STAGES];    /* NORMAL range (QC checks this)   */

    /* process ratios */
    FloatRange debris_pct;                  /* DEBRIS_PCT                      */
    FloatRange wash_loss_pct;               /* WASH_LOSS_PCT                   */
    FloatRange water_per_kg;                /* WATER_PER_KG                    */
    FloatRange oil_pct;                     /* OIL_PCT                         */
    FloatRange veg_water_pct;               /* VEG_WATER_PCT                   */
} Config;

/* ======================================================================
 *  4. Messages that travel between processes
 * ====================================================================== */

/* One batch of olives: stage -> next stage (pipe) and stage -> QC (FIFO) */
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

    /* timing for latency / throughput (ms since epoch, see now_ms()) */
    double  start_ms;                   /* set by Reception                     */
    double  end_ms;                     /* set by Pressing                      */
} Batch;

/* Quality Control -> Supervisor (pipe), sent together with SIG_QC_ALARM */
typedef enum {
    ALARM_TEMPERATURE = 0,
    ALARM_PRESSURE,
    ALARM_TIMEOUT,
    ALARM_STAGE_DOWN
} AlarmType;

typedef struct {
    int       batch_id;
    StageId   stage;
    AlarmType type;
    float     value;                    /* the bad reading                      */
} AlarmMsg;

/* Quality Control -> GUI (FIFO_GUI) */
typedef enum {
    STATE_IDLE = 0,
    STATE_WORKING,
    STATE_STOPPED,                      /* e.g. belt stopped                    */
    STATE_ALARM
} StageState;

typedef struct {
    StageState state[NUM_STAGES];
    int        current_batch[NUM_STAGES];   /* -1 = empty                       */
    int        batches_done;
    int        alarms;
    float      total_oil_kg;
    float      avg_latency_ms;
    float      throughput_per_min;
} GuiStatus;

/* ======================================================================
 *  5. Local data (not sent between processes)
 * ====================================================================== */
typedef struct {
    int   id;
    float remaining_kg;                 /* the "sensor" reads this */
} Container;

/* Every message must fit in PIPE_BUF so each write() is atomic
 * (several stages write to FIFO_QC at the same time). */
_Static_assert(sizeof(Batch)     <= PIPE_BUF, "Batch too big for atomic write");
_Static_assert(sizeof(AlarmMsg)  <= PIPE_BUF, "AlarmMsg too big");
_Static_assert(sizeof(GuiStatus) <= PIPE_BUF, "GuiStatus too big");

#endif /* COMMON_H */
