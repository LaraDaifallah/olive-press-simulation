# Olive Press Simulation - Fault and Edge-Case Coverage

**Branch:** `feature/faults-perf`  
**Contributor:** Safiya

This document lists fault detection, correction responses and coverage boundaries
for Safiya's contribution to the olive-press simulation.

**There are 71 grouped scenarios below.** This is not a claim of 71 implemented
fault handlers or 71 individually executed tests. Some rows describe implemented
modules, others isolated test fixtures, and others pending functionality.

Here, **correction response** means the software action. The code does not repair
physical equipment or automatically retry batches.

## Status definitions

- **Implemented:** the relevant module exists and its supplied Ubuntu test run passed.
- **Pending integration:** a helper exists, but production processes must call it.
- **Fixture:** an isolated test or reading scenario passed; full-system handling is not established.
- **Not implemented:** additional monitoring, a protocol or a team decision is required.

Validation evidence is Safiya's supplied Ubuntu VirtualBox terminal output for
`make test_handling` and `make test_extended`. Passing those commands does not
establish end-to-end factory correctness or recovery.

## Coverage count

| Category | Grouped scenarios |
| --- | ---: |
| Stage and equipment faults | 16 |
| Configuration and olive/material cases | 21 |
| Alarm handling, statistics and data integrity | 17 |
| Communication and shutdown | 17 |
| **Total** | **71** |

## 1. Stage and equipment faults

| ID | Fault / affected stage | Detection style | Correction response | Explanation and current status |
| --- | --- | --- | --- | --- |
| A01 | Temperature above maximum - any stage | Compare current-stage temperature with configured maximum | Record alarm; request shutdown when the unique-alarm limit is reached | Implemented detection and policy. With limit 1, request shutdown on the first alarm. Production integration pending. |
| A02 | Temperature below minimum - any stage | Compare temperature with configured minimum | Apply alarm-limit policy | Limits are inclusive: a reading exactly on the boundary is accepted. Implemented; integration pending. |
| A03 | Pressure above maximum - any stage | Compare pressure with configured maximum | Apply alarm-limit policy | Detects an abnormal reading, not its mechanical cause. Implemented; integration pending. |
| A04 | Pressure below minimum - any stage | Compare pressure with configured minimum | Apply alarm-limit policy | Includes the Pressing pressure-loss scenario. Implemented; integration pending. |
| A05 | Reported processing time exceeds maximum | Compare proc_time_ms[stage] with configured maximum | Generate timeout alarm; apply alarm-limit policy | Implemented. Checks reported duration, not a process that has stopped reporting. |
| A06 | Negative reported processing time | Check duration < 0 | Generate timeout-type alarm; apply alarm-limit policy | Uses the existing timeout alarm type for an invalid duration. Implemented; integration pending. |
| A07 | Non-finite temperature or pressure: NaN / infinity | isfinite() check in detection | Detection creates an alarm; policy immediately requests shutdown because the alarm value is non-finite | Treats unusable control data as an integrity failure. Implemented; integration pending. |
| A08 | Temperature, pressure and time faults together | Three independent checks | Produce up to three alarms; count distinct batch-stage-type keys | One anomaly does not hide another through else-if logic. Implemented; transport integration pending. |
| A09 | Reception conveyor delay symptom | Reported duration exceeds maximum | Timeout alarm, then policy response | Reading fixture passed. Actual belt-jam or motor diagnosis is not implemented. |
| A10 | Cleaning blower delay symptom | Reported duration exceeds maximum | Timeout alarm, then policy response | Reading fixture passed. Actual blower feedback is not modelled. |
| A11 | Washing pump/pressure anomaly symptom | Pressure outside allowed range | Pressure alarm, then policy response | Reading fixture passed. Empty water tank or stopped pump cannot be diagnosed from pressure alone. |
| A12 | Crushing overload-pressure symptom | Pressure above maximum | Pressure alarm, then policy response | Reading fixture passed. Direct jam/foreign-object detection is not implemented. |
| A13 | Malaxation overheating symptom | Temperature above maximum | Temperature alarm, then policy response | Reading fixture passed. Mixer-speed or stopped-motor detection is not implemented. |
| A14 | Pressing pressure-loss symptom | Pressure below minimum | Pressure alarm, then policy response | Reading fixture passed. Leak diagnosis and mechanical recovery are not implemented. |
| A15 | Unexpected stage-process exit | Supervisor must use SIGCHLD notification and waitpid() status with lifecycle tracking | Policy immediately requests shutdown for ALARM_STAGE_DOWN | Policy implemented. Supervisor must distinguish failure from normal completion. Production detection/integration pending. |
| A16 | Stage hangs without exiting or sending updates | Requires heartbeat or stage-start deadline monitoring | Intended response: detect failure and request shutdown | Not implemented. Reported-time injection does not cover a process that never reports. |

