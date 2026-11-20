# Safiya's fault handling: policy and managed shutdown

## Scope

New Supervisor-callable modules, not a replacement Supervisor, QC or stage process.
The shared contract and the team's stage code remain unchanged. These new C files,
tests and demonstration have NOT been executed yet in the Windows authoring
environment. Safiya must run make test_handling in Ubuntu. Earlier passing tests
do not establish that these new tests pass.

## Policy decisions

| Event | Decision |
| --- | --- |
| Temperature/pressure/reported-time alarm, new batch-stage-type key | Count once; stop at configured positive alarm limit |
| Repeated batch-stage-type key, including changed value | Duplicate; don't consume limit twice |
| Stage process lost | Request shutdown immediately, regardless of limit |
| Malformed alarm (including nonfinite value) | Request shutdown immediately; don't silently ignore |
| Deduplication capacity exhausted | Request shutdown rather than forgetting old keys |
| Ctrl+C, run duration elapsed or fatal IPC error | Caller requests external stop |
| Any stop/alarm after STOPPING/STOPPED | No new shutdown request; first reason remains recorded |

For a conservative demonstration use limit=1: every first valid alarm requests
shutdown. For compatibility with the documented team alarm threshold, pass a
validated cfg.max_alarms >=1. Larger values explicitly allow continued simulation
below the limit; this is NOT a claim that producing food under an anomaly is safe.
This package does not decide physical food safety, mechanical repair or restart.
MAX_ALARMS=0 is rejected by this policy until its meaning is agreed; the generic
configuration validator accepts zero structurally and does not define its meaning.

State transition: RUNNING -> STOPPING -> STOPPED. Only mark STOPPED once children
are reaped and the Supervisor completes its descriptor/FIFO/report cleanup.

The deduplication key is (batch_id, stage, type), not signal delivery count. A
temperature and pressure alarm on one batch count separately. Batch IDs must be
unique for the run. Retries/repeated stage attempts cannot be distinguished with
the existing message contract; a retry protocol requires team design first.
The fixed local history holds 128 unique sensor alarms and is never sent over IPC.
If this is too small for the intended experiment, agree on a resource budget or
dynamic/history storage design rather than removing overflow handling.

QC may report NaN as a sensor anomaly. The policy treats a nonfinite AlarmMsg value
as an invalid event and requests immediate shutdown: data integrity is lost.
For stage-down events only, batch_id=-1 means unknown; stage must still be valid.
The Supervisor must distinguish unexpected exits from normal EOF-driven completion
using its lifecycle tracking before constructing ALARM_STAGE_DOWN.

## Managed process shutdown

managed_shutdown accepts a table of exact direct-child PIDs. Metadata starts zero.
It validates positive, nonduplicate PIDs before acting, checks waitpid ownership,
sends SIGTERM, waits with CLOCK_MONOTONIC, sends SIGKILL to survivors, and performs
a second bounded wait. No process-group kill, no PID 0/-1, no unrelated processes.
Reaped entries are retained so repeated calls don't signal a recycled PID.

Return 0: every child has been reaped. Return 1: unresolved child/ownership/signal
error; inspect entry.error. Return -1: invalid arguments/clock failure. Never label
the application cleanly stopped on 1 or -1. Deadlines bound polling waits under
normal OS scheduling; they are not a hard real-time guarantee. SIGKILL cannot
guarantee instant reaping of a process stuck in an uninterruptible kernel state.

There MUST be one waitpid owner. SIGCHLD handlers set flags only; don't auto-reap
or use a competing handler/thread. If Lara already reaps a child, copy its status
and set reaped=1 in the table before using this helper. ECHILD is reported rather
than guessing the PID is still owned. This helper is for direct children; escaped
grandchildren/process groups need a separate ownership design.

Call from the ordinary event loop, never inside a signal handler. The helper is
synchronous and can block that loop for the configured grace/reap windows. A child
whose graceful cleanup blocks on a full pipe can be force-terminated at the deadline;
guaranteed data draining would need Lara's shutdown event loop to keep servicing IPC.

The helper deliberately does not unlink FIFOs or close caller descriptors. Lara
owns startup/shutdown resources and must stop new work, coordinate communication,
close descriptors, unlink only owned FIFOs, and write the final report.
Forced exit may lose in-flight work; report it as incomplete, never fabricated oil.

## Integration sketch for Lara

```c
FaultPolicy policy;
if (fault_policy_init(&policy, cfg.max_alarms) < 0) {
    /* Log invalid policy configuration, fail before launching children. */
}

/* Inside the event loop, for EVERY complete AlarmMsg drained from the pipe: */
FaultAction decision = fault_policy_alarm(&policy, &alarm_message);
if (decision == FAULT_REQUEST_SHUTDOWN) {
    /* Stop admission, preserve reason, coordinate channels and resources. */
    int result = managed_shutdown(children, child_count, 1000, 3000);
    if (result == 0) {
        /* Close owned FDs, unlink owned FIFOs, report completed/incomplete work. */
        fault_policy_mark_stopped(&policy);
    } else {
        /* Report shutdown failure; don't announce a clean STOPPED state. */
    }
}
```

Link src/fault_policy.c and src/managed_shutdown.c into the existing Supervisor.
Use the macros already defined by common.h, never new raw signal/FIFO values.
Publish stage alarm state and counters using the existing QC/GUI ownership.

fault_policy_batch_flagged identifies known faulted batch IDs so they are not
silently counted as normal quality-approved production. A zero return is NOT
proof of QC approval: final batch completions and QC alarms travel on different
channels and can arrive out of order. Agree on QC completion/approval ordering
before finalizing production totals. No automatic retry/discard transport has
been added because Batch has no explicit quality/discard flag.

## Test and demonstration

```sh
make test_handling
make test_extended
```

test_fault_policy exercises threshold equality, deduplication, multiple fault types,
first-fault stop, critical process loss, invalid events, history overflow,
idempotent stop and transition guards.

test_managed_shutdown creates one cooperative test worker and one SIGTERM-ignoring
worker. It checks graceful exit, SIGKILL escalation, reaping, repeat calls, invalid
PID lists and refusal to signal a non-child. Workers acknowledge readiness after
handlers are installed; the test does not rely on a blind startup sleep. The VM
must give the cooperative worker CPU time during its one-second grace window.
A heavily paused VM can still fail that timing assertion; investigate the output.

demo_fault_handling forks a mock alarm writer. It sends one signal notification and
three AlarmMsg messages, one duplicate. The parent reads the pipe independently of
notification count, counts two unique alarms, requests shutdown and reaps its child.
This is a small real Linux IPC demonstration, not the full factory or a real QC.
Use both the policy tests and shutdown tests to demonstrate the different paths.

Tests use test-owned processes and never open production FIFOs. They use a 15-second
alarm guard. An interrupted/failed test may need inspection for test-owned remaining
workers; no blanket kill or application-wide cleanup command is provided.

## Course-resource basis

Policy uses ordinary C functions and existing structs. The demonstrator adapts the
course fork/pipe/signal patterns. Handlers set sig_atomic_t flags; actual logic
runs in the main flow. Managed shutdown combines kill, waitpid and monotonic timing
with bounded polling, and the -g build supports the supplied GDB workflow. No
OpenMP is introduced into process control; it remains in the independent reporting
computation. Do not claim these additions are fault recovery/restart: they provide
deterministic fault decisions and bounded attempts at stopping owned children.
