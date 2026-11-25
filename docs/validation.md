# Validation evidence

Evidence below was supplied by Safiya from Ubuntu VirtualBox on November 25, 2026.
It was not executed by the assistant's Windows terminal. A fresh release build
and its output are recorded by scripts/package_submission.py.

## Unit and focused tests

make test completed successfully, including the six numbered edge cases,
fault policy, performance, OpenMP summary and managed-shutdown tests. The original
sequential stage demonstration also completed.

## Integrated regression

make regression reported:

```text
PASS: normal completion and matching QC totals
PASS: QC backlog drained before normal shutdown
PASS: real injected fault reaches Supervisor policy
PASS: unresponsive stage is force-stopped and reaped
```

These runs use real production stages, QC and Supervisor, with only a headless
dashboard fixture. Normal application execution uses the actual OpenGL GUI.

## Normal run: terminal evidence

| Item | Supplied observation |
| --- | --- |
| Completed batches | QC 52; Supervisor 52 |
| Oil | QC 108.05 kg; Supervisor 108.05 kg |
| Average latency | QC 51792.05 ms; Supervisor 51792 ms (rounded) |
| Running time | 117.5 seconds |
| Throughput | 26.56 batches/minute |
| Alarms | 0 |
| Production children alive | 0, excluding the intentionally retained dashboard |
| Final handshake | QC drain acknowledged by alarm-pipe EOF and clean QC exit |

## Separate normal run: GUI evidence

The supplied screenshots show 49 completed batches, 103.37 kg oil, 28.6 batches/min,
all stages ended, 294 observed stage readings (49 x 6), and zero alarms.
The displayed material totals sum to the displayed 710.96 kg original input.
This is a different randomized run from the 52-batch terminal evidence; do not
combine their figures into one experiment.

GUI telemetry reported 13 dropped events and one incomplete history in that run.
Telemetry is observational and best-effort; complete event capture is not claimed.

## Alarm demonstration: GUI evidence

The supplied GUI screenshots show termination at 5/5 alarms after approximately
5.9 seconds, with the reason "too many quality alarms". Examples include Reception
temperature 27.5 C (configured maximum 25 C) and Washing duration 1501 ms
(configured maximum 1500 ms). No batch reached Pressing, so completed count and
oil are zero. Interrupted work is shown as dropped, rather than finished.

The terminal report for this particular GUI fault run was not supplied. Cleanup
and policy behavior are separately supported by the passing regression above.

## Build and measurement qualifications

The initial GUI build lacked png.h; libpng-dev is required. A subsequent real GUI
run is supplied as evidence of working graphics, not an independently captured
clean-build log. Future-timestamp Make warnings occurred after Windows ZIP
extraction; synchronize the VM clock and refresh copied timestamps if necessary.

Earlier OpenMP benchmark measurements are preliminary, use synthetic reporting
records, and are not pipeline speedup. The release script records fresh benchmark
output with requested thread limits of 1 and 2. Actual team size is not measured.

The passing checks do not establish hard real-time deadlines, mechanical fault
diagnosis, automatic repair/retry, or correctness for every possible configuration.