## 2. Configuration and olive/material faults

| ID | Fault or edge case | Detection style | Correction response | Explanation and current status |
| --- | --- | --- | --- | --- |
| B01 | Zero or negative chunk size | Configuration validation | Reject before launching processes | Prevents Reception from repeatedly making no progress. Helper tested; parser integration pending. |
| B02 | Negative container-weight range | Configuration validation | Reject configuration | Negative olive quantities are invalid. Helper tested; integration pending. |
| B03 | Negative container count, simulation duration or alarm limit | Integer-range checks | Reject configuration | Prevents invalid control settings. Helper tested; integration pending. |
| B04 | Zero or negative workers for a stage | Worker-count validation | Reject configuration | Every stage needs at least one worker. Helper tested; integration pending. |
| B05 | Reversed range: minimum greater than maximum | Range-order checks | Reject configuration | Applies to ranges checked by the validator. Helper tested; integration pending. |
| B06 | Non-finite configured ranges | isfinite() checks | Reject configuration | Prevents unusable values from entering generation and calculations. Helper tested; integration pending. |
| B07 | Fault probability outside 0-100% or non-finite | Probability validation | Reject configuration/injection request | 0% disables random injection; 100% attempts injection on each call. Implemented and tested. |
| B08 | Percentages outside 0-100% | Percentage-range checks | Reject configuration | Applies to debris, wash loss, oil and vegetable-water percentages. Helper tested; integration pending. |
| B09 | Maximum oil percentage + maximum vegetable-water percentage exceeds 100% | Cross-field validation | Reject configuration | Independent selections could otherwise produce negative pomace. Helper tested; integration pending. |
| B10 | Negative water-use ratio | Configuration validation | Reject configuration | Prevents negative calculated water consumption. Helper tested; integration pending. |
| B11 | Excessively large configured processing time | Arithmetic-bound check | Reject configuration | Protects the existing milliseconds-to-microseconds conversion from wrapping. Helper tested; integration pending. |
| B12 | MAX_ALARMS = 0 | Fault-policy initialization rejects it | Fail policy initialization; require explicit meaning | Generic config validation accepts zero structurally, but policy requires a positive limit. Operational meaning remains a team decision. |
| B13 | Empty container | Reception sensor check | Produce no new batch | Normal edge case, not a fault. Existing stage behavior tested. |
| B14 | Last remainder smaller than chunk size | Compare requested chunk with remaining weight | Take only the remaining amount | Prevents overshooting the container quantity. Existing stage behavior tested. |
| B15 | Tiny positive remainder | Positive-weight sensor check and chunk clipping | Process the remainder, then finish | Tested with a small positive value. |
| B16 | Negative or non-finite batch weights/water use | Completion-message validation | Reject message; provide field/reason | Helper tested. Logging and operational response must be integrated; silently dropping the message is insufficient. |
| B17 | Batch output mass exceeds original input | Material-invariant check with rounding tolerance | Reject completion message | Detects impossible material creation. Helper tested; receiver integration pending. Exact loss accounting needs snapshots. |
| B18 | Final oil/water/pomace or final timestamp appears before Pressing | Stage-dependent completion validation | Reject message | Prevents premature final results. Helper tested; integration pending. |
| B19 | Completed Pressing message still contains significant paste | Compare remaining weight with tolerance | Reject completion message | Inconsistent with the current complete-separation model. Helper tested; integration pending. |
| B20 | Zero material or all material removed | Stage arithmetic and mass-balance fixtures | Maintain nonnegative, consistent outputs | Arithmetic tested. Whether empty batches continue through the pipeline remains a team policy. |
| B21 | Rotten olives, stones, contamination or full oil tank | Requires additional quality/capacity data | No automatic correction available | Not implemented. These conditions are not represented by the current message model. |

