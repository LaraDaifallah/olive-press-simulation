# Supervisor — design and decisions (Lara)

> Upstream design notes from Lara's ff4171b. This working copy adapts the alarm
> loop, metrics and shutdown as described in [team-integration.md](team-integration.md).
> Tests listed below describe Lara's original version, not a verified run of the
> new integration. In particular, PIPE_BUF write atomicity does not guarantee a
> full record per read, and SIGKILL does not guarantee immediate kernel reaping.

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

---

## Tested scenarios (with the stubs)

| Scenario | How | Result |
|---|---|---|
| Normal end | `make run-stubs` | all olives processed, report printed |
| Ctrl+C | SIGINT to the whole process group | only the Supervisor reacts; every child stopped |
| Time limit | `SIGALRM` | stops, report printed |
| Too many alarms | `STUB_ALARMS=1 ./supervisor configs/default.txt stubs` | stops after `MAX_ALARMS` |
| A stage crashes | `STUB_CRASH=washing ./supervisor configs/default.txt stubs` | detected via SIGCHLD, everyone stopped |
| A program is missing | remove a stub | `exec` fails (code 127), detected, stopped |

In every case: **no leftover processes, no zombies, no FIFOs left in `/tmp`**.

---

## Integration with the team (to do)

| What | Who | Note |
|---|---|---|
| Replace `default_config()` with `load_config(cfg_file, &cfg)` | Shatha (parser) | The Supervisor already passes the config file name to every child. |
| Use `managed_shutdown()` and the fault policy | Safiya | After PR #1 is merged into `main`. |
| QC should open `FIFO_QC` so that it does not get an early EOF | Aroob | If all writers close at some moment, the reader gets EOF. Opening the FIFO with `O_RDWR` (or reopening it) avoids that. |
| Cleaning must have **1 worker** | – | Reception receives a single Cleaning PID for the belt signals. |
