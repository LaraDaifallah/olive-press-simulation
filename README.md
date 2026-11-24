# Asoura — Intelligent Olive Press Simulation

> From Olive to Liquid Gold.

**ENCS4330 — Real-Time Applications & Embedded Systems**  
Project #1: Signals, Pipes & FIFOs under Linux  
Birzeit University — First Semester 2026/2027  
Instructor: Dr. Hanna Bullata  
Submission Deadline: November 25, 2026

---

## 1. Project Overview

Asoura is a multiprocessing simulation of an intelligent olive oil
extraction machine under Linux.

The system models six production stages, where multiple batches
of olives can be processed concurrently using independent processes.

The architecture combines:

- Linux multiprocessing.
- Anonymous pipes.
- Named pipes (FIFOs).
- Signal-based process coordination.
- Configurable production parameters.
- Fault detection and handling.
- Performance measurements.
- OpenMP parallel computations.
- Quality Control and OpenGL visualization.

Quality Control, OpenGL visualization and full runtime fault integration
are currently under development.

The original assignment is available in
[docs/project_description.pdf](docs/project_description.pdf).

---

## 2. Design Philosophy

### The Olive Press as a CPU Pipeline

The production line follows a design inspired by CPU pipelining.

| CPU Concept | Asoura Equivalent |
|---|---|
| Instruction | Olive batch |
| Pipeline stage | Production stage |
| Pipeline register | Inter-process pipe |
| Pipeline bottleneck | Slowest production stage |
| Stall | Conveyor belt interruption |
| Flush | Discarding unfinished work during shutdown |
| Superscalar execution | Multiple workers per stage |
| Instruction latency | Batch processing latency |
| Instruction throughput | Completed batches per minute |

Unlike sequential processing, multiple batches can occupy different
production stages simultaneously.

Multiple workers can be assigned to computationally or operationally
expensive stages to improve production throughput.

---

## 3. System Architecture

```text
                    SUPERVISOR
                         |
                  Process Management
                         |
                         v
                    RECEPTION
                         |
                        Pipe
                         |
                         v
                     CLEANING
                         |
                        Pipe
                         |
                         v
                     WASHING
                         |
                        Pipe
                         |
                         v
                     CRUSHING
                         |
                        Pipe
                         |
                         v
                   MALAXATION
                  Worker 1 / 2
                         |
                        Pipe
                         |
                         v
                     PRESSING
                  Worker 1 / 2
                         |
                        Pipe
                         |
                         v
                    SUPERVISOR
                  Production Report

All production stages
          |
        FIFO
          |
          v
    QUALITY CONTROL
       |         |
   Alarm Pipe   FIFO
   + Signal      |
       |         v
  SUPERVISOR  OpenGL GUI
```

The diagram represents the intended complete architecture.
The production pipeline and Supervisor are operational.
The final Quality Control and GUI connections remain pending.

---

## 4. Production Stages

| Stage | Responsibility |
|---|---|
| Reception | Load containers, divide olives into batches and monitor remaining quantity |
| Cleaning | Remove leaves and debris using an air blower |
| Washing | Remove soil and calculate water consumption |
| Crushing | Convert olives into paste |
| Malaxation | Mix the paste to support oil droplet formation |
| Pressing | Separate olive oil, vegetable water and pomace |

Each production stage runs as an independent Linux process.

The configuration supports multiple workers for stages that require
additional processing capacity.

Reception uses one worker to manage container loading and batch creation.

Cleaning is required to pause when the conveyor belt stops.
Stop and resume signals are implemented, while strict synchronization
during active processing requires further verification.

---

## 5. Inter-Process Communication

| Communication | Mechanism |
|---|---|
| Consecutive production stages | Anonymous pipes |
| Reception to Cleaning | Signals |
| Production stages to Quality Control | Named FIFO |
| Quality Control to Supervisor | Alarm pipe and signal |
| Quality Control to GUI | Named FIFO |
| Supervisor to child processes | Signals |

