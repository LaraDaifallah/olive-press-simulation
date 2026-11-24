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

The integrated simulation includes the six production stages, Supervisor, Quality Control and OpenGL dashboard. Normal end-to-end operation has been demonstrated; final fault regression and integrated benchmark measurements remain pending.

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

The production pipeline, Supervisor, QC and GUI are integrated. A separate telemetry FIFO carries stage and system events to the dashboard.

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

Stop and resume signals pause active Cleaning work during container changes. The final input stop allows queued material to drain. Standard signals may coalesce; no hard real-time response bound is claimed.

---
## 5. Inter-Process Communication
| Communication | Mechanism |
|---|---|
| Consecutive production stages | Anonymous pipes |
| Reception to Cleaning | Signals |
| Production stages to Quality Control | Named FIFO |
| Quality Control to Supervisor | Alarm pipe and signal |
| Quality Control to GUI | Named FIFO |
| Stages, QC and Supervisor to GUI | Telemetry FIFO |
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
| FIFO_TELEMETRY | /tmp/asoura_telemetry_fifo | TelemetryEvent |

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
| TelemetryEvent | Stage lifecycle, transfers, sensor readings, container updates, alarms and system events |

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

Fault injection and QC detection are connected to the production pipeline. The standalone fault-policy and managed-shutdown modules are independently tested; their full runtime adoption is not established. Final integrated fault regression remains pending.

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

Oil yield is displayed for observed completed batches using their corresponding original input mass.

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

The independent QC process receives Batch records through `FIFO_QC`. It checks simulated temperature, pressure and reported processing duration against the configuration using the fault detection module. Abnormal readings generate `AlarmMsg` records for the Supervisor through an alarm pipe and signal notification. QC also records completed pressing batches using the performance module and publishes `GuiStatus` snapshots to the GUI FIFO.

Sensor values are generated by the simulation, not physical instruments. The GUI distinguishes reported QC alarms from its own visualization of observed stage readings. Missing telemetry does not establish a fault or a normal reading.

---

## 12. OpenGL Visualization

Asoura uses an interactive OpenGL/freeglut dashboard. The GUI reads QC snapshots and nonblocking telemetry events; it does not generate production results. All interface labels are in English.

| View | Purpose | Data source |
|---|---|---|
| Factory | Animated six-stage production line, worker activity, olive hopper and oil tank | Container updates, stage start/end and pause/resume events, QC oil totals |
| Batches | Trace an individual batch across the six stages | Batch/container IDs, worker PIDs, stage records, weights and pressing outputs |
| Timing | Visualize concurrent processing and estimated bottlenecks | Monotonic event timestamps, observed durations and configured worker counts |
| Quality Control | Sensor gauges and reading histories | Stage-end temperature, pressure and reported duration; configured limits |
| Alarms | Quality indicators and alarm history | Observed stage readings and QC alarm events; configured alarm limit |
| Production | Cumulative oil, per-batch production, stage completions and material breakdown | QC snapshots and observed pressing-end records |
| System | Process architecture and communication activity | Configured IPC topology, process lifecycle, transfer and monitoring events |

### 12.1 Factory — Live Olive Press

The main screen presents the six machines as an animated 2.5D production line. Reception shows the conveyor and olive supply; Cleaning shows the blower; Washing, Crushing, Malaxation and Pressing illustrate their respective operations. Each machine displays its current observed state, completed batches and active/configured workers. Recent batch transfers are illustrated by moving markers.

- **Olive supply:** current container number, remaining mass and belt state, obtained from reception telemetry.
- **Liquid Gold tank:** fills according to QC's accumulated oil mass (or observed pressing totals before a QC snapshot arrives). Its display scale is the configured maximum container mass multiplied by container count and maximum oil percentage; it is not a physical tank capacity.
- **Production status:** completed batches, throughput and alarm count from `GuiStatus`.
- **Machine Inspector:** click a machine to inspect its latest completed temperature, pressure and duration, configured limits, temperature/pressure history, observed worker PIDs and active batch IDs. Stage-specific information includes debris removed, washing water, extracted oil or remaining material. Use Back to factory to return.

