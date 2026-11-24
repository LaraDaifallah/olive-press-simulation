# Supervisor — design and decisions (Lara)

The Supervisor is the first and last process of the simulation. It **starts** every process and connects them, **watches** for events while the press runs, and **stops** everything safely and prints the report.

```
./supervisor <config_file> [bin_dir]        # bin_dir = where the stage programs are (default ".")
make run-stubs                              # run it with the fake programs in tests/stub_stage.c
```

---

## What it does, in order

| # | Step | Code |
|---|---|---|
| 1 | Install signal handlers | `catch_signal()` |
| 2 | Create the 6 pipes, the alarm pipe and the 2 FIFOs | `pipe()`, `make_fifo()` |
| 3 | Start QC and GUI | `start_child()` |
| 4 | Start the stages from Pressing back to Cleaning, then Reception | `start_child()` |
| 5 | Close every pipe end it does not use | `close_pipes_except()` |
| 6 | Start the time limit | `alarm()` |
| 7 | Main loop: read finished batches, react to signals | `main()` |
| 8 | Safe shutdown | `shutdown_children()`, `remove_fifos()` |
| 9 | Final report | end of `main()` |

---

## Decisions

### Processes

| Decision | Alternatives | Why |
|---|---|---|
| Every stage is a **separate process** | Threads in one program | Isolation: a crashing stage does not bring down the others, and the Supervisor sees it (SIGCHLD) and reacts. Each machine of a real press is an independent device. |
| `fork()` + **`exec()`** of a separate program per stage | `fork()` only, one big source file | Each team member owns separate files (parallel work, no conflicts); each stage can be tested alone; the instructor's debugging guide assumes "children processes C-files". |
| PIDs kept in an array with a name | Not keeping them | Needed to send signals, to know **which** process died, and to reap every child. |
| `fflush(stdout)` before every `fork()` | – | Found by testing: without it, buffered text is copied into the children and printed several times. |
| Children ignore `SIGINT` before `exec()` | Each stage does it itself | Ctrl+C reaches every process in the terminal. Ignoring it in the Supervisor's code guarantees that only the Supervisor decides, even if a stage forgets. An ignored signal stays ignored after `exec()`. |

### Pipes

| Decision | Alternatives | Why |
|---|---|---|
| A **chain of pipes**, one between each pair of stages | One shared FIFO for all batches | Data flows one way and in order, between related processes: exactly what an anonymous pipe is for. It is also the *pipeline register* of our CPU-pipeline design. |
| Pipe fd numbers passed as **arguments** | Fixed fd numbers with `dup2()` | Simple and visible; matches the instructor's `args.c` style. |
| Stages started **from the end of the line** | From the start | Reception needs Cleaning's PID to send the belt signals, so Cleaning must exist first. |
| Several **workers** of a slow stage share the same in/out pipe | One pipe per worker + a dispatcher | A `Batch` (128 bytes) is smaller than `PIPE_BUF` (4096), so each `read()`/`write()` moves exactly one whole batch; the kernel distributes batches between workers for free. Like a superscalar CPU with two units for the slow stage. |
| Every process **closes the pipe ends it does not use** | – | A reader only gets EOF when **every** copy of the write end is closed. Without this the pipeline never ends. |
| The last pipe returns finished batches **to the Supervisor** | Pressing prints the totals | The Supervisor owns the report and knows when the line is empty (EOF). |

### Normal end

| Decision | Alternatives | Why |
|---|---|---|
| The line **drains itself**: Reception closes its pipe → each stage gets EOF, finishes and closes its own → the Supervisor gets EOF | The Supervisor kills everyone when it thinks it is over | No batch is lost: every batch already inside the line is finished first, like a CPU pipeline that drains. |

### Signals