### Process Arguments

```text
./reception  <config_file> <out_fd> <cleaning_pid> [more cleaning pids]
./cleaning   <config_file> <in_fd> <out_fd>
./washing    <config_file> <in_fd> <out_fd>
./crushing   <config_file> <in_fd> <out_fd>
./malaxation <config_file> <in_fd> <out_fd>
./pressing   <config_file> <in_fd> <out_fd>
./qc         <config_file> <alarm_fd>
./gui        <config_file>
```

Each process loads the configuration independently.

Workers belonging to the same stage share the stage's input and
output pipe descriptors.

Reception receives the PIDs of all Cleaning workers so that belt
notifications can be delivered to every worker.

Pressing sends completed batches back to the Supervisor.

### Signals

| Macro | Linux Signal | Purpose |
|---|---|---|
| SIG_BELT_STOP | SIGUSR1 | Notify Cleaning that the belt has stopped |
| SIG_BELT_RESUME | SIGUSR2 | Notify Cleaning that the belt has resumed |
| SIG_QC_ALARM | SIGUSR1 | Notify Supervisor about alarm messages |
| SIG_SHUTDOWN | SIGTERM | Request process shutdown |
| — | SIGINT | User interruption |
| — | SIGALRM | Simulation time limit |
| — | SIGCHLD | Child process state notification |

Child processes ignore SIGINT so that the Supervisor remains responsible
for coordinating shutdown.

Standard signals are notifications rather than reliable event counters.
Alarm details must be transferred through the alarm pipe.

### Named FIFOs

| Macro | Path | Message |
|---|---|---|
| FIFO_QC | /tmp/olive_qc_fifo | Batch |
| FIFO_GUI | /tmp/olive_gui_fifo | GuiStatus |

The Supervisor creates the FIFOs before launching child processes
and removes them during shutdown.

### Shared Messages

The shared interface is defined in `src/common.h`.

| Structure | Responsibility |
|---|---|
| Config | Simulation parameters and acceptable operating ranges |
| Container | Container identity and remaining olive quantity |
| Batch | Batch identity, weights, sensor readings, processing times and timestamps |
| AlarmMsg | Batch identity, stage, alarm type and abnormal value |
| GuiStatus | Production states and performance information |

Shared messages fit within PIPE_BUF, allowing atomic writes
when transferred through pipes and FIFOs.

Atomic writes prevent interleaving between writers; readers must
still handle interrupted or incomplete reads correctly.

---

## 6. Supervisor

The Supervisor is responsible for:

- Loading the simulation configuration.
- Creating pipes and FIFOs.
- Starting child processes using fork() and exec().
- Starting multiple workers when configured.
- Coordinating process termination.
- Handling operating system signals.
- Collecting completed production batches.
- Reporting production statistics.
- Removing communication resources.

### Normal Completion

When Reception finishes all containers, it closes its output pipe.

Each subsequent stage processes its remaining batches before receiving
EOF and closing its own output pipe.

This allows the production pipeline to drain naturally.

The Supervisor collects the final completed batches and terminates
the remaining monitoring processes.

EOF is received only when every copy of the corresponding pipe's
write descriptor has been closed.

---

## 7. Fault Detection and Handling

The fault and performance modules are implemented and independently tested.

Full integration with the production pipeline is pending.

| Module | Responsibility |
|---|---|
| faults.c/.h | Generate abnormal readings and detect sensor or timing anomalies |
| fault_policy.c/.h | Count unique alarms and determine shutdown conditions |
| managed_shutdown.c/.h | Terminate, escalate and reap owned child processes |
| performance.c/.h | Calculate production and performance metrics |
| production_summary.c/.h | Serial and OpenMP production summaries |

### Fault Categories

- Temperature outside configured limits.
- Pressure outside configured limits.
- Reported processing duration above its maximum or below zero.
- Stage failure notifications.

