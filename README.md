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

## Communication

| Between | Mechanism | Why |
|---|---|---|
| Consecutive stages | **Pipe** | One-way, ordered data between related processes |
| Reception → Cleaning (belt stop/resume) | **Signal** (`SIGUSR1` / `SIGUSR2`) | Event only, no data, must arrive immediately |
| All stages → Quality Control | **FIFO** | Many writers, one reader; a `Batch` is < `PIPE_BUF` so each write is atomic |
| Quality Control → Supervisor | **Signal + pipe** | Signal for urgency, pipe for the details |
| Quality Control → GUI | **FIFO** | GUI can be a separate program |
| Supervisor ↔ all | **Signals** (`SIGINT`, `SIGCHLD`, `SIGALRM`, `SIGTERM`) | Control and shutdown |

---

## Team contract (interfaces)

Everything that crosses from one member's code to another's is fixed here and in [`src/common.h`](src/common.h).
**Use the macros from `common.h`, never raw values** (e.g. `FIFO_QC`, not `"/tmp/olive_qc_fifo"`). If something must change, agree with the team first, then update `common.h` and this section in the same commit.

### 1. Process arguments

The Supervisor starts every process with `fork()` + `exec()` and passes:

```
./reception   <config_file> <out_fd> <cleaning_pid>
./cleaning    <config_file> <in_fd>  <out_fd>
./washing     <config_file> <in_fd>  <out_fd>
./crushing    <config_file> <in_fd>  <out_fd>
./malaxation  <config_file> <in_fd>  <out_fd>
./pressing    <config_file> <in_fd>  <out_fd>
./qc          <config_file> <alarm_fd>
./gui         <config_file>
```

| Argument | Meaning |
|---|---|
| `config_file` | Every process loads the config itself |
| `in_fd` / `out_fd` | Pipe ends to read from / write to (as numbers, `atoi()`) |
| `cleaning_pid` | Reception needs it to send the belt signals → the Supervisor forks **Cleaning before Reception** |
| `alarm_fd` | Pipe end QC writes `AlarmMsg` to (read by the Supervisor) |

- Pressing's `out_fd` goes back to the **Supervisor**, which collects finished batches for the final report.
- FIFO names are not passed: everyone opens `FIFO_QC` / `FIFO_GUI` from `common.h`.
- With several workers for one stage (`<STAGE>_WORKERS`), all workers get the **same** `in_fd` and `out_fd`. A `Batch` is smaller than `PIPE_BUF`, so each `read`/`write` moves one whole batch.

### 2. Signals

| Macro | Signal | From → To | Meaning |
|---|---|---|---|
| `SIG_BELT_STOP` | `SIGUSR1` | Reception → Cleaning | Container empty, belt stopped: pause |
| `SIG_BELT_RESUME` | `SIGUSR2` | Reception → Cleaning | Belt rotating again: continue |
| `SIG_QC_ALARM` | `SIGUSR1` | QC → Supervisor | Alarm: read one `AlarmMsg` from the alarm pipe |
| `SIG_SHUTDOWN` | `SIGTERM` | Supervisor → all | Exit cleanly |
| – | `SIGINT` | User (Ctrl+C) → Supervisor | Stop the simulation |
| – | `SIGALRM` | `alarm()` → Supervisor | `SIM_DURATION_SEC` is over |
| – | `SIGCHLD` | Kernel → Supervisor | A child process died |

> ⚠️ Ctrl+C sends `SIGINT` to **every** process in the terminal. All children must call `signal(SIGINT, SIG_IGN);` so only the Supervisor decides, then it sends `SIG_SHUTDOWN`.

### 3. FIFOs

| Macro | Path | Writers → Reader | Message |
|---|---|---|---|
| `FIFO_QC` | `/tmp/olive_qc_fifo` | 6 stages → Quality Control | `Batch` |
| `FIFO_GUI` | `/tmp/olive_gui_fifo` | Quality Control → GUI | `GuiStatus` |

