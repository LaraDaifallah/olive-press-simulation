# Stage processes (branch `feature/stages`)

This branch adds the config parser and the 6 stage programs. Everything follows the team contract in `src/common.h` and the main README. Nothing in `common.h`, `stages.c` or `utils.c` was changed.

## What is in this branch

| File | What it does |
|---|---|
| `src/config.c/.h` | `load_config()`: reads `KEY = value` / `KEY = min-max`, checks the values, fills `Config` |
| `src/stage_runner.c/.h` | The loop shared by every stage: read from the pipe, process, copy to QC, send on, handle signals |
| `src/reception.c` | Containers, belt and sensor. Sends the belt signals to Cleaning |
| `src/cleaning.c` ... `src/pressing.c` | 3 lines each: `main()` calls `run_stage()` with its stage logic from `stages.c` |
| `Makefile` | Builds `reception cleaning washing crushing malaxation pressing` |
| `configs/README.md` | Documents the new `auto` workers option |

## How one stage works

```
read batch from in_fd  ->  (Cleaning: wait if belt stopped)  ->  stage logic
      ->  copy to FIFO_QC  ->  write to out_fd  ->  repeat
EOF on in_fd  ->  close out_fd  ->  the next stage gets EOF too (DRAIN)
```

Reception is different: it has no `in_fd`. It makes batches from the containers and, between two containers, sends `SIG_BELT_STOP`, waits for the swap, then sends `SIG_BELT_RESUME`. After the last container it just closes its pipe, so the whole pipeline ends by itself.

## Signals in the stage programs

| Signal | What the stages do |
|---|---|
| `SIGINT` | Ignored. Only the Supervisor reacts to Ctrl+C |
| `SIGPIPE` | Ignored, so a dead next stage gives a write error instead of killing the process |
| `SIG_SHUTDOWN` (`SIGTERM`) | Sets a flag. The stage stops at once, drops a half-done batch (FLUSH), closes its pipes and exits with 0 |
| `SIG_BELT_STOP` / `SIG_BELT_RESUME` | Cleaning only. Pauses and resumes the air blower |

### The belt (Reception to Cleaning)

- Cleaning keeps both belt signals blocked while it works, so they never cut a batch in half.
- After each read it opens them for a moment (the check point). If the belt is stopped it waits in `sigsuspend()` until RESUME arrives.
- The handler counts the signals (`belt_stops`, `belt_resumes`) instead of setting a flag. If STOP and RESUME are both pending, Linux does not keep their order, so a flag could leave Cleaning paused forever. With counters the belt runs when `stops <= resumes`.

## Extra workers

- `<STAGE>_WORKERS = n` gives a stage n processes. All of them get the **same** `in_fd` and `out_fd`.
- `<STAGE>_WORKERS = auto` lets `load_config()` pick the number: enough workers for the stage to keep up with the belt, `ceil(avg stage time / avg RECEPTION_TIME_MS)`, at most 8.
- Reception must always be 1 (two Receptions would count the olives twice). `load_config()` rejects anything else.
- With several workers, batches can leave a stage **out of order**. This is normal; use `b.id` if order matters.

## Extra: predicting the run

`config_predict(&cfg, stdout)` prints the expected number of batches, the bottleneck stage and the run time, using the pipeline formula `fill time + (batches - 1) x bottleneck interval + container swaps`. It returns the total in ms, so it can be compared with the measured time in the final report. Measured runs were within about 20% of the prediction.

## Log words

The stages print one line per event with `[Stage pid] ...`. Three words match the CPU pipeline idea from the README:

| Word | Meaning |
|---|---|
| `STALL` | Belt stopped, Cleaning paused |
| `DRAIN` | Previous stage closed its pipe, this stage closes its own |
| `FLUSH` | `SIG_SHUTDOWN` arrived, the half-done batch was dropped |

## What each teammate needs from this branch

**Lara (Supervisor)**
- Replace `default_config()` with `load_config(cfg_file, &cfg)` and link `src/config.o` into `supervisor`. If it returns -1, stop.
- Fork **all** Cleaning workers before Reception, then pass every Cleaning pid to Reception: `./reception cfg out_fd pid1 pid2 ...`.
- Workers of the same stage share the same pipe ends. Close every pipe end a process does not use, or EOF never arrives.
- Create `FIFO_QC` before forking. A stage's `open(FIFO_QC, O_WRONLY)` waits until QC opens it for reading, so QC should be started together with the stages.
- Optional: `config_predict(&cfg, stdout)` at start for the report.

**Aroob (Quality Control)**
- Each stage writes one `Batch` to `FIFO_QC` after it finishes a batch, so QC gets 6 copies of every batch (one per stage). The last finished stage is in `b.stage`.
- Writes are atomic (`Batch` < `PIPE_BUF`), so read exactly `sizeof(Batch)` at a time.
- If QC exits early, the stages print one warning and keep producing without it.

**Safiya (Faults & Performance)**
- In `run_stage()` (`src/stage_runner.c`) there is a `// fault injection hook goes here` line, after the stage logic and before the batch is sent. That is the place to change values or mark a fault.
- `b.start_ms` / `b.end_ms` and `b.proc_time_ms[stage]` are filled as before by `stages.c`.

## How to get this branch and merge it

```bash
git fetch origin
git checkout feature/stages          # try it alone
make && ./test_stages

git checkout feature/supervisor      # or your own branch
git merge origin/feature/stages
```

Expected conflicts:

- **`Makefile`**: every branch edits it. Keep the lines from both sides. The merged top part should look like this:

```make
BIN = test_stages supervisor

STAGE_BINS = reception cleaning washing crushing malaxation pressing
STAGE_LIB = src/stage_runner.o src/config.o src/stages.o src/utils.o

all: $(BIN) $(STAGE_BINS)

supervisor: src/supervisor.o src/config.o src/utils.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)
```

  and `clean` must remove both `$(STAGE_BINS)` and the `stubs` folder.

- **`README.md`** (only with branches that also edit it): keep both sides. This branch only changed the Reception arguments line, the project structure, the build lines and two status boxes.

After merging, run `make clean && make` and then `./supervisor configs/default.txt .` to use the real stage programs instead of the stubs.
