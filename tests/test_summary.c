#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "production_summary.h"

int main(void)
{
    ProductionRecord rows[] = {{3000, 3}, {5000, 5}, {0, 0}};
    ProductionTotals a = production_summary_serial(rows, 3);
    ProductionTotals b = production_summary_parallel(rows, 3);
    assert(fabs(a.latency_ms - 8000) < 1e-8 && fabs(a.oil_kg - 8) < 1e-8);
    assert(fabs(a.latency_ms - b.latency_ms) < 1e-8);
    assert(fabs(a.oil_kg - b.oil_kg) < 1e-8);
    b = production_summary_parallel(NULL, 0);
    assert(b.latency_ms == 0 && b.oil_kg == 0);
    puts("Summary tests passed");
    return 0;
}
