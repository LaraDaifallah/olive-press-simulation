# Safiya: performance module

Implemented independently of the unfinished IPC pipeline. `common.h`, stage
logic, and the shared clock helper are unchanged.

## Build and check on Linux

```sh
make test_performance
./test_performance
make test
```

Safiya's supplied Ubuntu VirtualBox output confirms the tests passed. See
safiya-results.md. Tests have not been executed in the Windows authoring environment.

## Integration with QC and Supervisor

Link `src/performance.o` into each process that uses these helpers. Each process
owns its own statistics instance; never send PerformanceStats through a FIFO.

```c
PerformanceStats stats;
if (performance_init(&stats, now_ms()) != 0) {
    /* report initialization failure */
}

/* Once per received Batch, in the process's ordinary event loop: */
int result = performance_record(&stats, &batch);
if (result < 0) {
    /* log malformed completion */
}
if (performance_update_gui(&stats, now_ms(), &status) != 0) {
    /* log invalid timestamp or values that exceed GuiStatus capacity */
}
```

QC may pass every stage update: only a Pressing update is counted. The Supervisor
may use the same helper for its completed-batch pipe and final report. Initialize
before Reception can create batches. Separate processes starting their timers at
different instants will have different throughput windows; agree on one run start
timestamp if the GUI and report must match exactly.

Each completion must be delivered once. This module does not retain batch IDs or
deduplicate replayed messages. It accepts out-of-order IDs for parallel workers.
If retries are added, the receiving process must suppress duplicate completions.
Faulty/discarded batches must not be sent as successful Pressing completions;
the existing Batch message has no explicit success/discard flag.

`performance_update_gui` changes only batches_done, total_oil_kg,
avg_latency_ms, and throughput_per_min. Aroob retains control of stage states,
current batches, and alarms. Completion-only updates cannot establish exact
real-time working/idle states without additional lifecycle events.

## Meaning of the numbers

- Latency includes stage work and waiting between Reception and Pressing.
- Average latency covers completed batches only; an empty run returns zero.
- Throughput is completed batches per minute since initialization, including
  startup and stalls. Capture a final observation time once at run end so a
  later report does not accidentally include time spent printing or shutting down.
- Speedup compares positive elapsed runtimes for identical workloads. Zero is
  returned for invalid runtimes; display this as unavailable, not measured speedup.

The current `now_ms()` uses CLOCK_REALTIME. Keep all input timestamps on this
clock for now. A coordinated migration to CLOCK_MONOTONIC across all processes
is recommended before benchmarks; change the epoch-based comment in common.h
at the same time. Never mix monotonic and epoch timestamps in one measurement.

## Next work

1. Integrate the module into QC and Supervisor when those files are available.
2. Wire the new fault helpers into stage/QC processes using safiya-course-guide.md.
3. Benchmark serial/pipeline/extra-worker runs using identical work and no faults.
4. Run the new serial/OpenMP production-summary benchmark; then connect real records.

For reproducible benchmarks, time/PID seeding in the current random helper is
insufficient: use pre-generated identical batch inputs and stage durations, or
agree on per-batch deterministic random generation. Report repetitions and median
runtime, and separate pipeline speedup from OpenMP speedup.
