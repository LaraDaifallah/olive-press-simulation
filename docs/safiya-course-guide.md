# Safiya's work using the supplied course examples

## What is ready

- `performance.c/.h`: completed-batch statistics and GUI metric updates.
- `faults.c/.h`: probabilistic or forced temperature, pressure and timeout faults;
  detection converts abnormal readings to existing AlarmMsg messages.
- `production_summary.c/.h`: serial and OpenMP reporting over compact completed
  batch records. The reduction sums oil and latency without shared-sum races.
- Unit tests and an optimized, repeated benchmark.

The shared common.h contract and existing stage functions are unchanged. These
modules are not yet wired into the complete multiprocess simulation, because the
provided project has no Supervisor, stage-process executables, or QC implementation.
Safiya ran the tests and benchmark in her Ubuntu VirtualBox guest. Her supplied
output confirms passing module tests; see safiya-results.md for measured results
and their limits. The Windows authoring terminal remains separate from the guest.

## Connection to the course materials

| Supplied material | Applied idea |
| --- | --- |
| rand/rand.c and rand/srand.c | Draw a fault probability with rand; seed once per process, using the existing seed_random helper. Forced faults avoid dependence on a random sequence in tests. |
| openmp/omp_reduction_1.c | parallel for reduction over independent production records. |
| openmp/omp_time_reduction_for_loop.c | omp_get_wtime around computation; initialize data outside measured regions. |
| openmp/omp_parallelism_overhead_1.c | Measure small and large workloads; threading may be slower. |
| openmp/omp_race_condition_2.c | Avoid concurrent updates to one shared total; use private reduction sums. |
| pipe/pipe1.c and fifo/local.h | Keep the existing fixed-size messages and IPC ownership; helpers do not open new communication channels. |
| signal examples | Preserve SIG_QC_ALARM and SIG_SHUTDOWN from common.h for eventual QC/Supervisor integration. |
| basic fork/exec and args examples | Preserve process separation and existing process arguments; benchmark accepts a checked workload argument. |
| Debugging multi-processing applications.txt and README-1.txt | Compile with -g; use breakpoints and follow-fork debugging as described below. |

These are teaching references, not scripts to run wholesale. Some contain obsolete
signal APIs, deliberate races, uninitialized variables, intentional compile errors,
or large allocations. Their patterns are adapted rather than copied verbatim. Archive
executables are not used. Named-pipe entries in the archives are not source files.

## Run in Ubuntu

Open a terminal in the extracted project directory containing Makefile:

```sh
sudo apt update
sudo apt install build-essential gdb
make clean
make test
make benchmark_summary
OMP_NUM_THREADS=1 ./benchmark_summary 1000000
OMP_NUM_THREADS=2 ./benchmark_summary 1000000
OMP_NUM_THREADS=2 ./benchmark_summary 100
```

Test messages confirmed in Safiya's supplied Ubuntu output:

```text
Performance tests passed
Fault tests passed
Summary tests passed
```

The existing test_stages also prints its production table. Benchmark numbers vary
by machine. The benchmark warms up, alternates serial/parallel timing order, checks
equivalent results within floating-point tolerance and reports medians of seven
repetitions. It uses bounded synthetic records, not actual pipeline output; it is an
offline reporting computation demonstration, not proof of faster oil processing.
For real reporting, collect latency and oil from validated finished Batch messages
into ProductionRecord entries. Live totals should still use performance_record;
there is no need to start threads for every individual batch.

Give the VM at least two virtual CPUs to meaningfully compare two threads when
the host has available cores. Record the VM CPU allocation alongside results. An
OpenMP slowdown on a small run is a valid observation; do not invent a speedup.

## Hook for Shatha: each stage process

After its stage function finishes, before copying the Batch to QC/downstream:

```c
int injected = fault_maybe_inject(&b, &cfg);
if (injected < 0) {
    /* Log invalid configuration; do not silently continue with bad settings. */
}
/* Existing checked writes to QC FIFO and downstream pipe follow. */
```

Call seed_random once in each process as already required. Do not call rand inside
an OpenMP loop. fault_maybe_inject is intended for single-threaded stage event loops.
Probability is per stage visit: 5% at each stage is not 5% for the whole pipeline.
Injected fields remain in the Batch so QC can inspect the completed stage.

Timeout injection changes the REPORTED processing duration only; it does not sleep
longer and cannot demonstrate wall-clock delay or detect a hung process. Real hung
stage detection requires lifecycle/heartbeat data and Supervisor involvement.
ALARM_STAGE_DOWN is not injected by editing a Batch; the Supervisor observes child
failure through SIGCHLD/waitpid. The module deliberately rejects that fault type.

## Hook for Aroob: QC

```c
AlarmMsg alarms[3];
int count = fault_detect(&b, &cfg, alarms);
if (count < 0) {
    /* Log invalid message/configuration. */
}
for (int i = 0; i < count; ++i) {
    /* Write alarms[i] to the existing alarm pipe, handling errors/EINTR.
     * Then notify the Supervisor using SIG_QC_ALARM. */
}
```

Only b.stage is inspected, since later stages have not yet filled their readings.
Multiple bad readings can produce up to three alarms. Normal ranges are inclusive.
QC owns its alarm counter and GUI states; performance_update_gui preserves them.

## Hook for Lara: reactions

Use the team's agreed policy in the Supervisor. This package does not guess
whether one faulty batch should be discarded, retried, or allowed to continue.
Ordinary signals can coalesce, so do not rely on one signal for each AlarmMsg:
drain queued messages in the ordinary event loop. Signal handlers should set flags
or use the team's event-notification design, not print reports or update statistics.
Shutdown must close unused descriptors, terminate/reap children, and unlink FIFOs.
Explicit discarded-batch/recovery semantics may require a coordinated contract change.

## Debug your modules first

```sh
gdb ./test_faults
```

Inside GDB:

```text
break fault_force
run
print type
print b->stage
next
continue
quit
```

For the future multiprocess application, the supplied notes describe both attaching
to children during an #ifdef _DEBUG_ sleep and following forked children. The
current Makefile defines _DEBUG_ with make debug, but no new sleep was added to
these library modules. Put any attach delay in child main functions, not algorithms.
With detach-on-fork off, held processes can block IPC; coordinate inferior scheduling
when debugging the full pipeline. Use ordinary GDB for your own unit-test processes.

## What to send back

Tests and preliminary benchmark output have been received and recorded. To capture
environment details and repeat results, run bash scripts/run_benchmarks.sh and send
the saved results/summary-*.log file. Supply the team's latest QC/Supervisor/stage
sources and agreed alarm reactions to complete actual end-to-end integration.
