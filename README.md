<div align="center">

<img src="assets/Asoura.png" alt="Asoura logo" width="230">

# Asoura 🫒 Intelligent Olive Press Simulation

**From olive to liquid gold, one process at a time.**

A Linux olive press where every machine is a real process: they talk through **pipes**, **FIFOs** and **signals**, while a live **OpenGL** dashboard watches the oil flow.

![C](https://img.shields.io/badge/C-00599C?style=for-the-badge&logo=c&logoColor=white)
![Linux](https://img.shields.io/badge/Linux-FCC624?style=for-the-badge&logo=linux&logoColor=black)
![OpenGL](https://img.shields.io/badge/OpenGL-5586A4?style=for-the-badge&logo=opengl&logoColor=white)
![OpenMP](https://img.shields.io/badge/OpenMP-556B2F?style=for-the-badge)
![IPC](https://img.shields.io/badge/IPC-pipes%20%7C%20FIFOs%20%7C%20signals-C9A227?style=for-the-badge)

ENCS4330 Real-Time Applications & Embedded Systems · Project #1 · Birzeit University · Fall 2026/2027

[How it works](#-how-it-works) · [Quick start](#-quick-start) · [The creative idea](#-the-creative-idea-a-cpu-pipeline-made-of-olives) · [Testing](#-testing) · [Team](#-team)

</div>

---

## 🌿 What is Asoura?

A real olive press works like an assembly line: olives come in on a belt, get cleaned, washed, crushed, mixed into paste and pressed into oil. **Asoura** rebuilds that line in Linux, where **each machine is its own process**:

- 🏭 **11 processes** working at the same time: a Supervisor, 6 production stages (with extra workers on the slow ones), Quality Control and a live dashboard
- 🔗 **Real IPC**: pipes move the olives, FIFOs carry sensor readings, signals ring the alarms
- 🧪 **Random faults** in temperature, pressure and time, caught by Quality Control
- 🛑 **Safe shutdown** in every situation: no zombies, no leftover processes, no leftover FIFOs
- 📊 **Live OpenGL dashboard** with 7 tabs: Factory, Batches, Timing, Quality Control, Alarms, Production and System

---

## ⚙️ How it works

```mermaid
flowchart LR
    S(["🧠 Supervisor"]) -. "fork + exec" .-> R
    R["📦 Reception"] -->|pipe| C["🧹 Cleaning"]
    C -->|pipe| W["💧 Washing"]
    W -->|pipe| CR["⚙️ Crushing"]
    CR -->|pipe| M["🌀 Malaxation ×2"]
    M -->|pipe| P["🫒 Pressing ×2"]
    P -->|"pipe: finished batches"| S
    S -->|"🎟️ ticket pipe"| R
    R -. "SIGUSR1/2: belt stop/resume" .-> C
    R & C & W & CR & M & P -. "FIFO: readings" .-> Q["🔬 Quality Control"]
    Q -->|"alarm pipe + signal"| S
    Q -. "FIFO" .-> G["📊 OpenGL Dashboard"]
```

| Tool | Where we use it | Why this one |
|---|---|---|
| **Pipe** | Between neighbouring stages, Pressing → Supervisor, QC → Supervisor (alarms), Supervisor → Reception (tickets) | Fixed parent/child links, created before `fork` so every child inherits only its own ends |
| **FIFO** | Stages → QC, QC → GUI, everyone → GUI (telemetry) | Many writers, one reader, opened by name |
| **Signals** | `SIGINT` (Ctrl+C), `SIGCHLD` (a child died), `SIGUSR1/2` (belt and QC alarms), `SIGTERM`/`SIGKILL` (shutdown) | Short notifications. Handlers only set flags, the main loop makes the decisions |
| **`poll()`** | Supervisor's main loop | Watches the alarm pipe and the finished-batch pipe at the same time |

### 🫒 Life of one batch

1. **Reception** takes a free 🎟️ ticket, then cuts 10–20 kg of olives from the current container
2. Each stage processes the batch for a random time from the config, then sends it down its pipe and reports its readings to **QC** through a FIFO
3. **QC** checks temperature, pressure and time against the allowed ranges. On a problem it sends an alarm to the Supervisor
4. **Pressing** splits the paste into **oil**, vegetable water and pomace, then hands the batch to the Supervisor
5. The Supervisor records latency and oil, and **gives the ticket back**, so Reception can load the next batch

### 🛑 When does it stop?

| Reason | How it is detected |
|---|---|
| ✅ All olives processed | EOF travels down the pipes: each stage finishes its work, then closes its own pipe |
| ⌨️ Ctrl+C | `SIGINT` reaches only the Supervisor (children ignore it) |
| 🚨 Too many quality alarms | Unique alarms reach `MAX_ALARMS` (duplicates are not counted twice) |
| 💥 A process died | `SIGCHLD` + `waitpid(WNOHANG)` with a non-zero exit code |

Then comes the shutdown: `SIGTERM` to every child → 2 s grace → `SIGKILL` for anyone left → reap all → remove the FIFOs → print the final report.

---

## 💡 The creative idea: a CPU pipeline made of olives

The press is built like a **CPU instruction pipeline**: 6 stages, each working on a **different batch at the same time**.

| CPU pipeline | Asoura |
|---|---|
| Instruction | Batch of olives |
| Pipeline stage | Production process |
| Stall | Belt stops between containers |
| Drain | EOF moves stage by stage when the olives run out |
| Bottleneck | Slowest stage, Malaxation (2–4 s) |

**Theoretical speedup** for `k` stages and `n` batches: `(k × n) / (k + n − 1)`.
With `k = 6` and `n ≈ 59`, that is **≈ 5.5×** faster than handling one batch at a time, and a normal run lands right around there.

### 🎟️ Backpressure with tickets

A pipe can hold hundreds of batches, so at first Reception emptied every container into the pipe within seconds, long before the stages could process them. Now the press works like a real one: it only takes olives when there is room.

- The Supervisor gives Reception **`MAX_IN_FLIGHT` tickets** (8 by default, one per stage process)
- Each batch costs one ticket. With no tickets left, Reception **blocks on `read()`** and the belt waits without using the CPU
- Every finished batch gives one ticket back

Result: more olives now really means a longer run (3 containers ≈ 1.5 min, 6 containers ≈ 2.5 min), and the containers empty at the actual production speed.

### ⚖️ Extra workers only where they pay off

Malaxation and Pressing are the slowest stages, so they each get **2 workers** that read from the same pipe. A `Batch` (128 bytes) is smaller than `PIPE_BUF`, so every read and write is **atomic** and each batch goes to exactly one worker. Worker counts come from the config (`<STAGE>_WORKERS`), and the Supervisor prints what it read on its first lines.

---

## 🚀 Quick start

```bash
# 1. dependencies (Ubuntu / WSL)
sudo apt update
sudo apt install build-essential python3 libglut-dev libgl1-mesa-dev libglu1-mesa-dev libpng-dev

# 2. build
make all

# 3. run (from the project root, so the GUI finds assets/Asoura.png)
./supervisor configs/normal.txt .
```

When the run ends, the dashboard stays open so you can review the results. Close its window to get the terminal back.

### 🎛️ Configurations

Everything is set in a text config, so **no recompiling is needed**:

| File | What you will see |
|---|---|
| `configs/normal.txt` | A clean run without faults, until every olive is pressed |
| `configs/alarm-demo.txt` | 20% fault chance per stage, so QC raises alarms and the press stops itself |
| `configs/default.txt` | The team defaults, with a 5% fault chance |

Want a longer run? Increase `NUM_CONTAINERS` or `CONTAINER_KG`. Every key is explained in [`configs/README.md`](configs/README.md).

```text
NUM_CONTAINERS      = 3        # containers of olives
CONTAINER_KG        = 200-300  # random weight per container
CHUNK_KG            = 10-20    # random batch size
MAX_IN_FLIGHT       = 8        # batches inside the press at once
MAX_ALARMS          = 5        # unique alarms before shutdown
FAULT_PROB_PCT      = 0        # fault chance per stage visit
MALAXATION_WORKERS  = 2        # extra workers on the bottleneck
```

---

## 🧪 Testing

```bash
make test         # unit tests + 6 edge cases
make regression   # the real press end to end (headless dashboard)
```

| # | Edge case | Handling | Test |
|---|---|---|---|
| 1 | Last chunk smaller than a full batch | 25 kg becomes 10 + 10 + 5, then no extra batch | `test_remainder` |
| 2 | Batch 2 finishes before batch 1 | Totals and averages stay correct | `test_performance` |
| 3 | Temperature, pressure and time faults at once | Each one is detected on its own | `test_faults` |
| 4 | Duplicate alarm | Counted once (batch + stage + type) | `test_fault_policy` |
| 5 | Several alarms behind one signal | Read every record, don't count signals | `demo_fault_handling` |
| 6 | A child ignores `SIGTERM` | Escalated to `SIGKILL` and reaped | `test_managed_shutdown` |

**Manual scenarios**, each one ends with no leftover processes and no FIFOs:

| Scenario | How |
|---|---|
| Normal end | `./supervisor configs/normal.txt .` |
| Alarm stop | `./supervisor configs/alarm-demo.txt .` |
| User stop | Press **Ctrl+C** while it runs |
| A stage crashes | From another terminal: `pkill -SEGV -x washing` |
| A program is missing | Rename `crushing` and run, `exec` fails with code 127 |

---

## 📈 Performance & OpenMP

| Metric | Formula |
|---|---|
| Latency | `end_ms − start_ms` of each finished batch |
| Throughput | finished batches per minute |
| Speedup | time with 1 thread / time with N threads (same code, same input) |

The production summary uses `#pragma omp parallel for reduction(+:latency, oil)` with an **`if(n >= 5000)`** clause: small inputs stay on one thread, because starting threads costs more than the sum itself.

| Records | Speedup with 2 threads |
|---|---|
| 100 | 1.0× (runs on one thread) |
| 5,000 | ~1.1× |
| 1,000,000 | ~2.2× |

```bash
make benchmark_summary
OMP_NUM_THREADS=2 ./benchmark_summary 1000000
```

> 💡 **Lesson learned:** the press itself gets its parallelism from **processes** (pipeline parallelism, ≈ 5.5×). OpenMP threads only help when there is a **large amount of data** to sum (data parallelism). The right kind of parallelism depends on the problem.

---

## 📁 Project structure

```text
olive-press-simulation/
├── src/
│   ├── supervisor.c              🧠 starts, watches and stops everything
│   ├── reception.c               📦 containers, belt and tickets
│   ├── cleaning.c … pressing.c   🏭 one small main per stage
│   ├── stage_runner.c, stages.c  shared stage loop and processing math
│   ├── qc.c                      🔬 quality control
│   ├── gui.c                     📊 OpenGL dashboard
│   ├── faults.c                  fault injection, detection and alarm policy
│   ├── performance.c             metrics + OpenMP summary
│   ├── managed_shutdown.c        SIGTERM → grace → SIGKILL → reap
│   ├── telemetry.c               live events for the dashboard
│   └── config.c, utils.c         config parser and helpers
├── configs/                      normal, alarm-demo, default
├── tests/                        unit tests, edge cases, regression, benchmark
├── docs/                         design notes and the project description
├── scripts/                      submission packaging
└── assets/Asoura.png             logo used by the dashboard
```

📚 Deeper notes: [Supervisor design](docs/supervisor.md) · [Stages](docs/stages.md) · [Team guide](docs/team-project-readme.md) · [Validation](docs/validation.md)

---

## 👩‍💻 Team

| | Member | Part |
|---|---|---|
| 🧠 | **Lara Daifallah** | Supervisor, process lifecycle, IPC, integration and submission |
| 🏭 | **Shatha Abualrub** | Config parser, stage processes, workers and belt synchronization |
| 🚨 | **Safiya Salameh** | Faults, alarm policy, shutdown helper, performance and OpenMP |
| 📊 | **Aroob Abu Ghosh** | Quality Control, OpenGL GUI and live visualization |

---

<details>
<summary><b>📦 Building the submission package</b></summary>

<br>

```bash
python3 scripts/package_submission.py
```

The script rebuilds everything, runs the unit tests, the regression and the benchmark, checks that the programs are Linux executables, and writes a timestamped ZIP with a validation log and a SHA-256 manifest into `release/`. If an extractor drops the execute permissions:

```bash
chmod +x supervisor qc gui reception cleaning washing crushing malaxation pressing benchmark_summary
```

</details>

<details>
<summary><b>⚠️ Known limits</b></summary>

<br>

- This is a simulation: readings come from random ranges, not real sensors, and a "normal reading" is not an oil-quality certificate.
- Injected time faults change the reported time, they do not really stall a process.
- Telemetry to the dashboard is best-effort, so if the GUI is slow some events can be dropped. Production never waits for the GUI.
- FIFO paths are fixed, so run one simulation at a time.
- No hard real-time guarantees, and no automatic repair or retry after a fault.

</details>

<div align="center">

<br>

Made with 🫒 and lots of `fork()` at **Birzeit University**

</div>