The Supervisor creates them with `mkfifo()` before forking and removes them with `unlink()` at shutdown.

### 4. Messages (`common.h`)

| Struct | Goes through | Content |
|---|---|---|
| `Batch` | stage pipes, `FIFO_QC`, Pressing → Supervisor | weights, outputs, temperature/pressure/time per stage, `start_ms`/`end_ms` for latency |
| `AlarmMsg` | QC → Supervisor pipe | batch, stage, alarm type, bad value |
| `GuiStatus` | `FIFO_GUI` | state of each stage, current batch, totals, latency, throughput |

`_Static_assert` in `common.h` guarantees every message fits in `PIPE_BUF`, so writes from several processes never mix.

### 5. Config file

`KEY = value` or `KEY = min-max`, `#` for comments. Full list with defaults: [`configs/default.txt`](configs/default.txt). Each key is written next to its field in `Config`.

### 6. Skeleton of a stage process

All the processing logic is ready in `src/stages.c`. A stage process only wraps it with I/O:

```c
int main(int argc, char *argv[])
{
    Config cfg;
    Batch  b;

    signal(SIGINT, SIG_IGN);              /* only the Supervisor handles Ctrl+C */
    seed_random();                        /* different random numbers per process */
    load_config(argv[1], &cfg);           /* config parser */

    int in_fd  = atoi(argv[2]);
    int out_fd = atoi(argv[3]);
    int qc_fd  = open(FIFO_QC, O_WRONLY);

    /* read until the previous stage closes its pipe (EOF) */
    while (read(in_fd, &b, sizeof(Batch)) == sizeof(Batch)) {
        stage_crushing(&b, &cfg);                 /* ready-made logic */
        write(qc_fd,  &b, sizeof(Batch));         /* copy to Quality Control */
        write(out_fd, &b, sizeof(Batch));         /* send to next stage */
    }

    close(out_fd);                        /* next stage gets EOF and finishes too */
    close(qc_fd);
    return 0;
}
```

### 7. Normal end = the pipeline drains itself

When Reception has emptied all containers it closes its `out_fd`. Cleaning gets EOF, leaves its loop and closes its own `out_fd`, and so on down to Pressing. The Supervisor gets EOF from Pressing, prints the report and shuts down QC and the GUI.

> ⚠️ EOF only arrives when **every** copy of a pipe's write end is closed. After `fork()`, each process (and the Supervisor) must `close()` every pipe end it does not use, otherwise the pipeline never ends.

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
│   ├── common.h      # TEAM CONTRACT: structs, messages, signal & FIFO names
│   ├── utils.c/.h    # random numbers in a range, stage names, now_ms()
│   └── stages.c/.h   # processing logic of the 6 stages (no IPC)
├── tests/
│   └── test_stages.c # runs all stages in one process to check the logic
├── configs/
│   └── default.txt   # all config keys with default values
├── docs/             # assignment, design notes
└── Makefile
```

## Build & run

Safiya's performance module is available in `src/performance.c/.h`.
Run `make test_performance && ./test_performance` on Linux for its unit tests.
Integration instructions and metric definitions: `docs/safiya-performance.md`.
Fault helpers, OpenMP summary, tests and benchmark are also available.
See `docs/safiya-course-guide.md` for course-example references, Ubuntu commands,
integration hooks and remaining work. Run `make test` for all current tests.
Optional stage/material/equipment-reading and isolated IPC fixtures:
`make test_extended`. Coverage and pending team integration cases are listed in
`docs/safiya-stage-ipc-matrix.md`.
Optional configuration/completion validation and its integration boundaries are
described in `docs/robustness-plan.md`; its new tests also run in `make test_extended`.

```bash
make            # builds test_stages
./test_stages   # runs every batch through the 6 stages (no IPC yet)
make debug      # adds -D_DEBUG_ for the instructor's gdb method
make clean
```

---

## Status

- [x] Stage logic (Reception … Pressing) with a single-process test
- [x] Team contract: messages, signals, FIFOs, process arguments, config keys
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
