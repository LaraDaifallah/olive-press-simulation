#ifndef TELEMETRY_H
#define TELEMETRY_H

#include <sys/types.h>
#include "common.h"

#define FIFO_TELEMETRY "/tmp/asoura_telemetry_fifo"

typedef enum {
    EVENT_STAGE_START = 0,
    EVENT_STAGE_END,
    EVENT_BELT_STOP,
    EVENT_BELT_RESUME,
    EVENT_STAGE_PAUSE,
    EVENT_STAGE_RESUME,
    EVENT_BATCH_DROPPED,

    /* Container monitoring */
    EVENT_CONTAINER_LOADED,
    EVENT_CONTAINER_UPDATED,
    EVENT_CONTAINER_EMPTY,

    /* Batch transfer */
    EVENT_BATCH_SENT,
    EVENT_BATCH_RECEIVED,

    /* Process lifecycle */
    EVENT_PROCESS_READY,
    EVENT_PROCESS_EXIT,

    /* Quality and supervisor events */
    EVENT_QC_ALARM,
    EVENT_SYSTEM_STOPPING,
    EVENT_SYSTEM_FINISHED

} TelemetryEventType;

typedef struct {

    TelemetryEventType type;
    StageId stage;

    int batch_id;
    int container_id;

    pid_t worker_pid;
    double timestamp_ms;

    /* Sensor readings */
    float temperature_c;
    float pressure_bar;
    int reported_time_ms;

    /* Batch material balance */
    float initial_kg;
    float weight_kg;
    float oil_kg;
    float debris_kg;
    float water_used_l;
    float veg_water_kg;
    float pomace_kg;

    /* Container monitoring */
    float container_initial_kg;
    float container_remaining_kg;

    /* Official QC alarm information */
    AlarmType alarm_type;
    float alarm_value;

    /* Process and system information */
    int exit_status;
    char message[96];

    /* Publisher-side telemetry diagnostics */
    unsigned long sequence;
    unsigned long dropped_events;

} TelemetryEvent;

_Static_assert(
    sizeof(TelemetryEvent) <= PIPE_BUF,
    "Telemetry event too big for atomic write"
);

/* Publish a production event. */
void telemetry_emit(
    TelemetryEventType type,
    StageId stage,
    const Batch *batch
);

/* Publish actual container information. */
void telemetry_emit_container(
    TelemetryEventType type,
    const Container *container,
    float initial_kg
);

/* Publish an official QC alarm. */
void telemetry_emit_alarm(
    const AlarmMsg *alarm
);

/* Publish process or system lifecycle information. */
void telemetry_emit_system(
    TelemetryEventType type,
    StageId stage,
    int exit_status,
    const char *message
);

/* Release the telemetry connection. */
void telemetry_close(void);

#endif