### 12.2 Batches — Batch Passport

Unlike Factory, which shows the whole production line, this screen follows one selected batch. Six numbered checkpoints display observed completion status, output mass (or extracted oil at Pressing), reported processing duration, worker PID and relative start time when available. A progress bar counts observed completed stages out of six. The extraction panel shows original olive mass, oil, vegetable water, pomace, yield and retained alarm events for that batch.

**Source:** stage telemetry records grouped by batch ID, including container ID, timestamps, material quantities and QC alarm events. The displayed observed journey duration is the interval between the earliest observed start and latest observed end. Previous/Next or the arrow keys navigate observed batches; A restores automatic selection, which prefers the highest-ID observed completed pressing batch.

### 12.3 Timing — Real-Time Pipeline Timing

A Gantt-style chart places the six stages on separate rows, with worker lanes for parallel operations. Horizontal bars represent observed processing intervals; green indicates completed operations, gold ongoing operations and red dropped operations. Pause information is highlighted when observed. During production the chart displays the latest 30 seconds; after completion it displays the observed session. Arrow keys select a batch and A restores the all-batch view.

**Source:** monotonic stage-start/end timestamps, worker PIDs, pause/resume and drop events. Bottleneck estimates use observed mean processing durations divided by configured worker counts. They are estimates, not direct CPU utilization or guaranteed throughput measurements.

### 12.4 Quality Control — Sensor Dashboard

Six stage panels contain 18 gauges in total: temperature (C), pressure (bar) and reported processing duration (ms) for each stage. Twelve trend charts display the last 24 observed temperature and pressure samples per stage. Each panel indicates whether the latest reading is within configured limits, outside limits or not yet available.

**Source:** stage-end telemetry and the configuration file. Temperature and pressure are checked against minimum and maximum limits; reported duration is checked against zero and the configured maximum, consistent with the fault detector. Readings describe completed operations, not continuously sampled physical sensors. The independent QC process performs actual runtime alarm detection.

### 12.5 Alarms — Quality Health

A circular chart summarizes the percentage of retained stage-end readings within limits. Six horizontal bars compare normal and abnormal readings by stage. The alarm section displays QC's reported alarm count against the configured shutdown threshold, the Supervisor's status and up to five recent retained alarm events with batch, stage and message.

**Source:** observed stage-end records for the quality ratios, `GuiStatus` for the reported alarm count, QC alarm telemetry for the history and Supervisor telemetry for the session status. The normal-reading percentage is normal observed records divided by all observed stage-end records, multiplied by 100. It is not an oil quality certification or a count of unique alarms.

### 12.6 Production — Production Analytics

Three headline metrics show QC oil production, QC throughput and observed extraction yield. The oil chart switches between cumulative production over time and oil mass per observed completed batch. A second chart compares observed stage completion counts. A stacked material breakdown separates oil, vegetable water, pomace, debris and residual/wash loss; external washing water is shown separately in liters.

**Source:** QC snapshots for headline oil and throughput; observed pressing-end records for cumulative and per-batch charts, yield and material totals; stage-end records for completion counts. Yield equals observed oil mass divided by corresponding original olive mass times 100. Residual equals original mass minus oil, vegetable water, pomace and debris. The OpenMP benchmark is separate and is not plotted live in this view.

### 12.7 System — Live Process Network

The network diagram connects the Supervisor, six production stages, QC and OpenGL dashboard. Stage nodes show observed state, active/configured workers and completed batch counts. Olive lines represent batch pipes, green lines QC/GUI FIFOs, blue lines telemetry FIFO connections and gold lines configured control links. Moving markers illustrate recent observed stage completions, batch transfers and QC snapshots. Diagnostic counters show received telemetry events, publisher-reported drops and incomplete observations.

