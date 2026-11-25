# Asoura - Intelligent Olive Press Simulation

**ENCS4330: Real-Time Applications & Embedded Systems, Project 1**  
Birzeit University - First Semester 2026/2027  
Instructor: Dr. Hanna Bullata - Due November 25, 2026

Asoura models an olive press using Linux processes, pipes, FIFOs, signals and an
OpenGL dashboard. The actual application launches real stage programs and QC;
test fixtures are separate and are never the default production executables.

## Quick start on Ubuntu

```bash
sudo apt update
sudo apt install build-essential gdb python3 libglut-dev libgl1-mesa-dev libglu1-mesa-dev libpng-dev
make all
./supervisor configs/normal.txt .
```

Run from the project root so the GUI can find assets/Asoura.png. Only one instance
should run at a time because FIFO paths are fixed. Normal completion leaves the
final dashboard open for review; close it to return to the terminal.

| Configuration | Purpose |
| --- | --- |
| configs/normal.txt | Fault injection disabled; run until all containers drain |
| configs/alarm-demo.txt | 20% fault probability per stage visit; five unique alarms trigger stop |
| configs/default.txt | Original team defaults, including 5% injection and a 120-second limit |

```bash
./supervisor configs/alarm-demo.txt .
```

An early fault stop can correctly produce zero completed batches and zero oil.
Quantities vary between runs because the simulation uses randomized ranges.

## Build the submission ZIP with Linux executables

Close other simulations, then run inside Ubuntu:

```bash
python3 scripts/package_submission.py
```

The script rebuilds all programs, runs unit tests and integrated regression,
records fresh serial/OpenMP benchmark output, checks that the actual programs are
Linux ELF executables, and writes a timestamped ZIP inside release/.

**Submit that generated ZIP, not the source-only transfer ZIP.** It contains:

- Supervisor, QC, OpenGL GUI and the six production executables.
- The OpenMP benchmark executable.
- C source, tests, configuration files, image asset, Makefile and documentation.
- A validation log from the packaging run and a SHA-256 file manifest.

The script stops on a failed build/check. It excludes .git, object files, caches
and old release archives. Linux execute permissions are stored in the ZIP; if an
extractor loses them, restore with:

```bash
chmod +x supervisor qc gui reception cleaning washing crushing malaxation pressing benchmark_summary
```

The project lead should launch the extracted packaged copy before submitting it.
The Linux executables require the appropriate runtime libraries on the target PC.

## Architecture

```text
Reception -> Cleaning -> Washing -> Crushing -> Malaxation -> Pressing
     stage copies -> QC FIFO -> Quality Control
     QC -> alarm pipe + notification signal -> Supervisor
     QC snapshots + stage/system telemetry -> OpenGL GUI
     Pressing completions -> Supervisor report
```

Each stage is a process started by fork/exec. Multiple configured workers can
operate on different batches. Reception signals all Cleaning workers about belt
changes; the final container allows queued work to drain. Each process loads the
configuration. The Supervisor owns process startup and FIFO lifecycle.

Batch/AlarmMsg/GuiStatus use the existing common.h layouts. TelemetryEvent is an
observational GUI message. PIPE_BUF protects suitable writes from interleaving;
it does not promise one complete message per read. Signals notify, not count.

## Fault handling and final QC completion

Stages generate normal readings and optionally inject temperature, pressure or
reported-time anomalies. QC calls the shared detector for the completed stage.
Supervisor applies one FaultPolicy: unique batch/stage/type alarms count toward
MAX_ALARMS; duplicates do not count twice. Critical/invalid events request stop.
Zero disables the count threshold; bounded alarm-history exhaustion still stops.

At normal Pressing EOF, Supervisor waits for every stage writer to exit, requests
SIG_QC_DRAIN, continues receiving alarms and waits for QC's clean exit/alarm-pipe
EOF. This provides a final-drain acknowledgement with a five-second deadline.
Urgent stops do not wait for the normal-drain protocol.

During shutdown, managed_shutdown is the sole reaper after normal event-loop
reaping ends. It sends SIGTERM, waits, escalates survivors with SIGKILL and bounds
the final reaping attempt. Already-reaped children retain their status. Supervisor
closes owned descriptors and removes FIFOs after the final dashboard is closed.

## Six focused edge cases

