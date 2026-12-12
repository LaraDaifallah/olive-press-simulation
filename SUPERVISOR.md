# Supervisor (Lara)

This branch has the **Supervisor**: the process that starts every other process, connects them, watches them while the press runs, stops everything safely and prints the final report.

**Status: done, merged into `main` and tested** with the real stages, QC and OpenGL dashboard.

The full list of decisions with the alternatives we rejected is in [`docs/supervisor.md`](docs/supervisor.md). This file is the short version.

---

## 1. What the Supervisor part added

| File | What changed |
|---|---|
| `src/supervisor.c` | **new**, the Supervisor |
| `docs/supervisor.md` | **new**, decisions and tests |
| `Makefile` | adds `supervisor` |

Commits on `feature/supervisor`, in order:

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
6. Gives Reception `MAX_IN_FLIGHT` tickets on a ticket pipe. Reception needs one ticket per batch, and the Supervisor gives one back every time a batch leaves Pressing, so the belt only moves when the press has room.
7. Main loop: reads finished batches from Pressing and reacts to signals.
8. Stops for one of these reasons, then shuts down and prints the report:

| Reason | How it is detected |
|---|---|
| all olives processed | EOF from Pressing (Reception closed its pipe, the line drained) |
| stopped by user | `SIGINT` (Ctrl+C). All children ignore `SIGINT` |
| too many quality alarms | `SIG_QC_ALARM` + `AlarmMsg` on the alarm pipe, unique alarms counted by the fault policy up to `MAX_ALARMS` |
| a process died unexpectedly | `SIGCHLD` + `waitpid(-1, WNOHANG)`, exit code != 0 or killed by a signal |

Normal end: `SIG_QC_DRAIN` to QC so it finishes its queued readings (5 s max).

Shutdown (`managed_shutdown()`): `SIGTERM` to every live child → 2 s grace → `SIGKILL` to whoever is left → reap all (no zombies) → close pipes → `unlink` the FIFOs.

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

---

## 5. Merge

Merged into `main` on 25 Nov 2026. The Makefile conflict with `feature/stages` was resolved and the Supervisor reads the config file with `load_config()`.

During development the Supervisor was tested alone with small fake programs, before the other parts were ready. They were removed after the merge, so every test below uses the real programs.

---

## 6. How to test

```bash
make                                                        # build everything
./supervisor configs/normal.txt .                           # normal end: all olives processed
./supervisor configs/alarm-demo.txt .                       # many faults: QC alarms, stops after MAX_ALARMS
./supervisor configs/default.txt .                          # then press Ctrl+C
pkill -SEGV -x washing                                      # from a second terminal while it runs: a stage crashes
```

At the end of every run the dashboard stays open to show the results. Close its window to get the terminal back. Then check that nothing is left:

```bash
ps aux | grep -E "reception|cleaning|washing|crushing|malaxation|pressing|qc|gui" | grep -v grep   # nothing
ls /tmp/olive_*                                                                                  # no such file
```
