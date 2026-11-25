# Final integration fixes - supplied Linux validation passed

This is a separate reviewed copy of the supplied final-merge ZIP. No GitHub branch
or original ZIP has been overwritten. No new set of presentation cases was added.

## Changes

1. Supervisor links/calls the existing fault policy instead of separately counting
   every alarm. Only unique batch/stage/type events consume the alarm threshold.
2. Its old child shutdown loop is replaced with managed_shutdown. Statuses already
   collected by the normal reaper are passed as reaped, so only one owner reaps
   each child. GUI remains outside production shutdown, preserving final review.
3. Normal completion waits for QC to consume queued stage readings. Supervisor
   observes Pressing EOF, reaps all stage writers, requests SIG_QC_DRAIN (SIGUSR2),
   keeps consuming alarms, and accepts clean alarm-pipe EOF plus successful QC exit
   as acknowledgement. A five-second deadline bounds this final drain wait.
4. Urgent failure/user/time stops do not wait for normal drain. They stop production
   using bounded child shutdown. In-flight/unchecked work can remain incomplete.
5. Supervisor report uses the existing PerformanceStats helper. Its production
   timing endpoint is frozen before drain/shutdown, excluding teardown time.
6. MAX_ALARMS=0 now explicitly disables the numerical count threshold, preserving
   the merged Supervisor's prior meaning. Critical/invalid events and the bounded
   128-key alarm-history limit still request stop. Negative limits are rejected.

No Batch, AlarmMsg or GuiStatus field/layout changed. The only shared protocol
addition is SIG_QC_DRAIN. Rebuild QC and Supervisor together; an older QC does not
understand this request. It is not an extra stage or a second fault detector.

The QC-empty acknowledgement is valid because the request is sent ONLY after all
production writers have exited. A fixed sleep or FIFO emptiness while writers are
still alive would not establish completion. QC's own FIFO descriptor remains O_RDWR
to avoid premature EOF during normal production.

The Supervisor's unique-alarm count and QC's delivered-alarm count have different
meanings if duplicate messages are injected. Normal nonduplicate runs should match.
Completed oil remains simulated finished output, not quality-certified output.

## Run in Ubuntu

Close other simulations first; fixed FIFO paths prevent safe concurrent instances.

```bash
make clean
make test
make regression
make all
```

`make regression` requires python3 and uses real stages, real QC and the actual
Supervisor. Only the GUI executable is replaced by a clearly named headless test
fixture that exits on the final telemetry event. Production `make run` still uses
the OpenGL GUI. No synthetic stage/QC executable replaces real production code.

The regression checks normal totals, queued QC readings, real injected fault
shutdown, and a SIGSTOP-held worker requiring SIGKILL. Each run is bounded and
isolated into its own process group for test-only cleanup. It refuses to start if
the fixed FIFO paths already exist. A failed/interrupted regression may leave its
FIFOs: inspect the failed run before cleanup; do not blindly delete another run's
paths. This is integration verification of existing responsibilities, not another
presentation-case framework.

Then run the actual GUI with faults disabled for a normal demonstration:

```bash
sed -E 's/^[[:space:]]*FAULT_PROB_PCT[[:space:]]*=.*/FAULT_PROB_PCT = 0/' configs/default.txt > configs/normal-check.txt
./supervisor configs/normal-check.txt .
```

Expect final QC and Supervisor completed-batch counts to agree, a final-drain
acknowledgement, and zero production children alive. The final dashboard remains
open by design; close it to return to the terminal. Verify the alarm/fault paths
with the regression before marking the release complete.

## Validation status

Source/dependency checks and Python syntax validation can be done on Windows.
Safiya supplied successful Ubuntu output for make test and all four integration
regressions on this patched version, followed by normal and alarm GUI runs. These
were executed by Safiya, not by the agent's Windows terminal. See docs/validation.md.
The release packaging script records a fresh build/test log and includes actual
Linux executables when run in Ubuntu; that packaging step is still required.

## Remaining limits (unchanged scope)

No automatic repair/retry, hung-process watchdog or quality-approval protocol was
added. GUI telemetry remains best-effort. General config/parser hardening, startup
resource-failure cleanup and multi-reader dispatch assumptions are not rewritten.
Shutdown is bounded but cannot guarantee prompt termination/reaping of a process
blocked uninterruptibly in the kernel. The final GUI wait remains intentionally
user-controlled, separate from the bounded production-child shutdown.
