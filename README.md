# Olive Press Simulation - Safiya's Faults & Performance

Branch: `feature/faults-perf`.

This contribution contains the main fault logic, performance metrics, an OpenMP
comparison and **six focused edge cases**. It replaces the earlier broad coverage
inventory and removes redundant suites and the optional general validation layer.
Basic defensive checks remain in the core modules; they are not separate features
to present. The unchanged team overview is in docs/team-project-readme.md.

## Main functionality

| Module | Responsibility |
| --- | --- |
| faults.c/.h | Generate abnormal readings; detect temperature/pressure outside configured limits and reported duration above max or below zero |
| fault_policy.c/.h | Count unique alarms, request stop at a positive alarm limit, stop immediately for stage-down/invalid events, preserve shutdown state |
| managed_shutdown.c/.h | TERM owned children, wait, KILL survivors, reap and report unresolved children |
| performance.c/.h | Completed count, oil total, latency, throughput, speedup and GUI metric fields |
| production_summary.c/.h | Serial and OpenMP reductions of latency/oil records |

Current helper limits and input checks remain ordinary code correctness measures.
The configuration parser is responsible for complete configuration validation.
The optional input_validation module has been removed to avoid duplicating that
owner's responsibilities; do not retain calls to it when adopting this version.

## Six edge cases to understand and demonstrate

| # | Trigger | Handling | Why it matters | Evidence |
| --- | --- | --- | --- | --- |
| 1 | Container has 25 kg, fixed chunk is 10 kg | Reception produces 10, 10, 5 kg, then returns no batch | Prevents losing the final olives or taking more than exists | test_remainder |
| 2 | Batch 2 finishes before Batch 1 | Accept both completions; compute two batches, 8 kg oil and 4000 ms average in the fixture | Parallel workers need not finish in ID order | test_performance |
| 3 | Same stage reports bad temperature, pressure and time together | Independent checks return all three alarms | One anomaly must not hide another | test_faults |
| 4 | Same batch/stage/type alarm arrives again | Count once, even if its reported value changes | A retransmission must not reach the alarm limit prematurely | test_fault_policy |
| 5 | Three alarm messages but only one signal notification | Read the actual messages; ignore one duplicate; count two unique events | Standard signals are notifications, not a reliable event counter | demo_fault_handling |
| 6 | Worker ignores SIGTERM | Grace deadline, SIGKILL escalation, bounded reaping attempt | Shutdown must not wait forever on an uncooperative child | test_managed_shutdown |

Case 1 tests the team's existing Reception logic, not new olive processing code.
Case 3 is a reading scenario, not mechanical diagnosis. Case 5 is an isolated mock
alarm writer, not the team's full QC/Supervisor. Case 6 cannot guarantee immediate
termination of a process blocked uninterruptibly in the kernel.

## Build and run

Ubuntu tools: GCC, Make and GDB (`sudo apt install build-essential gdb`).

```bash
make clean
make test
make benchmark_summary
OMP_NUM_THREADS=2 ./benchmark_summary 1000000
OMP_NUM_THREADS=2 ./benchmark_summary 100
```

The test command includes ordinary module checks plus the six numbered scenarios.
The older test_handling/test_extended commands are aliases for this same suite.
Keep assertions enabled; do not compile tests with -DNDEBUG.

**Validation status:** Safiya supplied a successful `make clean` / `make test`
run of this six-case package in Ubuntu VirtualBox. All six numbered scenarios,
module tests and the original stage demonstration passed. GCC showed no compiler
warnings. Make reported future file timestamps (clock skew); refresh timestamps
after synchronizing the VM clock to restore reliable incremental builds. This
is user-supplied test evidence, not execution in the Windows authoring environment.

## Metrics and OpenMP

Latency = end - start. Average latency includes completed batches only.
Throughput = completed batches / elapsed milliseconds * 60000.
Speedup = serial runtime / parallel runtime for identical inputs.

The benchmark compares serial and OpenMP production summaries using reduction,
identical synthetic inputs, warm-up and median times across seven repetitions.
Safiya's earlier run measured 1.892x for one million records with a requested
two-thread limit, but 0.089x for 100 records. Small-workload overhead is part of
the performance explanation, not an additional fault scenario. These numbers are
not end-to-end pipeline speedup or measurements of actual OpenMP team size.

## Integration contract and limits

- common.h and original stages/utils are unchanged.
- Stage owners call injection before sending the Batch to QC/downstream.
- QC calls detection and sends all AlarmMsg records; a signal only notifies.
- Supervisor owns policy and shutdown. Use one waitpid owner and exact child PIDs.
- Positive alarm limit 1 means first-alarm stop; larger limits count unique alarms.
  Zero has no agreed policy meaning and is rejected at policy initialization.
- Supervisor still owns FIFO/descriptor cleanup and final reporting. A blocked
  child may require force termination; guaranteed data draining is not provided.
- PerformanceStats assumes each completed batch is passed once. Alarm deduplication
  is not completion deduplication or proof of product approval.
- Reported-time injection is not a hung-process watchdog. No automatic repair,
  retry, quality/discard transport or recovery/restart is claimed.
- The shared time helper remains CLOCK_REALTIME; changing it requires coordination.
  Shutdown deadlines already use CLOCK_MONOTONIC.

Production integration with the team's stage processes, QC, Supervisor and GUI
remains pending. Do not infer complete system correctness from standalone tests.

Lara's Supervisor has now been imported and wired to these helpers in this working
copy, with a two-channel poll loop and retained stream records. Run
`make supervisor stubs` and see [team-integration.md](docs/team-integration.md) for
the exact reviewed commits and test commands. This integration has not yet been
compiled/run; the fetched QC/GUI branch contains no QC/GUI implementation.

## Connection to the supplied course resources

rand/srand informs injection; fork/pipe/signal examples inform the alarm demo and
child shutdown tests; OpenMP reduction/timing examples inform the computation;
-g and GDB follow the supplied debugging notes. Signal handlers only set flags;
actual decisions run in ordinary control flow. No extra threads are added to control.

## Discussion preparation

For each of the six cases explain: input, failure risk, function/condition, response
and test assertion. Study faults and performance first, then policy/IPC/shutdown,
then OpenMP. Every retained public helper is part of the code to understand; the
six-case structure does not mean ignoring ordinary checks or implementation limits.