Reported-time injection represents an abnormal reported duration.
It is not a watchdog for a process that has stopped responding.

### Alarm Policy

The fault policy supports:

- Unique alarm identification using batch, stage and alarm type.
- Duplicate alarm suppression.
- Configurable positive alarm limits.
- Immediate shutdown requests for stage-down or invalid events.
- Preservation of shutdown state.

The Supervisor must drain alarm messages from the pipe rather than
assuming that each signal corresponds to exactly one alarm.

### Managed Shutdown

The managed shutdown module supports:

1. Sending SIGTERM to owned child processes.
2. Waiting for a configurable grace period.
3. Sending SIGKILL to surviving owned children.
4. Reaping terminated processes.
5. Reporting unresolved children.

Only one component should own waitpid() operations for a child.

The Supervisor remains responsible for descriptor and FIFO cleanup.

---

## 8. Six Focused Edge Cases

| ID | Scenario | Expected Handling | Test |
|---|---|---|---|
| E1 | Remaining olives are smaller than the configured chunk | Process 10 + 10 + 5 kg from a 25 kg container | test_remainder |
| E2 | Batches finish out of order | Preserve correct totals and average latency | test_performance |
| E3 | Temperature, pressure and time anomalies occur together | Detect all three independently | test_faults |
| E4 | Duplicate alarm is received | Count the unique alarm only once | test_fault_policy |
| E5 | Three alarm messages arrive with one notification | Drain messages and count two unique alarms | demo_fault_handling |
| E6 | A worker ignores SIGTERM | Escalate to SIGKILL and reap the child | test_managed_shutdown |

E1 validates the existing Reception logic.

E5 uses an isolated alarm writer and does not represent a complete
Quality Control and Supervisor integration test.

E6 demonstrates bounded shutdown handling but cannot guarantee
immediate termination of a process blocked uninterruptibly in the kernel.

Additional defensive checks remain part of the implementation.

---

## 9. Performance Metrics

### Batch Latency

```text
Latency = Batch End Time - Batch Start Time
```

### Average Latency

```text
Average Latency = Total Completed Batch Latency / Completed Batches
```

### Throughput

```text
Throughput = Completed Batches / Elapsed Seconds * 60
```

### Speedup

```text
Speedup = Serial Runtime / Parallel Runtime
```

### Oil Extraction Yield

```text
Oil Yield (%) = Produced Oil / Corresponding Input Olive Mass * 100
```

Oil yield is a planned production analytics metric.

The theoretical speedup of an ideal balanced pipeline is:

```text
Speedup = (k * n) / (k + n - 1)
```

Where:

- k is the number of pipeline stages.
- n is the number of batches.

This theoretical model assumes balanced stage durations and negligible
communication overhead. It is not a measured speedup for Asoura.

---

## 10. OpenMP

The production summary module implements serial and OpenMP reductions.

The benchmark compares both implementations using identical synthetic
input records, warm-up runs and median execution times across
seven repetitions.

Earlier standalone benchmark results:

| Workload | Reported Speedup |
|---|---:|
| 100 records | 0.089x |
| 1,000,000 records | 1.892x |

These results were obtained by Safiya with a requested two-thread limit.

Small workloads may become slower because parallel execution introduces
additional overhead.

These measurements represent production summary computations,
not end-to-end production pipeline speedup.

A new benchmark will be recorded in the integrated environment.

---

## 11. Quality Control

Status: Under development.

The Quality Control process will receive production data through FIFO_QC.

Its responsibilities include:

- Monitoring temperature.
- Monitoring pressure.
- Monitoring processing duration.
- Tracking production status.
- Detecting abnormal operating conditions.
- Sending alarm messages to the Supervisor.
- Providing production information to the GUI.

The implementation will reuse the existing fault detection modules
rather than duplicate their logic.

---

## 12. OpenGL Visualization

Status: Under development.