| Signal | From | Supervisor's reaction |
|---|---|---|
| `SIGINT` | Ctrl+C | stop: *stopped by user* |
| `SIGALRM` | `alarm(SIM_DURATION_SEC)` | stop: *simulation time is over* |
| `SIG_QC_ALARM` (`SIGUSR1`) | QC | read all `AlarmMsg` from the alarm pipe, count them; stop when `MAX_ALARMS` is reached |
| `SIGCHLD` | kernel | `waitpid(WNOHANG)`; a child that exits with an error or is killed → stop: *a process died* |

| Decision | Alternatives | Why |
|---|---|---|
| Handlers **only set flags**; the work is done in `main()` | Print / read / waitpid inside the handler | `printf`, `malloc`… are not async-signal-safe: calling them in a handler can deadlock or corrupt output. |
| `sigaction()` **without `SA_RESTART`** | `sigset()` as in the lab examples | We need the blocking `read()` to return with `EINTR` when a signal arrives, so the Supervisor reacts immediately instead of waiting for the next batch. (The instructor also notes `sigset` is obsolete.) |
| QC sends **signal + message**: writes an `AlarmMsg` to a pipe, then rings `SIG_QC_ALARM` | Signal only / message only | A signal is immediate but carries no data; the pipe carries the details. The alarm pipe is non-blocking so we can read *all* pending alarms (several signals can merge into one). |
| A **dead stage stops the whole press** | Restart the stage | Batches inside the dead stage are lost and the line is blocked; in a real press the line stops for maintenance. (Recovery policies can be added with Safiya's fault policy.) |

### FIFOs

| Decision | Alternatives | Why |
|---|---|---|
| The Supervisor **creates** `FIFO_QC` / `FIFO_GUI` before forking and **removes** them at the end | Each process creates them | One owner = no race about who creates it, and no files left in `/tmp`. A leftover from a crash is removed before `mkfifo`. |
| **QC and GUI are started first** | Any order | They are the *readers*. A writer's `open()` blocks until a reader exists, so stages never wait long. |

### Shutdown

| Decision | Alternatives | Why |
|---|---|---|
| `SIGTERM` to every live child → **2 s grace** → `SIGKILL` to whoever is left → reap everyone | `SIGKILL` at once | `SIGTERM` lets a process clean up (close files, FIFOs); `SIGKILL` guarantees we never hang. Reaping all children means no zombies. |
| `alarm(0)` before shutting down | – | The time-limit alarm must not fire during the shutdown. |

### A race condition we found while testing

| Problem | Fix |
|---|---|
| When a stage dies **immediately** (e.g. its program is missing), its pipe closes, the EOF travels down the line and reaches the Supervisor **at the same moment** as the `SIGCHLD`. The loop saw the EOF first and the report said *all olives processed* instead of *a process died*. | A dead process is more important than an empty line: a failure found by `reap_children()` overrides `STOP_DONE`. And when the line looks empty we reap one last time before deciding it was a normal end. |

---

## Tested scenarios

With the fake programs (`make run-stubs`):

| Scenario | How | Result |
|---|---|---|
| Normal end | `make run-stubs` | all olives processed, report printed |
| Ctrl+C | press Ctrl+C while it runs | only the Supervisor reacts; every child stopped |
| Time limit | `./supervisor configs/default.txt stubs & sleep 1; kill -ALRM $!; wait` | stops, report printed |
| Too many alarms | `STUB_ALARMS=1 ./supervisor configs/default.txt stubs` | stops after `MAX_ALARMS` |
| A stage crashes | `STUB_CRASH=washing ./supervisor configs/default.txt stubs` | detected via SIGCHLD, everyone stopped |
| A program is missing | `mv stubs/crushing stubs/crushing.bak` then run | `exec` fails (code 127), detected, stopped |

With Shatha's real stages (test merge of `feature/supervisor` + `feature/stages`): normal end, belt stop/resume signals between Reception and Cleaning, and Ctrl+C all worked.

In every case: **no leftover processes, no zombies, no FIFOs left in `/tmp`** (check with `ps aux | grep stubs`).

---

## Merge guide (for whoever merges into `main`)

We tried merging `feature/supervisor` with `feature/stages` locally. Two things need attention.

### 1. Makefile conflict

Both branches changed the Makefile. Keep **both** sides. The resolved Makefile is:

```make
# Olive Press Simulation - ENCS4330 Project #1
CC      = gcc
CFLAGS  = -g -Wall -Wextra -Isrc
LDLIBS  =

SRC_COMMON = src/stages.c src/utils.c
OBJ_COMMON = $(SRC_COMMON:.c=.o)

BIN = test_stages supervisor

# fake programs to test the supervisor alone
STUB_NAMES = reception cleaning washing crushing malaxation pressing qc gui
STUBS      = $(addprefix stubs/,$(STUB_NAMES))

# stage processes
STAGE_BINS = reception cleaning washing crushing malaxation pressing
STAGE_LIB = src/stage_runner.o src/config.o src/stages.o src/utils.o

all: $(BIN) $(STAGE_BINS)

reception: src/reception.o $(STAGE_LIB)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

cleaning washing crushing malaxation pressing: %: src/%.o $(STAGE_LIB)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

src/stage_runner.o src/reception.o: src/stage_runner.h src/config.h
src/config.o: src/config.h

test_stages: tests/test_stages.o $(OBJ_COMMON)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

supervisor: src/supervisor.o src/config.o src/utils.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

%.o: %.c src/common.h src/utils.h
	$(CC) $(CFLAGS) -c $< -o $@

# the same stub built with every program name
stubs: $(STUBS)
$(STUBS): tests/stub_stage.o src/utils.o
	@mkdir -p stubs
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

# run the supervisor with the stubs
run-stubs: supervisor stubs
	./supervisor configs/default.txt stubs

# debug build for the doctor gdb method
debug: CFLAGS += -D_DEBUG_
debug: clean all

clean:
	$(RM) src/*.o tests/*.o $(BIN) $(STAGE_BINS)
	$(RM) -r stubs

.PHONY: all clean debug stubs run-stubs
```

Note: `supervisor` now also links `src/config.o` (next step).

### 2. The Supervisor must read the real config file

Until the parser existed, the Supervisor used fixed values (`default_config()`). After the merge, `config.h` exists, so in `src/supervisor.c`:

1. add `#include "config.h"` under `#include "utils.h"`
2. replace `default_config(&cfg);` in `main()` with:
   ```c
   if (load_config(cfg_file, &cfg) == -1)
       exit(1);
   ```
3. delete the `default_config()` function (otherwise gcc warns that it is unused)

This does not fail to compile if forgotten, it just silently uses the fixed values (30 s, 5 alarms), so do not skip it.

### 3. QC and GUI programs

The Supervisor starts `<bin_dir>/qc <config_file> <alarm_fd>` and `<bin_dir>/gui <config_file>`. With the real programs everything is in the project folder, so the run is:

```bash
make
./supervisor configs/default.txt
```

That needs `qc` and `gui` executables in the project folder with these arguments. Until they exist, copy the fake ones next to the real stages:

```bash
make all stubs
mkdir -p run && cp reception cleaning washing crushing malaxation pressing run/ && cp stubs/qc stubs/gui run/
./supervisor configs/default.txt run
```

### 4. After merging, check

```bash
make clean && make all stubs        # no warnings
make run-stubs                       # supervisor alone still works
./supervisor configs/default.txt run # real stages (see 3)
ps aux | grep -E "stubs/|run/"       # only the grep line
ls /tmp/olive_*                      # no such file
```

### Still open

| What | Who |
|---|---|
| Use `managed_shutdown()` and the fault policy | Safiya (PR #1 also changes README and Makefile, expect conflicts) |
| QC should open `FIFO_QC` so that it does not get an early EOF when all writers close for a moment (e.g. open it with `O_RDWR`) | Aroob |
