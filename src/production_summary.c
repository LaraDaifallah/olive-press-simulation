#include "production_summary.h"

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
    /* From the course reduction example: each thread has private partial sums. */
    #pragma omp parallel for default(none) shared(rows, n) reduction(+:latency, oil) schedule(static)
    for (size_t i = 0; i < n; i++) {
        latency += rows[i].latency_ms;
        oil += rows[i].oil_kg;
    }
    return (ProductionTotals){latency, oil};
}
