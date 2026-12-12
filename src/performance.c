#include <float.h>
#include <limits.h>
#include <math.h>
#include "performance.h"

int performance_init(PerformanceStats *stats, double started_ms)
{
    if (!stats || !isfinite(started_ms) || started_ms < 0)
        return -1;
    *stats = (PerformanceStats){ .started_ms = started_ms };
    return 0;
}

int performance_record(PerformanceStats *stats, const Batch *batch)
{
    if (!stats || !batch)
        return -1;
    if (batch->stage < STAGE_RECEPTION || batch->stage >= NUM_STAGES)
        return -1;
    if (batch->stage != STAGE_PRESSING)
        return 0;
    if (!isfinite(batch->start_ms) || !isfinite(batch->end_ms) ||
        batch->start_ms < stats->started_ms ||
        batch->end_ms < batch->start_ms ||
        !isfinite(batch->oil_kg) || batch->oil_kg < 0)
        return -1;

    double latency = batch->end_ms - batch->start_ms;
    double total_latency = stats->total_latency_ms + latency;
    double total_oil = stats->total_oil_kg + batch->oil_kg;
    if (stats->batches_done == (size_t)-1 ||
        !isfinite(total_latency) || !isfinite(total_oil))
        return -1;

    stats->batches_done++;
    stats->total_latency_ms = total_latency;
    stats->total_oil_kg = total_oil;
    return 1;
}

double performance_avg_latency_ms(const PerformanceStats *stats)
{
    return stats && stats->batches_done
        ? stats->total_latency_ms / stats->batches_done : 0;
}

double performance_throughput_per_min(const PerformanceStats *stats,
                                      double observed_ms)
{
    if (!stats || !isfinite(observed_ms) || observed_ms <= stats->started_ms)
        return 0;
    return (double)stats->batches_done / (observed_ms - stats->started_ms)
           * 60000.0;
}


int performance_update_gui(const PerformanceStats *stats, double observed_ms,
                           GuiStatus *status)
{
    if (!stats || !status || !isfinite(observed_ms) ||
        observed_ms < stats->started_ms)
        return -1;
    double average = performance_avg_latency_ms(stats);
    double throughput = performance_throughput_per_min(stats, observed_ms);
    if (stats->batches_done > INT_MAX ||
        !isfinite(average) || average > FLT_MAX ||
        !isfinite(throughput) || throughput > FLT_MAX ||
        stats->total_oil_kg > FLT_MAX)
        return -1;
    status->batches_done = (int)stats->batches_done;
    status->total_oil_kg = (float)stats->total_oil_kg;
    status->avg_latency_ms = (float)average;
    status->throughput_per_min = (float)throughput;
    return 0;
}

// production summary, build with -fopenmp for the parallel one
ProductionTotals production_summary_serial(const ProductionRecord *rows, size_t n)
{
    double latency = 0, oil = 0;
    for (size_t i = 0; i < n; i++) {
        latency += rows[i].latency_ms;
        oil += rows[i].oil_kg;
    }
    return (ProductionTotals){latency, oil};
}

ProductionTotals production_summary_parallel(const ProductionRecord *rows, size_t n)
{
    double latency = 0, oil = 0;
    /* From the course reduction example: each thread has private partial sums.
     * if(): small inputs stay on one thread, starting threads costs more than the sum. */
#ifdef _OPENMP
    #pragma omp parallel for if(n >= SUMMARY_PARALLEL_MIN) default(none) shared(rows, n) \
        reduction(+:latency, oil) schedule(static)
#endif
    for (size_t i = 0; i < n; i++) {
        latency += rows[i].latency_ms;
        oil += rows[i].oil_kg;
    }
    return (ProductionTotals){latency, oil};
}