## 3. Alarm handling, statistics and data integrity

| ID | Fault or edge case | Detection style | Correction response | Explanation and current status |
| --- | --- | --- | --- | --- |
| C01 | Duplicate alarm | Match batch_id, stage and alarm type against history | Ignore duplicate for alarm counting | A changed reading with the same key still counts once. Implemented and tested. |
| C02 | Unique-alarm limit reached exactly | Compare unique count with positive limit | Transition to STOPPING; request shutdown once | Implemented and tested. |
| C03 | Invalid alarm stage, type, ID or non-finite value | Alarm-message validation | Immediately request shutdown | Prevents silently trusting malformed control data. Implemented and tested. |
| C04 | Alarm history becomes full | Capacity check before inserting key | Request shutdown | Avoids forgetting old keys and double-counting later. Current capacity: 128 sensor-alarm keys. Implemented and tested. |
| C05 | Repeated stop requests or alarms during shutdown | State-machine check | Keep original reason; do not restart shutdown | Makes stop requests idempotent. Implemented and tested. |
| C06 | Known faulted batch reaches final reporting | Look up batch ID in fault history | Caller can exclude or separately classify it | Lookup implemented. Final approval ordering/accounting pending; an unknown ID is not proof of quality. |
| C07 | Duplicate completed batch | Completion-deduplication mechanism required | Receiving process must suppress duplicate completion | Not implemented. Alarm deduplication does not deduplicate production totals. |
| C08 | Batches finish out of ID order | No increasing-ID assumption | Accept valid completions | Necessary with multiple workers. Implemented and tested. |
| C09 | Zero completed batches | Check count before average calculation | Return zero average | Prevents division by zero. Implemented and tested. |
| C10 | Zero/invalid elapsed time | Time validation | Return zero throughput or reject GUI update, depending on call | Implemented and tested. |
| C11 | Completion precedes start or timestamps are non-finite | Timestamp validation | Reject update without changing accumulated statistics | Includes a start before the statistics measurement window. Implemented and tested. |
| C12 | Negative/non-finite oil production | Value validation | Reject statistics update | Prevents corrupt totals. Implemented and tested. |
| C13 | Counter overflow or non-finite accumulated totals | Validate candidate totals before commit | Reject update; preserve previous statistics | Implemented, with relevant boundary tests. |
| C14 | Statistics exceed GUI field capacity | Integer/float range checks | Reject GUI update without partially overwriting it | Implemented and tested. |
| C15 | Serial/OpenMP totals differ beyond tolerance | Compare computed totals | Benchmark reports failure | Distinguishes permissible rounding differences from incorrect computation. Implemented; matching-result runs passed. |
| C16 | Invalid benchmark arguments or allocation failure | Checked conversion/range and malloc() checks | Print error and exit unsuccessfully | Implemented; these failure branches were not all demonstrated in the supplied output. |
| C17 | System calendar clock changes | Current shared helper uses CLOCK_REALTIME | Coordinated monotonic measurement migration recommended | Not fixed in the shared helper. Managed-shutdown deadlines already use CLOCK_MONOTONIC. |

## 4. Communication and shutdown faults

