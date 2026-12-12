/*
 * common.h
 * the things all of us use, dont change it without telling the team
 * the structs have no pointers so we can send a whole struct in one write()
 */
#ifndef COMMON_H
#define COMMON_H

#include <signal.h>
#include <limits.h>

// the supervisor makes the fifos at the start and removes them at the end
#define FIFO_QC         "/tmp/olive_qc_fifo"    // stages send batches to qc
#define FIFO_GUI        "/tmp/olive_gui_fifo"   // qc sends the status to the gui

#define SIG_BELT_STOP   SIGUSR1     // reception tells cleaning the belt stopped
#define SIG_BELT_RESUME SIGUSR2     // reception tells cleaning the belt is back
#define SIG_QC_ALARM    SIGUSR1     // qc tells the supervisor there is an alarm
#define SIG_SHUTDOWN    SIGTERM     // supervisor tells everyone to stop
// Supervisor requests a final QC drain only after every stage writer has exited.
// QC acknowledges by closing its alarm pipe after forwarding all queued alarms.
#define SIG_QC_DRAIN    SIGUSR2
// the supervisor also uses SIGINT and SIGCHLD, all children ignore SIGINT

typedef enum {
    STAGE_RECEPTION = 0,
    STAGE_CLEANING,
    STAGE_WASHING,
    STAGE_CRUSHING,
    STAGE_MALAXATION,
    STAGE_PRESSING,
    NUM_STAGES
} StageId;

typedef struct { int   min, max; } IntRange;
typedef struct { float min, max; } FloatRange;

// the values we read from the config file, the key name is next to each one
typedef struct {
    int        num_containers;              // NUM_CONTAINERS
    int        max_in_flight;               // MAX_IN_FLIGHT, batches inside the press at once
    int        max_alarms;                  // MAX_ALARMS
    float      fault_prob_pct;              // FAULT_PROB_PCT
    int        workers[NUM_STAGES];         // <STAGE>_WORKERS, 1 if missing

    FloatRange container_kg;                // CONTAINER_KG
    FloatRange chunk_kg;                    // CHUNK_KG

    // <STAGE>_TIME_MS, <STAGE>_TEMP_C, <STAGE>_PRESSURE
    IntRange   stage_time_ms[NUM_STAGES];
    FloatRange temp_c[NUM_STAGES];          // the normal range, qc checks it
    FloatRange pressure_bar[NUM_STAGES];

    FloatRange debris_pct;                  // DEBRIS_PCT
    FloatRange wash_loss_pct;               // WASH_LOSS_PCT
    FloatRange water_per_kg;                // WATER_PER_KG
    FloatRange oil_pct;                     // OIL_PCT
    FloatRange veg_water_pct;               // VEG_WATER_PCT
} Config;

// one batch of olives, it goes through the pipes and a copy goes to qc
typedef struct {
    int     id;
    int     container_id;
    StageId stage;                      // the last stage that worked on it

    float   initial_kg;
    float   weight_kg;
    float   debris_kg;
    float   water_used_l;

    float   oil_kg;
    float   veg_water_kg;
    float   pomace_kg;

    // the readings of every stage, qc checks them
    float   temp_c[NUM_STAGES];
    float   pressure_bar[NUM_STAGES];
    int     proc_time_ms[NUM_STAGES];

    double  start_ms;                   // reception sets it
    double  end_ms;                     // pressing sets it
} Batch;

// qc writes this to the supervisor and then sends SIG_QC_ALARM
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
    float     value;
} AlarmMsg;

// qc sends this to the gui
typedef enum {
    STATE_IDLE = 0,
    STATE_WORKING,
    STATE_STOPPED,
    STATE_ALARM
} StageState;

typedef struct {
    StageState state[NUM_STAGES];
    int        current_batch[NUM_STAGES];   // -1 if the stage is empty
    int        batches_done;
    int        alarms;
    float      total_oil_kg;
    float      avg_latency_ms;
    float      throughput_per_min;
} GuiStatus;

// only reception uses it, we dont send it
typedef struct {
    int   id;
    float remaining_kg;
} Container;

// a message has to be smaller than PIPE_BUF so two stages writing
// to the same fifo at the same time dont mix their data
_Static_assert(sizeof(Batch)     <= PIPE_BUF, "Batch too big for atomic write");
_Static_assert(sizeof(AlarmMsg)  <= PIPE_BUF, "AlarmMsg too big");
_Static_assert(sizeof(GuiStatus) <= PIPE_BUF, "GuiStatus too big");

#endif
