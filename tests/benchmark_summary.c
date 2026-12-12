#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <omp.h>
#include "performance.h"

static int compare(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

int main(int argc, char **argv)
{
    size_t n = 1000000;
    if (argc > 2) {
        fprintf(stderr, "Usage: %s [records: 1..5000000]\n", argv[0]);
        return 1;
    }
    if (argc == 2) {
        char *end;
        errno = 0;
        unsigned long value = strtoul(argv[1], &end, 10);
        if (errno || end == argv[1] || *end || value < 1 || value > 5000000) {
            fprintf(stderr, "Record count must be 1..5000000\n");
            return 1;
        }
        n = (size_t)value;
    }
    ProductionRecord *rows = malloc(n * sizeof *rows);
    if (!rows) { perror("malloc"); return 1; }
    /* Identical synthetic workload, initialized outside both timed regions. */
    for (size_t i = 0; i < n; i++)
        rows[i] = (ProductionRecord){1000.0 + i % 1000, 1.0 + (i % 20) * 0.1};
    int threads = omp_get_max_threads();
    ProductionTotals a = production_summary_serial(rows, n);
    ProductionTotals b = production_summary_parallel(rows, n); /* Warm-up. */
    if (fabs(a.latency_ms - b.latency_ms) > 1e-9 * fmax(1, fabs(a.latency_ms)) ||
        fabs(a.oil_kg - b.oil_kg) > 1e-9 * fmax(1, fabs(a.oil_kg))) {
        fprintf(stderr, "Serial/parallel results differ\n");
        free(rows); return 1;
    }
    /* time the same parallel code with 1 thread and with all threads,
     * so the compiler output is the same and only the thread count changes */
    double serial[7], parallel[7];
    for (int repeat = 0; repeat < 7; repeat++) {
        /* Alternate order to reduce consistent first-run bias. */
        for (int step = 0; step < 2; step++) {
            int use_parallel = (repeat + step) % 2;
            double start = omp_get_wtime();
            omp_set_num_threads(use_parallel ? threads : 1);
            ProductionTotals result = production_summary_parallel(rows, n);
            double elapsed = omp_get_wtime() - start;
            if (use_parallel) { b = result; parallel[repeat] = elapsed; }
            else { a = result; serial[repeat] = elapsed; }
        }
        if (fabs(a.latency_ms - b.latency_ms) > 1e-9 * fmax(1, fabs(a.latency_ms)) ||
            fabs(a.oil_kg - b.oil_kg) > 1e-9 * fmax(1, fabs(a.oil_kg))) {
            fprintf(stderr, "Serial/parallel results differ\n");
            free(rows); return 1;
        }
    }
    qsort(serial, 7, sizeof *serial, compare);
    qsort(parallel, 7, sizeof *parallel, compare);
    printf("Synthetic production-summary workload; not end-to-end pipeline speedup\n");
    printf("records=%zu thread_limit=%d repetitions=7\n", n, threads);
    printf("latency_sum_ms=%.3f oil_sum_kg=%.3f\n", b.latency_ms, b.oil_kg);
    printf("one_thread_median_ms=%.6f parallel_median_ms=%.6f\n",
           serial[3] * 1000, parallel[3] * 1000);
    if (parallel[3] > 0) printf("speedup=%.3f\n", serial[3] / parallel[3]);
    free(rows);
    return 0;
}
