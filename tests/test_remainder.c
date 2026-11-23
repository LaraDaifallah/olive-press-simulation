#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "stages.h"

/* Fixed inputs isolate the final-chunk behavior from random variation. */
int main(void)
{
    Config cfg = {0};
    cfg.chunk_kg = (FloatRange){10, 10};
    cfg.temp_c[STAGE_RECEPTION] = (FloatRange){20, 20};
    cfg.pressure_bar[STAGE_RECEPTION] = (FloatRange){1, 1};
    Container container = {.id = 2, .remaining_kg = 25};
    const float expected[] = {10, 10, 5};
    float total = 0;
    Batch batch;
    for (int i = 0; i < 3; ++i) {
        assert(stage_reception(&container, &batch, i, &cfg) == 1);
        assert(fabsf(batch.initial_kg - expected[i]) < 0.0001f);
        assert(batch.container_id == 2 && batch.id == i);
        assert(container.remaining_kg >= 0);
        total += batch.initial_kg;
    }
    assert(fabsf(total - 25) < 0.0001f);
    assert(container.remaining_kg == 0);
    assert(stage_reception(&container, &batch, 3, &cfg) == 0);
    puts("Edge 1 passed: 25 kg becomes 10 + 10 + 5, then no new batch");
    return 0;
}