The planned Asoura dashboard includes:

- Production pipeline visualization.
- Live stage status.
- Temperature and pressure readings.
- Batch tracking.
- Oil production statistics.
- Alarm history.
- Timing diagram.
- Worker activity.
- Bottleneck analysis.
- Production summary.

The visualization must use actual simulation data.

Features requiring additional runtime events will be implemented
only after the required communication interfaces are available.

### Visual Identity

| Element | Value |
|---|---|
| Product name | Asoura |
| Slogan | From Olive to Liquid Gold |
| Dark Olive | #34410E |
| Olive Green | #778B42 |
| Liquid Gold | #C9A037 |
| Ivory | #F8F5EB |
| Charcoal | #222820 |

---

## 13. Configuration

The simulation uses an external configuration file.

Default configuration:

`configs/default.txt`

Supported parameters include:

- Number of containers.
- Simulation duration.
- Maximum alarm count.
- Fault probability.
- Container weight range.
- Batch weight range.
- Processing duration per stage.
- Temperature ranges.
- Pressure ranges.
- Material loss percentages.
- Water consumption.
- Oil extraction percentage.
- Vegetable water percentage.
- Worker count per stage.

Configuration syntax:

```text
KEY = value
KEY = min-max
```

Comments begin with `#`.

The configuration parser is responsible for validating simulation
parameters.

---

## 14. Project Structure

```text
olive-press-simulation/
|
|-- src/
|   |-- common.h
|   |-- utils.c / utils.h
|   |-- config.c / config.h
|   |-- stages.c / stages.h
|   |-- stage_runner.c / stage_runner.h
|   |-- supervisor.c
|   |-- reception.c
|   |-- cleaning.c
|   |-- washing.c
|   |-- crushing.c
|   |-- malaxation.c
|   |-- pressing.c
|   |-- faults.c / faults.h
|   |-- fault_policy.c / fault_policy.h
|   |-- managed_shutdown.c / managed_shutdown.h
|   |-- performance.c / performance.h
|   |-- production_summary.c / production_summary.h
|
|-- tests/
|   |-- test_stages.c
|   |-- test_remainder.c
|   |-- test_faults.c
|   |-- test_fault_policy.c
|   |-- test_performance.c
|   |-- test_managed_shutdown.c
|   |-- test_summary.c
|   |-- demo_fault_handling.c
|   |-- benchmark_summary.c
|   |-- stub_stage.c
|
|-- configs/
|   |-- default.txt
|
|-- docs/
|   |-- project_description.pdf
|   |-- stages.md
|   |-- team-project-readme.md
|
|-- FAULT-COVERAGE-README.md
|-- Makefile
|-- README.md
```

---

## 15. Build and Testing

### Requirements

- Linux or WSL.
- GCC.
- GNU Make.
- GDB.
- GCC OpenMP support.

Install the basic development tools:

```bash
sudo apt install build-essential gdb
```

### Build

```bash
make clean
make all
```

### Run Independent Tests

```bash
make test
```

The test_handling and test_extended targets are aliases for
the same focused test suite.

Keep assertions enabled when compiling tests.

### Run OpenMP Benchmark

```bash
make benchmark_summary

OMP_NUM_THREADS=2 ./benchmark_summary 1000000
OMP_NUM_THREADS=2 ./benchmark_summary 100
```

### Debug Build

```bash
make debug
```

### Isolated Supervisor Test

```bash
make run-stubs
```

Stub processes are intended only for isolated testing.

They must not replace actual production processes in the final
simulation.

---

## 16. Integration Test Results

### November 24, 2026

Environment: Linux under WSL.

The Supervisor was tested with all six actual production stages
and temporary Quality Control and GUI stubs.