**Source:** configured IPC topology, stage and process lifecycle telemetry, transfer records, QC snapshots and Supervisor status messages. The diagram is an explanatory visualization, not a kernel-level IPC traffic monitor; control links are configured connections rather than measured signal traffic.

### Dashboard controls

| Control | Action |
|---|---|
| Tabs or keys 1–7 | Switch dashboard views |
| Click a factory machine | Open its Machine Inspector |
| Previous / Next or Left / Right | Navigate observed batches in Batches; arrow keys also filter Timing |
| A | Restore automatic batch selection / all-batch timing |
| Per-batch / Cumulative view | Switch production chart |
| Stop Simulation | Request early production termination |
| X or Esc | Close the dashboard |

### Data interpretation

- Olive, water, gear and press animations are symbolic representations of simulated process activity, not a physical fluid or mechanical model.
- The oil tank represents accumulated simulated oil production. The hopper uses reported remaining container mass.
- The timing diagram uses event timestamps; reported processing time is a separate simulated measurement. Bottleneck estimates use observed mean stage durations relative to configured worker capacity, not guaranteed scheduling bounds.
- Cumulative oil increases at observed pressing completions. Material breakdown uses matching observed batch inputs and outputs; external washing water is reported separately. Residual mass includes processing losses and rounding.
- Quality percentage is the fraction of observed stage records classified as normal, not a physical oil quality certification.
- Telemetry is best-effort and can drop events. Missing events, partial histories and reported drop counts must not be interpreted as proof of process failure or complete data capture.
- Normal production completion leaves the final dashboard available for inspection. Stop Simulation requests early termination; closing the final window returns control to the terminal.
- OpenMP is measured separately using the production summary benchmark; it is not a live pipeline speedup measurement.

### Visual identity

| Element | Value |
|---|---|
| Product name | Asoura |
| Slogan | From Olive to Liquid Gold |
| Dark Olive | #34410E |
| Olive Green | #778B42 |
| Liquid Gold | #C9A037 |
| Ivory | #F8F5EB |
| Charcoal | #222820 |

Logo: `assets/Asoura.png`.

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
|   |-- qc.c
|   |-- gui.c
|   |-- telemetry.c / telemetry.h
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
sudo apt install build-essential gdb freeglut3-dev libgl1-mesa-dev libglu1-mesa-dev libpng-dev
```

### Build
```bash
make clean
make all
```

### Run the integrated simulation

From the repository root, with a working graphical display (Linux or WSLg):

```bash
./supervisor configs/default.txt .
```

For a normal run without injected faults:

```bash
sed -E 's/^[[:space:]]*FAULT_PROB_PCT[[:space:]]*=.*/FAULT_PROB_PCT = 0/' configs/default.txt > /tmp/asoura-normal-test.txt
./supervisor /tmp/asoura-normal-test.txt .
```

Allow production to finish before closing the final dashboard. Run only one simulation at a time because FIFO paths are shared.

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
### Integrated normal run — latest reported result

| Metric | Result |
|---|---:|
| Containers | 3 |
| Completed batches | 57 / 57 |
| Oil produced | 114.31 kg |
| Reported duration | 108.7 s |
| QC alarms | 0 |

The reported normal run completed automatically with real QC and GUI processes. Cleaning pause/resume was observed during container changes. These are results from a single reported run, not guaranteed values for randomized configurations. Final fault regression and fresh OpenMP measurements are pending.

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
- [x] Cleaning pause/resume observed during container changes (no hard latency guarantee).
- [x] Runtime fault injection integration.
- [ ] Runtime alarm policy integration.
- [ ] Managed shutdown integration.
- [x] Runtime performance metrics integration.
- [ ] Integrated OpenMP benchmark.
- [x] Quality Control process.
- [x] OpenGL GUI.
- [x] Timing diagram.
- [x] Normal end-to-end testing.
- [ ] Final integrated fault regression and release verification.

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
