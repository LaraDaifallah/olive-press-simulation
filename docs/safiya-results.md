# Safiya: validation and preliminary OpenMP results

Evidence: terminal output supplied by Safiya from her Ubuntu VirtualBox guest
on November 20, 2026. These commands were not run by the Windows authoring agent.

## Functional validation

A clean rebuild completed with GCC using -g -Wall -Wextra. No compiler warnings
or clock-skew warning appear in the supplied clean-build output.

- test_stages completed and reported 18.26 kg of oil for its random workload.
- test_performance printed "Performance tests passed".
- test_faults printed "Fault tests passed".
- test_summary printed "Summary tests passed" when run directly.

These tests validate standalone module behavior, not complete IPC fault recovery.
The random stage test's oil total is an observation, not a fixed expected answer.

## Benchmark method

The benchmark was compiled with -O2 -fopenmp and uses the same synthetic production
records for both implementations. Initialization is outside the timed regions.
After warm-up, seven repetitions alternate execution order. The program checks
serial/parallel totals within tolerance and reports the median for each version.

| Records | OMP_NUM_THREADS | Serial median (ms) | Parallel median (ms) | Speedup |
| ---: | ---: | ---: | ---: | ---: |
| 1,000,000 | 1 | 0.672717 | 0.799360 | 0.842 |
| 1,000,000 | 2 | 0.501239 | 0.264931 | 1.892 |
| 100 | 2 | 0.000063 | 0.000711 | 0.089 |

For one million records both implementations produced total latency
1,499,500,000 ms and total oil 1,950,000 kg. For 100 records the totals were
104,950 ms and 195 kg. These values describe synthetic reporting inputs, not a
physical production run.

## Interpretation for the report

We compared serial and OpenMP production-summary calculations using identical
synthetic records. Each benchmark reported the median of seven repetitions and
checked matching totals within floating-point tolerance. For one million records
with a two-thread limit, OpenMP achieved approximately 1.89 times speedup. With
100 records, parallel overhead outweighed the benefit. A one-thread OpenMP run
was also slower than the ordinary serial loop. These results measure the reporting
calculation rather than end-to-end olive-press pipeline performance.

## Limits and next evidence

- Thread limits are requested settings, not measurements of actual team size.
- VM CPU allocation, host processor, GCC version and Ubuntu version were not
  supplied with the original output. Record these with scripts/run_benchmarks.sh.
- Separate benchmark invocations have different serial times; avoid comparing
  timing numbers across invocations as if machine conditions were identical.
- Sub-millisecond timings, especially the 100-record run, are sensitive to timer
  resolution, VM scheduling and background load. Treat them as preliminary.
- No full-pipeline latency/throughput or fault-reaction results are available yet.
- Integration requires the team's latest stage-process, QC and Supervisor sources,
  plus the agreed continue/discard/retry/shutdown policy for each alarm type.