| Metric | Observed Result |
|---|---|
| Containers processed | 3 |
| Input olive mass | Approximately 769.3 kg |
| Batches generated | 53 |
| Batches completed | 53 |
| Olive oil produced | 113.67 kg |
| Simulation duration | 97.1 seconds |
| Average batch latency | 44172 ms |
| Throughput | Approximately 32.75 batches/min |
| Stop reason | All olives processed |
| Remaining child processes | 0 |
| Remaining named FIFOs | 0 |

### Worker Distribution

| Stage | Worker 1 | Worker 2 | Total |
|---|---:|---:|---:|
| Reception | 53 | — | 53 |
| Cleaning | 53 | — | 53 |
| Washing | 53 | — | 53 |
| Crushing | 53 | — | 53 |
| Malaxation | 27 | 26 | 53 |
| Pressing | 26 | 27 | 53 |

The test demonstrated concurrent processing, successful batch
completion, normal pipeline draining and resource cleanup.

Belt stop and resume notifications were observed. Strict Cleaning
pause behavior remains to be verified.

Quality Control and GUI functionality were not validated by this test.

### Independent Test Results After Module Merge

| Test | Result |
|---|---|
| test_remainder | PASS |
| test_performance | PASS |
| test_faults | PASS |
| test_fault_policy | PASS |
| demo_fault_handling | PASS |
| test_managed_shutdown | PASS |
| test_summary | PASS |
| test_stages | Completed successfully |

All eight test commands completed successfully after merging the
stage, Supervisor and fault/performance modules.

The merged project compiled without compiler warnings or errors.

These results do not establish complete runtime fault integration.

---

## 17. Development Status

- [x] Shared data structures and communication contract.
- [x] Configuration parser.
- [x] Six production stages.
- [x] Multiprocessing pipeline.
- [x] Multiple stage workers.
- [x] Supervisor process.
- [x] Belt stop and resume notifications.
- [x] Normal pipeline draining.
- [x] Normal shutdown and FIFO cleanup verification.
- [x] Fault detection modules.
- [x] Fault policy module.
- [x] Managed shutdown module.
- [x] Performance metrics module.
- [x] OpenMP production summary module.
- [x] Independent module tests.
- [x] Initial Supervisor and production stage integration test.
- [ ] Strict Cleaning synchronization verification.
- [ ] Runtime fault injection integration.
- [ ] Runtime alarm policy integration.
- [ ] Managed shutdown integration.
- [ ] Runtime performance metrics integration.
- [ ] Integrated OpenMP benchmark.
- [ ] Quality Control process.
- [ ] OpenGL GUI.
- [ ] Timing diagram.
- [ ] Final end-to-end testing.

---

## 18. Team

| Member | Role | Responsibilities |
|---|---|---|
| Lara | Project Lead and Supervisor | Process management, IPC, signals, shutdown, logging, Makefile and final submission |
| Shatha | Production Pipeline | Configuration parser, production stages, workers, belt signals and QC FIFO communication |
| Safiya | Faults and Performance | Fault generation, detection, fault policy, managed shutdown, performance measurements, OpenMP and documentation |
| Aroob | Quality Control and GUI | Quality monitoring, alarms, OpenGL visualization, timing diagram and integration |

---

## 19. Development Guidelines

1. Treat common.h as the shared communication contract.
2. Coordinate interface changes with the team.
3. Preserve existing working implementations.
4. Develop and test changes on feature or integration branches.
5. Keep main compilable.
6. Use configuration values instead of hardcoded simulation parameters.
7. Use actual production data for monitoring and visualization.
8. Keep test evidence separate from unverified functionality.
9. Use clear English comments, logs and commit messages.
10. Do not claim a feature is complete before testing its integration.

---

## 20. Additional Documentation

- [Original Assignment](docs/project_description.pdf)
- [Production Stages Guide](docs/stages.md)
- [Original Team Design](docs/team-project-readme.md)
- [Fault Coverage](FAULT-COVERAGE-README.md)

---

**Asoura — From Olive to Liquid Gold.**

Developed for ENCS4330 at Birzeit University.