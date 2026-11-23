# Integration review: fetched team branches

Reviewed local remote refs after Safiya ran git fetch origin:

- Lara: feature/supervisor at ff4171b (Rewrite code comments).
- QC/GUI: feature/quality-control-gui at ebf22ff (team-contract commit).

The fetched QC/GUI branch has no qc.c or gui.c implementation yet. Its name alone
does not establish that those programs have been pushed. Request the newer commit
or correct branch before claiming QC/GUI integration is reviewed or complete.

Lara's docs/supervisor.md explicitly lists using Safiya's fault policy and managed
shutdown as pending integration. Shared struct layouts and signal/FIFO names match;
differences in common.h are comments/formatting, not a new protocol.

## Adaptations on Safiya's working copy

Imported Lara's Supervisor and test stubs without replacing shared stage code.
The implementation now:

1. Uses PerformanceStats for counts, oil, average latency and throughput.
2. Applies fault_policy_alarm to each complete AlarmMsg; duplicate keys do not
   consume the threshold, and critical/invalid events request stop immediately.
3. Keeps Lara's waitpid event-loop reaper during normal operation, recording status.
   During shutdown it hands that state to managed_shutdown, which becomes the only
   reaper. No second shutdown loop competes to reap the same children.
4. Uses poll on BOTH nonblocking input channels, rather than blocking on Pressing
   and reading alarms only after a signal flag. A 100 ms timeout also lets already
   delivered control flags be checked without waiting for another batch.
5. Retains partial records independently for the alarm and completion streams;
   truncated EOF is an error rather than a successful completion.
6. Freezes the production measurement endpoint before shutdown grace/reaping, so
   report throughput does not include teardown time. Reports unresolved shutdown
   as failure, with the remaining-child count visible.

These are wiring/correctness changes for the existing six-case contribution, not
another edge-case framework. The main control model remains fork/exec, pipes,
signals, flag handlers and one Supervisor, following the supplied course resources.

## Run on Ubuntu (not yet executed for this integration)

Run sequentially; the team's fixed FIFO names do not isolate simultaneous runs:

```bash
make clean
make test
make supervisor stubs
./supervisor configs/default.txt stubs
STUB_ALARMS=1 STUB_DUPLICATES=1 STUB_ONE_SIGNAL=1 ./supervisor configs/default.txt stubs
STUB_STUBBORN=gui ./supervisor configs/default.txt stubs
STUB_CRASH=washing ./supervisor configs/default.txt stubs
```

Normal run: 8 completed stub batches, zero alarms, zero children alive, exit 0.
Alarm run: duplicate messages logged as ignored; stop at 5 unique alarms, zero
children alive, exit 1 (expected fault result). Messages keep being processed after
the single first notification. Data accumulated before the stop is partial output.
Stubborn run: log SIGKILL escalation for gui, then zero children alive.
Crash run: detect washing's abnormal exit and stop/reap the other children, exit 1.
Do not run another copy of the project alongside these tests.

Safiya previously verified the independent six-case modules. This imported/patched
Supervisor and changed stubs have NOT been compiled or run in the Windows authoring
environment; the earlier test results do not validate this new integration.

## Remaining boundaries

- Supervisor default_config still uses Lara's temporary defaults (30 seconds,
  alarm limit 5, two Malaxation workers). It passes a filename to children but does
  NOT parse that file itself. Shatha must provide load_config before config-driven
  experiments or fault injection can be called end to end.
- A real QC must stay available until the Supervisor stops it; early alarm-pipe
  EOF is treated as a lost control channel. Revisit lifecycle EOF rules with the
  actual QC implementation rather than guessing from stubs.
- Stub reads/writes are teaching fixtures, not hardened multi-reader dispatch.
  Multiple real workers sharing an input pipe still need agreed record ownership.
- Final completions and QC approval travel on separate channels. Current completed
  totals are not quality-certified oil totals; no discard/retry approval protocol
  or completion deduplication was invented.
- Startup failures in Lara's original fork/pipe/FIFO setup can still exit without
  full teardown; fixed FIFO path ownership/single-instance policy needs her review.
- managed_shutdown is bounded and synchronous: it does not keep draining production
  data while waiting. Forced exit may lose in-flight work; never fabricate it.
- Positive MAX_ALARMS is required by Safiya's policy. Lara's old conditional allowed
  zero as no cap; agree on its meaning when the real config parser is integrated.

Keep these changes on Safiya's branch for review. No changes to Lara's remote branch
or the QC/GUI remote branch are required to inspect or test this integration.
