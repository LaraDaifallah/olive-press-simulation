#ifndef PERFORMANCE_H
#define PERFORMANCE_H

#include <stddef.h>
#include "common.h"

/* Local state owned by one process. Not an IPC message or thread-safe object. */
typedef struct {
    double started_ms;
    size_t batches_done;
    double total_latency_ms;
    double total_oil_kg;
} PerformanceStats;

/* All timestamps must use the same clock and units as Batch.start_ms/end_ms. */
int performance_init(PerformanceStats *stats, double started_ms);

/* Returns 1 if counted, 0 for an unfinished stage, -1 for invalid data.
 * Call once per completed batch. The caller owns duplicate suppression.
 * Completion order may differ from batch ID order with multiple workers. */
int performance_record(PerformanceStats *stats, const Batch *batch);

double performance_avg_latency_ms(const PerformanceStats *stats);
double performance_throughput_per_min(const PerformanceStats *stats,
                                      double observed_ms);

/* Updates only the four production/performance fields; preserves GUI states,
 * current batch IDs and alarms. Returns -1 if values cannot fit GuiStatus. */
int performance_update_gui(const PerformanceStats *stats, double observed_ms,
                           GuiStatus *status);

// production summary, serial and openmp versions
// measured with benchmark_summary: below about 5000 records one thread wins
#define SUMMARY_PARALLEL_MIN 5000

/* Compact records for offline reporting: avoids retaining the full IPC Batch. */
typedef struct { double latency_ms, oil_kg; } ProductionRecord;
typedef struct { double latency_ms, oil_kg; } ProductionTotals;

/* Records must contain finite, nonnegative values. Caller validates on capture.
 * Both versions process exactly the same records. No random calls or sleeps. */
ProductionTotals production_summary_serial(const ProductionRecord *rows, size_t n);
ProductionTotals production_summary_parallel(const ProductionRecord *rows, size_t n);
#endif
