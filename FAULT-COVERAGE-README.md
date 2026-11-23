# Six Focused Edge Cases

Branch: `feature/faults-perf`. This replaces the previous large coverage inventory.

| # | Edge case | Handling | Test |
| --- | --- | --- | --- |
| 1 | Final olive remainder is smaller than a chunk | Process 10 + 10 + 5 kg from 25 kg, then finish | test_remainder |
| 2 | Batch 2 finishes before Batch 1 | Accept both; preserve correct totals and average | test_performance |
| 3 | Temperature, pressure and time fail together | Detect all three independently | test_faults |
| 4 | Same alarm arrives twice | Count once per batch/stage/type | test_fault_policy |
| 5 | Several alarm messages share one signal notification | Read messages rather than count signals | demo_fault_handling |
| 6 | Child ignores SIGTERM | Grace deadline, SIGKILL escalation, bounded reaping | test_managed_shutdown |

Safiya supplied successful Ubuntu output for `make clean` and `make test` on this
six-case version. Make warned about future file timestamps; the tests completed
successfully. This is standalone-module evidence, not full production integration.

The main temperature/pressure/timeout handling, critical stage-down policy,
performance metrics and OpenMP comparison remain. Ordinary defensive checks are
part of those functions, not additional presentation scenarios.

See [README.md](README.md) for build commands, course-resource basis, integration
responsibilities and limitations. Automatic repair/retry, a hung-process watchdog
and full pipeline integration are not claimed.