| # | Case | Handling | Test |
| --- | --- | --- | --- |
| 1 | Last olive quantity is smaller than a full chunk | 25 kg becomes 10 + 10 + 5, then no batch | test_remainder |
| 2 | Batch 2 finishes before Batch 1 | Accept completion order; correct totals/average | test_performance |
| 3 | Temperature, pressure and time anomalies coincide | Detect all independently | test_faults |
| 4 | Duplicate alarm | Count one unique batch/stage/type | test_fault_policy |
| 5 | Multiple alarm records behind one signal | Read records instead of counting signals | demo_fault_handling |
| 6 | Child ignores shutdown | Deadline, force termination and reaping | test_managed_shutdown |

Ordinary input/overflow checks remain part of these modules, not a large list of
extra presentation features. The normal input parser owns config validation.

## Tests and supplied results

```bash
make test
make regression
```

Safiya supplied successful Ubuntu output for the unit suite and these regressions:

- Normal completion with matching QC/Supervisor batch counts.
- QC backlog drained before normal shutdown.
- Real injected fault reaching the Supervisor policy.
- Unresponsive stage force-stopped and reaped.

Regression uses actual stages, QC and Supervisor. Only its GUI is a headless test
fixture that exits automatically; normal make run uses the real OpenGL dashboard.
Keep assertions enabled in tests. See [validation.md](docs/validation.md) for the
supplied terminal/GUI evidence and its limitations. Fresh release checks are saved
inside the generated package; they are not claimed until that script is run.

Normal-run terminal evidence: QC and Supervisor both reported 52 batches and
108.05 kg oil; average latency matched after rounding; zero production children
remained. A separate GUI run showed 49 batches/103.37 kg. Do not mix these runs.
The alarm GUI demonstration showed 5/5 alarms and the expected early stop.

## Performance and OpenMP

Latency = end_ms - start_ms. Average latency includes completed batches only.
Throughput = completed batches / elapsed milliseconds * 60000.
Speedup = serial runtime / parallel runtime on the same input workload.
Supervisor freezes production timing before QC drain/shutdown; teardown is excluded.

The OpenMP reporting loop uses parallel for with reduction over latency/oil records.
The benchmark uses identical synthetic data, warm-up, seven alternating-order runs,
tolerance checks and median times. It is separate from pipeline operation.

```bash
make benchmark_summary
OMP_NUM_THREADS=1 ./benchmark_summary 1000000
OMP_NUM_THREADS=2 ./benchmark_summary 1000000
OMP_NUM_THREADS=2 ./benchmark_summary 100
```

Earlier measurements were 1.892x for one million records at a requested two-thread
limit and 0.089x for 100 records. These are preliminary reporting-computation
results, not whole-pipeline speedup or measured actual team size. The packaging
script records fresh results rather than fabricating an integrated speedup.

## GUI

Tabs cover Factory, Batches, Timing, Quality Control, Alarms, Production and System.
Displays use QC snapshots and observed telemetry, not real physical sensors.
Normal-reading percentage is not physical oil-quality certification. Best-effort
telemetry can drop events and leave incomplete histories; the System tab exposes
those diagnostics. Zero observed samples must not be interpreted as a normal reading.

## Course resources and team

The supplied rand/srand, fork/exec, args, pipe, FIFO, signal, OpenMP reduction/timing
and GDB examples informed this implementation. Signal handlers set flags; normal
control flow performs decisions. GCC -g supports the supplied debugging workflow.

| Member | Main responsibility |
| --- | --- |
| Lara | Supervisor, process lifecycle, IPC and final submission |
| Shatha | Config parser, stage processes, workers and conveyor synchronization |
| Safiya | Faults, policy, shutdown helper, performance, OpenMP and focused tests |
| Aroob | QC, GUI and live visualization |

## Limits

No automatic repair/retry, hung-process watchdog or quality-approval/discard
transport is claimed. Reported-time injection is not a real execution-time stall.
Alarm deduplication is not completion deduplication. Completed oil means simulated
finished output. No hard real-time response or complete telemetry capture is claimed.
Deadlines cannot guarantee instant reaping of a kernel-blocked process. The final
dashboard wait is intentionally user-controlled, not part of production shutdown.

The shared production clock remains CLOCK_REALTIME; shutdown/drain deadlines use
CLOCK_MONOTONIC. Historical team notes describe earlier designs; this README,
FINAL-FIXES.md and docs/validation.md describe the reviewed release copy.
