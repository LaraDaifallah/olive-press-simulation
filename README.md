# Olive Press Simulation

**ENCS4330 – Real-Time Applications & Embedded Systems · Project #1**
**Signals, Pipes & FIFOs under Linux** · Birzeit University · 1st semester 2026/2027
Instructor: Dr. Hanna Bullata · **Due: November 25, 2026**

A multi-processing simulation of an olive-oil extraction machine. Each stage of the press runs as its own Linux process; the processes communicate through **pipes**, **FIFOs** and **signals**, monitored by a Quality Control process and coordinated by a Supervisor. Parallel loops use **OpenMP**, and the machine is drawn with **OpenGL**.

The full assignment is in [`docs/project_description.pdf`](docs/project_description.pdf).

---

## Design idea: the press as a CPU pipeline

The press works like an instruction pipeline: each **batch** of olives is an *instruction*, each **stage** is a *pipeline stage*, and several batches are processed at the same time in different stages.

| CPU pipeline | Olive press |
|---|---|
| Instruction | Batch |
| Pipeline stages | Reception → Cleaning → Washing → Crushing → Malaxation → Pressing |
| Pipeline registers | Pipes between stages (buffers) |
| Clock set by slowest stage | Throughput set by slowest stage (bottleneck) |
| Stall / bubble | Conveyor belt stops |
| Flush | Critical fault → batches in flight are discarded |
| Superscalar (multiple units) | Multiple workers for the slowest stage |

We measure **latency**, **throughput** and **speedup**, and compare the measured speedup with the theoretical pipeline speedup `(k × n) / (k + n − 1)`.

---

## Processes

| # | Process | Role |
|---|---|---|
| 1 | Reception | Conveyor belt moves chunks from the container; a sensor stops the belt when the container is empty |
| 2 | Cleaning | Air blower removes debris; stops when the belt stops |
| 3 | Washing | Removes soil |
| 4 | Crushing | Olives (with pits) → paste |
| 5 | Malaxation | Slow mixing so oil droplets merge |
| 6 | Pressing / Separation | Paste → oil + vegetable water + pomace |
| 7 | Quality Control | Monitors temperature, pressure, processing time, production status |
| 8 | Supervisor | Starts everything, handles signals, logs events, safe shutdown |

## Communication (initial plan – to be confirmed)

| Between | Mechanism | Why |
|---|---|---|
| Consecutive stages | **Pipe** | One-way, ordered data between related processes |
| Reception → Cleaning (belt stop/resume) | **Signal** (`SIGUSR1` / `SIGUSR2`) | Event only, no data, must arrive immediately |
| All stages → Quality Control | **FIFO** | Many writers, one reader; a `Batch` is < `PIPE_BUF` so each write is atomic |
| Quality Control → Supervisor | **Signal + pipe** | Signal for urgency, pipe for the details |
| Quality Control → GUI | **FIFO** | GUI can be a separate program |
| Supervisor ↔ all | **Signals** (`SIGINT`, `SIGCHLD`, `SIGALRM`, `SIGTERM`) | Control and shutdown |

---

## Team

| Member | Role | Responsibilities |
|---|---|---|
| **Lara** (lead) | Supervisor | `fork`/`exec`, creating pipes & FIFOs, signal handling, safe shutdown, logging, Makefile, final submission |
| **Shatha** | Stage processes | Config parser, the 6 stage processes, extra workers for the bottleneck stage, belt signal, writing to the QC FIFO |
| **Safiya** | Faults & Performance | Fault generation and reaction, OpenMP comparison, latency/throughput/speedup measurements, status to GUI, README & design justification |
| **Aroob** | Quality Control & GUI | QC process and alarms, OpenGL pipeline visualization |

---

## Project structure

```
olive-press-simulation/
├── src/
│   ├── common.h      # shared structs: Batch, Config, Container  (team contract!)
│   ├── utils.c/.h    # random numbers in a range, stage names
│   └── stages.c/.h   # processing logic of the 6 stages (no IPC)
├── tests/
│   └── test_stages.c # runs all stages in one process to check the logic
├── configs/          # run-time config files
├── docs/             # assignment, design notes
└── Makefile
```

## Build & run

```bash
make            # builds test_stages
./test_stages   # runs every batch through the 6 stages (no IPC yet)
make debug      # adds -D_DEBUG_ for the instructor's gdb method
make clean
```

---

## Status

- [x] Stage logic (Reception … Pressing) with a single-process test
- [ ] Config parser
- [ ] Stage processes + pipes
- [ ] Supervisor (fork/exec, signals, shutdown)
- [ ] Quality Control + FIFO
- [ ] Faults & reactions
- [ ] OpenMP + measurements
- [ ] OpenGL visualization
- [ ] Integration & testing

---

## Team rules

1. **`src/common.h` is our contract.** Do not change it alone; agree with the team first.
2. **Work on your own branch** (`feature/supervisor`, `feature/stages`, `feature/faults-perf`, `feature/qc-gui`) and open a Pull Request into `main`.
3. Keep `main` compiling: run `make` before every push.
4. Small, clear commit messages (e.g. `Add belt stop signal between Reception and Cleaning`).
5. Every process calls `seed_random()` once at start, otherwise all processes get the same random numbers.
