# Config files

User-defined values and ranges, loaded at run time:

```
./supervisor configs/default.txt
```

- Format: `KEY = value` or `KEY = min-max`; lines starting with `#` are comments.
- Every key maps to a field of `Config` in `src/common.h` (see the comment next to each field).
- `<STAGE>` is one of `RECEPTION`, `CLEANING`, `WASHING`, `CRUSHING`, `MALAXATION`, `PRESSING`.
- A missing `<STAGE>_WORKERS` key means 1 worker.
- `<STAGE>_WORKERS = auto` lets `load_config()` choose: enough workers for the stage to keep up
  with the belt, `ceil(avg stage time / avg RECEPTION_TIME_MS)`, at most 8. Reception always has 1.
- `MAX_IN_FLIGHT` is how many batches can be inside the press at once. Reception waits for a
  free place before taking more olives, so the containers empty at the real production speed.
- There is no time limit: a run ends when the olives are done, on Ctrl+C, on too many alarms,
  or if a process dies.

Add new files here for testing (e.g. `fast.txt` for quick runs, `faulty.txt` with a high fault probability).
