# Stage, equipment and communication edge-case coverage

## Scope and team boundaries

Added tests only, plus optional Makefile targets and ignore entries. No changes to
common.h, Config, Batch, AlarmMsg, signal names, FIFO names, process arguments,
stages.c, or another member's process code. No stop/retry/discard policy is imposed.
The new fixtures have NOT yet been compiled/run in Safiya's Ubuntu VM. Earlier
passing tests in safiya-results.md do not establish that these new tests pass.

Run from the project directory on Ubuntu:

```sh
make clean
make test_extended
```

The new tests should print Reception/Materials/Reading scenario and Pipe/FIFO/Signal
success messages. Assertions stop on a failure. test_ipc_edges has a 10-second
alarm guard; a timeout is failure, not a pass. Its FIFO uses a unique private
/tmp/olive-test-* directory, not the team's fixed production FIFO paths. If forcibly
interrupted, inspect that test directory; a stale test directory does not affect
the application's FIFOs. Run tests without -DNDEBUG so assertions remain enabled.

## Automated stage fixtures: test_olive_edges.c

| Stage | Fixture | Expected result |
| --- | --- | --- |
| Reception | Empty container | No batch generated |
| Reception | 25 kg container / fixed 10 kg chunks | 10, 10, 5 kg then end; total 25 kg |
| Reception | Tiny positive remainder | One positive chunk, zero left, then end |
| Reception | Reused Batch object | Old outputs/timing cleared on new reception |
| Cleaning | Zero, tiny, normal and larger input | Input = debris + remaining weight within tolerance |
| Cleaning | 0% and 100% debris | No removal or all material removed |
| Washing | Fixed water ratio and wash loss | Correct water use and remaining mass |
| Washing | 100% wash loss | Zero remaining mass |
| Crushing | Each fixture input | Mass unchanged; not a model of actual pit size |
| Malaxation | Each fixture input | Mass unchanged; not a model of droplet chemistry |
| Pressing | Multiple input sizes | Nonnegative outputs; oil + vegetable water + pomace = paste |
| Pressing | 0% oil, 100% vegetable water | Zero oil/pomace, all water |
| Whole sequence | Every fixture | Batch and container IDs preserved |

Zero input/all-debris fixtures check arithmetic behavior; whether to forward an
empty batch is a team policy still to decide. Large fixture values test arithmetic,
not an assertion about the physical machine's capacity. Durations are zero in
these fixtures to avoid slow tests; real timing is measured separately.

## Equipment symptom fixtures, NOT device diagnosis

| Stage/tool | Simulated observable symptom tested | Existing alarm |
| --- | --- | --- |
| Reception/conveyor | Reported duration above max | ALARM_TIMEOUT |
| Cleaning/blower | Reported duration above max | ALARM_TIMEOUT |
| Washing/pump | Pressure above allowed max | ALARM_PRESSURE |
| Crushing/crusher | Pressure above allowed max | ALARM_PRESSURE |
| Malaxation/mixer | Temperature above allowed max | ALARM_TEMPERATURE |
| Pressing/press | Pressure below allowed min | ALARM_PRESSURE |

Every case checks alarm type, stage and batch ID. These fixtures create readings,
not mechanical failures. Delay readings are not a hung-process watchdog. The
generic fault suite also covers high/low boundaries and combined anomalies.

## Communication fixtures: test_ipc_edges.c

| Fixture | Expected result |
| --- | --- |
| Child writes one message in two pieces | Reader assembles an AlarmMsg correctly |
| EOF after complete message | Clean end, not an extra message |
| EOF after one byte | Truncated message classified separately |
| Pipe reader closes | Writer gets EPIPE with SIGPIPE ignored for this test |
| FIFO already exists | EEXIST recognized |
| Nonblocking FIFO writer without reader | ENXIO recognized |
| FIFO message, writer close and cleanup | Correct message, EOF and removed path |
| Blocked signal then pending delivery | Flag handler runs after atomic unmask/wait |

The fragmented-write test exercises assembly across a short message stream; OS
scheduling may coalesce the pieces into one read. These local helpers are test
fixtures, not replacements for the team's IPC library. Passing them does NOT prove
the application's process code handles these cases. EINTR retry exists in the
test reader, but deterministic EINTR injection is not covered by this fixture.

## Scenarios awaiting team implementation or integration

| Situation | Missing observation/control | Owner to coordinate with |
| --- | --- | --- |
| Belt jam, motor failure or empty-sensor stuck | Belt state/heartbeat and sensor validation | Shatha + Lara |
| Blower stopped or debris remains | Motor feedback / residual-debris measure | Shatha + Aroob |
| Water tank empty, pump stopped, wash quality poor | Water availability/flow/quality readings | Shatha + Aroob |
| Crusher jam, foreign object or overload | Motor/load or jam event | Shatha + Lara |
| Mixer stopped despite normal temperature | Mixer speed/heartbeat | Shatha + Aroob |
| Press leak or blocked outlet | Pressure may indicate a symptom; leak/flow diagnosis needs more data | Shatha + Aroob |
| Oil tank full, poor separation | Capacity and separation-quality model | Team |
| Rotten olives, stones, contamination | New material-quality model | Team; optional scope |
| Negative/NaN weight, zero chunk, invalid ratios | Config/input rejection before stage functions | Shatha; Safiya supplies tests after API exists |
| More than 100% combined oil/water output | Parser must reject inconsistent ratio ranges | Shatha |
| No-flow/hung stage with no report | Heartbeat/start-event timeout | Lara + Aroob |
| Process crash | SIGCHLD/waitpid and agreed safe reaction | Lara |
| Duplicate/discarded batch | Deduplication and success/discard semantics | Safiya + team |
| FIFO fills, reader disappears, startup ordering | Nonblocking/poll/error/shutdown policy | Lara + Aroob |
| Many writers, shared worker input, partial reads | Framing and dispatcher/reader ownership | Lara + Shatha |
| Coalesced alarms, alarm bursts | Drain messages; do not count signal deliveries | Lara + Aroob |
| Ctrl+C during blocked I/O / in-flight work | Safe shutdown and child reaping | Lara + team |
| Two simultaneous project instances | Unique FIFO paths or explicit single-instance policy | Lara |

Do not claim these pending scenarios are implemented or tested. Existing stage
functions assume valid config/input and do not reject all of these cases. Keep
changes in small test/module commits and coordinate any common.h extension first.

## Course-resource basis

- pipe/pipe1.c: fork, close unused pipe ends, send bytes between related processes.
- fifo/local.h and FIFO examples: fixed-size messages and filesystem FIFO lifecycle.
- signal examples: notification/control; adapted with sigaction and flag-only
  handlers rather than copying obsolete sigset calls or printing in a handler.
- basic fork/exec and args: process ownership and checked invocation arguments.
- rand/srand: deterministic fixed test inputs or explicit forced faults, rather
  than waiting for a random mechanical symptom.
- OpenMP reduction/timing/race examples: keep earlier reduction tests separate
  from signal/IPC fixtures; do not introduce threads into another member's loop.
- Debugging notes: -g, breakpoints and following/attaching to a test child. The IPC
  alarm timeout may fire while stepping; use GDB on smaller fixtures or temporarily
  adjust the test-only guard while debugging, then restore it before recording tests.
