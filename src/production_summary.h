#ifndef PRODUCTION_SUMMARY_H
#define PRODUCTION_SUMMARY_H
#include <stddef.h>

/* Compact records for offline reporting: avoids retaining the full IPC Batch. */
typedef struct { double latency_ms, oil_kg; } ProductionRecord;
typedef struct { double latency_ms, oil_kg; } ProductionTotals;

/* Records must contain finite, nonnegative values. Caller validates on capture.
 * Both versions process exactly the same records. No random calls or sleeps. */
ProductionTotals production_summary_serial(const ProductionRecord *rows, size_t n);
ProductionTotals production_summary_parallel(const ProductionRecord *rows, size_t n);
#endif