| ID | Fault or edge case | Detection style | Correction response | Explanation and current status |
| --- | --- | --- | --- | --- |
| D01 | Message arrives in pieces | Reader tracks received bytes | Assemble until a full message is available | Isolated fixture passed. Production framing/reader ownership still requires integration. |
| D02 | EOF after a complete message | read() returns zero with no partial message | Recognize clean channel end | Fixture passed. Whether channel closure is expected depends on lifecycle. |
| D03 | EOF halfway through a message | EOF with partial bytes collected | Classify as truncated message | Fixture passed. Production error/shutdown response remains to be wired. |
| D04 | Pipe reader disappears | Failed write/EPIPE with SIGPIPE handled appropriately | Supervisor should initiate controlled stop | Detection fixture passed; production response pending. |
| D05 | FIFO already exists | mkfifo() returns EEXIST | Inspect ownership/type before reuse or removal | Error recognition tested. Automatic production recovery not implemented. |
| D06 | Nonblocking FIFO writer has no reader | open() returns ENXIO | Apply bounded startup/retry or stop policy | Error recognition tested; production policy pending. |
| D07 | Multiple alarms but fewer signal notifications | Read messages independently of signal count | Process alarm messages from the pipe | Demo passed with three messages and one notification. Full Supervisor integration pending. |
| D08 | Signal arrives around wait setup | Block/unmask with sigsuspend() | Deliver pending signal without a check-then-wait race | Isolated fixture passed. |
| D09 | Child responds to SIGTERM | waitpid(..., WNOHANG) observes exit | Reap child and retain exit status | Managed-shutdown test passed. |
| D10 | Child ignores SIGTERM | Grace deadline expires | SIGKILL surviving owned child, then bounded reaping attempt | Managed-shutdown test passed. |
| D11 | Invalid, duplicate or process-group PID supplied | Validate entire PID list before signalling | Reject arguments | Prevents accidental group signalling. Implemented and tested. |
| D12 | PID is not a direct child | waitpid() ownership check returns ECHILD | Do not signal; report unresolved/error | Implemented and tested. |
| D13 | Shutdown called after children are reaped | Recorded reaped state | Return without signalling those PIDs again | Implemented and tested. |
| D14 | Child cannot be reaped within deadline | Bounded wait expires | Return unresolved; never claim clean shutdown | Handling implemented; path not demonstrated by supplied tests. Kernel-blocked processes may resist timely reaping. |
| D15 | Ctrl+C, run timeout or fatal IPC error | Supervisor event/flag | Call external-stop policy, then managed shutdown | Policy implemented; production event wiring pending. |
| D16 | Full pipe blocks graceful child cleanup | Requires IPC servicing during shutdown | Deadline may force termination; graceful draining needs coordination | Not fully handled by synchronous shutdown helper. Production event-loop design pending. |
| D17 | FIFO cleanup and open descriptors | Supervisor resource ownership/tracking | Close owned descriptors and unlink owned FIFOs | Production lifecycle responsibility; not performed by managed-shutdown helper. |

## Implementation boundaries

- Sensor limits are inclusive. Values exactly at minimum/maximum are accepted.
- Forced/random time faults change reported duration; they do not create a hung-process watchdog.
- Mechanical symptoms are simulated readings, not diagnosis of specific failed equipment.
- Alarm limit 1 requests stop on the first valid alarm. Higher positive limits allow continued simulation below the threshold; this is not product approval.
- One waitpid owner is required. Do not combine competing reapers with the shutdown table.
- Known-fault lookup is not final approval: QC alarms and completed batches can arrive over different channels.
- Completion duplicates, retry attempts and quality/discard transport need additional integration design.
- Pipes carry bytes. PIPE_BUF atomic writes do not guarantee a complete message per read, especially with multiple readers.
- Signals may coalesce; never count notifications as a substitute for reading alarm messages.
- Passing isolated tests does not prove the complete production application handles the same failures.

## Validation commands

Run from the project directory in Ubuntu:

```bash
make clean
make test_handling
make test_extended
```

Safiya supplied successful output for both targets. Keep assertions enabled;
do not build these tests with `-DNDEBUG`.

## Course-resource basis

The implementation adapts the supplied course rand/srand, fork, pipe, FIFO, signal,
argument, OpenMP reduction/timing/race-condition and multiprocessing-debugging
examples. It preserves the team's common.h interfaces and original stage code.
Signal handlers use flags; policy and shutdown execute in ordinary control flow.
OpenMP remains in independent reporting computation, not process-control logic.

## Remaining integration

Connect the helpers to the actual config parser, stage processes, QC, Supervisor
and GUI. Then demonstrate the full trigger -> detection -> decision -> response ->
cleanup path, verify final production accounting, and record failures honestly.
Automatic repair, automatic batch retry and complete recovery/restart are not
implemented.
