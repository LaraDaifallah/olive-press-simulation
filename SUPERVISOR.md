# Supervisor branch (Lara) — read this before merging

This branch has the **Supervisor**: the process that starts every other process, connects them, watches them while the press runs, stops everything safely and prints the final report.

**Status: done and tested.** It works alone (with fake stage programs) and together with Shatha's real stages (tested with a local merge of `feature/stages`).

The full list of decisions with the alternatives we rejected is in [`docs/supervisor.md`](docs/supervisor.md). This file is the short version plus what you need to merge.

---

## 1. What is in this branch

| File | What changed |
|---|---|
| `src/supervisor.c` | **new**, the Supervisor |
| `tests/stub_stage.c` | **new**, fake stage / QC / GUI programs to test the Supervisor alone |
| `docs/supervisor.md` | **new**, decisions, tests and the merge guide |
| `Makefile` | adds `supervisor`, `stubs` and `run-stubs` |
| `.gitignore` | ignores `stubs/` and `run/` |
| `src/common.h`, `src/stages.c`, `src/stages.h`, `src/utils.c`, `src/utils.h`, `tests/test_stages.c` | **comments only**, the code is the same as `main` |

Commits, in order:

| Commit | What |
|---|---|
| `9db5495` | step 1: `fork` one child per stage and `waitpid` for all |
| `a66a112` | step 2: `exec` each stage program, connect the stages with pipes |
| `e0196f1` | step 3: FIFOs, signals, alarms, safe shutdown, report |
| `81d4468` | decisions document |
| `ff4171b` | rewrite code comments (no code change) |
| `eaf191b` | fix a race condition: a dead stage was reported as "all olives processed" |
| `4329acd` | merge guide |

---

## 2. How the Supervisor works

```
./supervisor <config_file> [bin_dir]          bin_dir = where the programs are (default ".")
```

1. Installs the signal handlers (before any child exists).
2. Creates 6 pipes (`pipes[s]` goes from stage `s` to stage `s+1`, the last one comes back to the Supervisor), the alarm pipe, and the FIFOs `FIFO_QC` and `FIFO_GUI`.
3. Starts **QC and GUI first** (they read the FIFOs).
4. Starts the stages **from Pressing back to Cleaning**, then Reception (Reception needs Cleaning's PID for the belt signals). Slow stages get several workers (`<STAGE>_WORKERS`), all sharing the same pipes.
5. Every child closes the pipe ends it does not use, so EOF can travel down the line.
6. Starts `alarm(SIM_DURATION_SEC)`.
7. Main loop: reads finished batches from Pressing and reacts to signals.
8. Stops for one of these reasons, then shuts down and prints the report:

| Reason | How it is detected |
|---|---|
| all olives processed | EOF from Pressing (Reception closed its pipe, the line drained) |
| stopped by user | `SIGINT` (Ctrl+C). All children ignore `SIGINT` |
| simulation time is over | `SIGALRM` |
| too many quality alarms | `SIG_QC_ALARM` + `AlarmMsg` on the alarm pipe, counted up to `MAX_ALARMS` |
| a process died unexpectedly | `SIGCHLD` + `waitpid(-1, WNOHANG)`, exit code != 0 or killed by a signal |

Shutdown: `SIGTERM` to every live child → 2 s grace → `SIGKILL` to whoever is left → reap all (no zombies) → close pipes → `unlink` the FIFOs.

---

## 3. Main decisions (details in `docs/supervisor.md`)

| Decision | Why |
|---|---|
| One process per stage, `fork` + `exec` of a separate program | isolation (a crash does not kill the others), each member owns separate files, matches the doctor's debugging guide |
| Start the stages from the end of the line | Reception needs Cleaning's PID; like a real production line, the next machine is ready before olives arrive |
| Pipes between stages | one-way ordered data between related processes; they are the pipeline registers of our CPU-pipeline design |
| Several workers share one pipe | a `Batch` is smaller than `PIPE_BUF`, so each read/write moves a whole batch |
| Every process closes the pipe ends it does not use | otherwise EOF never arrives and the press never ends |
| Normal end = the line drains itself through EOF | no batch inside the line is lost |
| Signal handlers only set flags | `printf` and most functions are not safe inside a handler |
| `sigaction` without `SA_RESTART` | the blocking `read()` wakes up at once when a signal comes |
| QC sends signal **and** message | the signal is immediate, the pipe carries the details; we read all waiting alarms because signals can merge |
| The Supervisor creates and removes the FIFOs | one owner, no leftovers in `/tmp` |
| `SIGTERM`, grace time, then `SIGKILL` | clean exit when possible, never hangs |
| A dead process wins over "line empty" | found in testing (race between EOF and SIGCHLD) |

---

## 4. What QC and GUI must follow (Aroob)

The Supervisor starts them like this:

```
<bin_dir>/qc  <config_file> <alarm_fd>
<bin_dir>/gui <config_file>
```

| | QC | GUI |
|---|---|---|
| reads | `FIFO_QC` (one `Batch` per `read`) | `FIFO_GUI` (`GuiStatus`) |
| writes | `FIFO_GUI` (`GuiStatus`), and on a problem: one `AlarmMsg` to `alarm_fd`, **then** `kill(getppid(), SIG_QC_ALARM)` | – |
| `SIGINT` | already ignored (set by the Supervisor before exec) | same |
| `SIGTERM` | must exit (default action is fine, or clean up and exit) | same |

Two things to watch:
- **Write the `AlarmMsg` before sending the signal**, so the details are already in the pipe when the Supervisor wakes up.
- **Open `FIFO_QC` so you do not get an early EOF.** A FIFO reader gets EOF when all writers are closed at the same moment (for example when a stage finishes). Opening it with `O_RDWR` keeps one writer open, so `read()` keeps waiting instead.

The fake `qc` and `gui` in `tests/stub_stage.c` show the arguments and the alarm order (message first, then signal). They open `FIFO_QC` read-only because they are only for testing.

---

## 5. How to merge

The full step-by-step guide with the resolved Makefile is in **[`docs/supervisor.md` → Merge guide](docs/supervisor.md#merge-guide-for-whoever-merges-into-main)**. Short version:

1. **Makefile conflict** with `feature/stages`: keep both sides. The final Makefile is written in the guide, ready to copy.
2. **In `src/supervisor.c`**: add `#include "config.h"`, replace `default_config(&cfg);` with `if (load_config(cfg_file, &cfg) == -1) exit(1);` and delete `default_config()`. **No error appears if you forget this**, the Supervisor just keeps the fixed values (30 s, 5 alarms).
3. The comment-only changes in `common.h`, `stages.c`, `stages.h`, `utils.*`, `test_stages.c` merge without conflicts (we checked).
4. Safiya's PR #1 also changes `README.md` and `Makefile`, so expect conflicts there.

We applied this guide exactly as written on a test merge: no conflicts left, no warnings, and the press ran with the real stages.

---

## 6. How to test

```bash
make run-stubs                                              # normal end
./supervisor configs/default.txt stubs                      # then press Ctrl+C
STUB_ALARMS=1 ./supervisor configs/default.txt stubs        # too many alarms
STUB_CRASH=washing ./supervisor configs/default.txt stubs   # a stage crashes
./supervisor configs/default.txt stubs & sleep 1; kill -ALRM $!; wait   # time limit
ps aux | grep stubs/                                        # only the grep line = no leftovers
```

After the merge, with the real stages (until the real `qc` and `gui` exist):

```bash
make all stubs
mkdir -p run && cp reception cleaning washing crushing malaxation pressing run/ && cp stubs/qc stubs/gui run/
./supervisor configs/default.txt run
```
