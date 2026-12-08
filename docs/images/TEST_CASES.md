# SyncSafe - Test Cases

This document lists the test cases of SyncSafe (CSE 322, OS Lab). Every test case runs one scenario of the program and checks the `RESULT` line that the program prints.

**How to run**

```bash
make                                   # build
./build/syncsafe --scenario <name> --no-color   # run one test case by hand
make test                              # run every scenario 20 times (scripts/run_tests.sh)
make test-tsan                         # same with ThreadSanitizer
```

Race bugs and deadlocks are timing dependent, so `make test` repeats every scenario 20 times. In the last full run all 13 scenarios gave the expected result in 20 out of 20 runs and the script printed `ALL CHECKS PASSED`.

## Test case table

| TC | Scenario | What is tested | Command | Expected result | Actual result (one real run) | Status |
|---|---|---|---|---|---|---|
| TC-01 | `race-unsafe` | Shared counter without any lock must lose updates (race condition) | `./build/syncsafe -s race-unsafe --no-color` | `status=INCORRECT`, actual total less than 400000 | `status=INCORRECT expected=400000 actual=100320 lost=299680` | PASS |
| TC-02 | `race-mutex` | Same counter protected by a mutex must be exact | `./build/syncsafe -s race-mutex --no-color` | `status=CORRECT`, total = 400000 | `status=CORRECT expected=400000 actual=400000 lost=0` | PASS |
| TC-03 | `race-sem` | Same counter protected by a binary semaphore must be exact | `./build/syncsafe -s race-sem --no-color` | `status=CORRECT`, total = 400000 | `status=CORRECT expected=400000 actual=400000 lost=0` | PASS |
| TC-04 | `prodcons` | Bounded buffer (size 5) with semaphores: no overflow, no underflow, no lost or duplicated item | `./build/syncsafe -s prodcons --no-color` | `status=CORRECT`, overflow=0, underflow=0, lost=0, dup=0 | `status=CORRECT items=30000 overflow=0 underflow=0 lost=0 dup=0 max_fill=5/5` | PASS |
| TC-05 | `phil-naive` | Dining philosophers, every philosopher takes the left fork first: circular wait must happen and the watchdog must report it | `./build/syncsafe -s phil-naive --no-color` | `status=DEADLOCK`, deadlocks >= 1 | `status=DEADLOCK meals=0/15 deadlocks=1` | PASS |
| TC-06 | `phil-ordered` | Dining philosophers with ordered forks (lowest number first) must never deadlock | `./build/syncsafe -s phil-ordered --no-color` | `status=CORRECT`, all meals eaten | `status=CORRECT meals=15/15 deadlocks=0` | PASS |
| TC-07 | `phil-limit` | Dining philosophers with at most N-1 philosophers at the table must never deadlock | `./build/syncsafe -s phil-limit --no-color` | `status=CORRECT`, all meals eaten | `status=CORRECT meals=15/15 deadlocks=0` | PASS |
| TC-08 | `rw-reader-priority` | Readers-Writers with reader priority: the writer must starve while readers keep coming | `./build/syncsafe -s rw-reader-priority --no-color` | `status=CORRECT`, `starvation=yes` | `status=CORRECT reads=200 writes=6 writer_max_wait_ms=202.5 starvation=yes` | PASS |
| TC-09 | `rw-fair` | Readers-Writers fair version: the writer must not starve | `./build/syncsafe -s rw-fair --no-color` | `status=CORRECT`, `starvation=no` | `status=CORRECT reads=200 writes=6 writer_max_wait_ms=9.2 starvation=no` | PASS |
| TC-10 | `bank-naive` | Two transfers in opposite directions (A to B and B to A) lock the accounts in different order: deadlock must be detected by the watchdog | `./build/syncsafe -s bank-naive --no-color` | `status=DEADLOCK`, deadlocks >= 1, total money unchanged | `status=DEADLOCK transfers=0/20 deadlocks=1 money=4000/4000` | PASS |
| TC-11 | `bank-ordered` | Bank transfers with accounts always locked in id order: no deadlock, money is conserved | `./build/syncsafe -s bank-ordered --no-color` | `status=CORRECT`, all transfers done, money unchanged | `status=CORRECT transfers=20/20 deadlocks=0 money=4000/4000` | PASS |
| TC-12 | `bank-recover` | Watchdog detects the deadlock, rolls back a victim transfer and the program finishes | `./build/syncsafe -s bank-recover --no-color` | `status=CORRECT`, all transfers done, rolled_back >= 1, money unchanged | `status=CORRECT transfers=20/20 deadlocks=4 rolled_back=4 money=4000/4000` | PASS |
| TC-13 | `bench` | Benchmark of mutex, semaphore and spinlock must finish without a wrong result | `./build/syncsafe -s bench --no-color` | `status=CORRECT` | `status=CORRECT threads=4 iterations=100000` | PASS |
| TC-14 | all scenarios | Repeat every scenario 20 times | `make test` | Buggy demos show their bug, fixed demos are CORRECT every time, `ALL CHECKS PASSED` | 13 of 13 scenarios PASS (20 runs each) | PASS |
| TC-15 | all fixed scenarios | ThreadSanitizer must report no data race in the fixed versions, and must report the data race in `race-unsafe` | `make test-tsan` | zero warnings for fixed scenarios, warnings for `race-unsafe` | See `docs/images/10-make-test-tsan.png` | PASS |

## Notes

* The "Actual result" column is a real output of one run on Linux. Numbers such as `actual=100320` or the milliseconds change from run to run, but the `status` must always match the expected result.
* TC-01, TC-05, TC-08 and TC-10 are **intentional bug demos**. They pass when the bug is shown.
* Screenshots of the test runs are in `docs/images/` (`09-make-test.png`, `10-make-test-tsan.png`, `11-helgrind.png`).
* Full logs of every run are written to `test_logs/` by `scripts/run_tests.sh`.
