# Robustness: prevention, detection, reaction and evidence

## New boundary validation (not yet run or integrated)

input_validation.c/.h contains optional, side-effect-free helpers using existing
Config and Batch definitions. No common.h, stage logic, IPC path, or other team
member's implementation changed. test_validation is part of make test_extended.
The earlier tests passed in Safiya's Ubuntu output; this NEW validation suite still
needs compilation and execution there.

validate_config rejects unsafe configuration values after the parser fills defaults.
It checks finite/ordered ranges, nonnegative controls, strictly positive chunks,
positive worker counts, percentage bounds and combined oil/water maximum <=100%.
The combined maximum is necessary because oil and water percentages are sampled
independently. It also bounds stage milliseconds to avoid wrapping the existing
unsigned *1000 sleep conversion. It is not a parser and does not detect unknown,
duplicate or missing textual keys. It does not enforce a hardware worker limit,
resource budget, or minimum chunk-to-container ratio; extreme scale still requires
team decisions. An implementation may have further sleep API constraints.

Empty containers and zero containers are accepted as empty-workload scenarios.
MAX_ALARMS=0 is accepted structurally, but whether it disables alarms or stops
immediately MUST be agreed by the team. No operational meaning was imposed.

Suggested parser-owner integration (coordinate before merging):

```c
ValidationError error;
if (validate_config(&cfg, &error) < 0) {
    fprintf(stderr, "Invalid config: %s: %s\n", error.field, error.reason);
    /* Return failure before creating the child processes. */
}
```

validate_batch_completion rejects malformed IDs/stages/material values/timestamps,
premature final outputs, unseparated paste after Pressing, and outputs that exceed
input mass within a documented rounding tolerance. It checks completion messages,
not arbitrary in-progress GUI events. It cannot establish exact wash losses without
before/after snapshots; it checks an upper mass bound, not full mass conservation.
Current stage tests provide known snapshots for their stronger conservation checks.
It assumes the existing model where wash water is recorded separately from weight.

It deliberately does not reject sensor temperature/pressure/time anomalies: those
must reach QC. Structural acceptance is NOT quality approval. A failed structural
check must be logged and handed to the team's agreed malformed-message policy;
do not silently drop a batch and then report the run as completely successful.
ValidationError contains local string pointers: never write this struct to IPC.

## Evidence that makes a demonstration convincing

For each demonstrated scenario capture:

1. Scenario ID, reproducible input and affected batch/stage.
2. Expected detection and expected team-approved reaction.
3. Actual readings, alarm, Supervisor action and final report.
4. Exit status, no remaining children, and FIFO cleanup where relevant.
5. Whether the result passed, failed or is not implemented yet.

A list of cases is not evidence of handling. Standalone IPC tests do not prove the
team application handles the same failures. Tests of abnormal readings do not
diagnose physical motor damage or demonstrate a stuck-stage watchdog.

## Priority integration demonstrations

| ID | Trigger | Required observable behavior | Current status |
| --- | --- | --- | --- |
| R01 | CHUNK_KG=0 | Reject before starting workers; field/reason visible | Helper/test added; unrun; parser hook pending |
| R02 | Oil max + water max >100 | Reject impossible settings | Helper/test added; unrun; parser hook pending |
| R03 | Completion contains negative/NaN mass | Reject as malformed; preserve totals; log and apply team policy | Helper/test added; unrun; receiver hook pending |
| R04 | Zero containers | No hang/division by zero; coherent empty report | Module checks available; pipeline pending |
| R05 | Last container remainder <chunk | Process exact remainder, drain all stages | Stage fixture passed; pipeline pending |
| R06 | Malaxation temperature just over max | Correct alarm; agreed action; GUI reflects it | Reading detection passed; integration pending |
| R07 | Pressing pressure below minimum | Correct stage/batch/value; agreed action | Reading detection passed; integration pending |
| R08 | Temperature+pressure+time anomaly | Three alarm messages; no reliance on three distinct signals | Module detection tested; alarm transport pending |
| R09 | Repeated completion | Count oil/completed batch once | Deduplication not implemented |
| R10 | Stage process exits unexpectedly | Detect via waitpid; no downstream indefinite wait | Supervisor pending |
| R11 | Stage hangs without exit | Detect by agreed heartbeat/start-time deadline | Monitoring protocol not implemented |
| R12 | QC/GUI reader disappears | Controlled error/shutdown; no unexplained blocking | Isolated broken-pipe fixture passed; app pending |
| R13 | Ctrl+C during blocked I/O | Bounded shutdown, children reaped, FIFO cleanup | App integration pending |
| R14 | Restart immediately after fault shutdown | Starts cleanly; no stale path interference | App integration pending |

Coordinate R09-R14 with owners rather than writing a competing Supervisor/QC.
Use the supplied course fork/pipe/fifo/signal patterns and debugging workflow.
Keep OpenMP confined to independent computation; don't add shared-memory races
to control logic. Neither baseline means every configuration is validated, nor do
passing functional tests establish hard real-time deadline guarantees.
