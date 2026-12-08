# SyncSafe - Process Synchronization Lab

SyncSafe is a C program that shows race conditions, deadlocks and starvation on Linux, and how mutexes, semaphores and a watchdog thread fix them.

![Language: C](https://img.shields.io/badge/language-C-blue) ![Platform: Linux](https://img.shields.io/badge/platform-Ubuntu%20Linux-orange) ![License: MIT](https://img.shields.io/badge/license-MIT-green)

Language and platform: C (GCC with `-Wall -Wextra -pthread`), POSIX threads and POSIX semaphores, Ubuntu Linux

![SyncSafe: dining philosophers animation](docs/images/07-phil-ordered-animation.png)

## Course and team

Course: Operating System Lab (CSE 322), Metropolitan University
Submitted to: Khalid Bin Selim, Lecturer
Team: Team Pixel (Batch 61, Section E, Department of CSE)

| Name | ID | GitHub |
|---|---|---|
| Syed Ehsan Hussan | 242-115-221 | [syednabil-05](https://github.com/syednabil-05) |
| Syeda Nusrat Jahan Rini | 242-115-226 | [syedanusrat30](https://github.com/syedanusrat30) |
| Nusrat Jahan Muntaha | 242-115-229 | [nusratmuntaha189](https://github.com/nusratmuntaha189) |

## Screenshots

All screenshots were taken on Ubuntu (VirtualBox).

**Build** (`make`): compiles with `-Wall -Wextra -pedantic`, no warnings.

![make build](docs/images/01-build.png)

**Interactive menu** (`make run`): choose a scenario and its parameters.

![Menu](docs/images/02-menu.png)

**Race condition without a lock:** 4 threads x 100000 increments, expected 400000, but the counter ends far lower (lost updates).

![race-unsafe](docs/images/03-race-unsafe.png)

**Race condition fixed with a mutex:** the total is exact (400000, lost = 0).

![race-mutex](docs/images/04-race-mutex.png)

**Interactive menu - Producer-Consumer** (2 counting semaphores + mutex): 30000 items, no overflow, no underflow, nothing lost.

![Producer-Consumer from the menu](docs/images/05-menu-prodcons.png)

**Dining Philosophers, naive version:** every philosopher holds one fork, the watchdog finds the circular wait and aborts.

![Naive philosophers deadlock](docs/images/06-phil-naive-deadlock.png)

**Dining Philosophers, fixed by resource ordering:** all 10 meals are eaten, 0 deadlocks.

![Philosophers fixed by resource ordering](docs/images/07-phil-ordered-animation.png)

**Dining Philosophers, fixed by at most N-1 at the table:** all 10 meals are eaten, 0 deadlocks.

![Philosophers fixed by N-1 limit](docs/images/08-phil-limit-animation.png)

**`make test`:** every scenario 20 times. The buggy versions show their bug, the fixed versions are correct every time.

![make test output](docs/images/09-make-test.png)

**`make test-tsan`:** the same test with the ThreadSanitizer build (5 runs per scenario). `race-unsafe` is reported on purpose, all fixed scenarios have zero warnings.

![make test-tsan output](docs/images/10-make-test-tsan.png)

**`make helgrind`:** valgrind's helgrind on the `prodcons` scenario. The program result is still CORRECT (600 items, no overflow, no underflow, nothing lost). Helgrind prints warnings about the failed `sem_trywait` calls (error code 11, EAGAIN) that our timed wrappers make before they block, so `make` ends with an error exit code here.

![helgrind output](docs/images/11-helgrind.png)

## 1. About the project

SyncSafe is a command-line program that shows what happens when several threads use the same data without synchronization, and how mutexes and semaphores fix the problem. Every problem is run twice: first the wrong (buggy) version so that the bug is visible, then the fixed version.

It contains the classic problems (race condition, Producer-Consumer, Dining Philosophers, Readers-Writers). Our own idea is the bank-transfer deadlock together with a watchdog thread that detects the deadlock by timeout and can also recover from it. We also made a terminal animation of the dining philosophers (see section 5).

Everything is written in C. No Python and no external library is used.

## 2. How to build and run (Ubuntu)

```bash
sudo apt update
sudo apt install build-essential valgrind     # gcc, make, helgrind
make                                          # builds build/syncsafe
make run                                      # starts the menu
```

Or run one scenario directly:

```bash
./build/syncsafe -s race-unsafe                 # wrong total (race condition)
./build/syncsafe -s race-mutex                  # exact total
./build/syncsafe -s phil-naive --animate        # deadlock, animated
./build/syncsafe -s all                         # every scenario
```

Other make targets:

```bash
make test            # every scenario 20 times, checks the results
make tsan            # ThreadSanitizer build
make test-tsan       # the same test script on the ThreadSanitizer build
make helgrind        # valgrind --tool=helgrind (small numbers, it is slow)
make debug           # -O0 build for gdb
make clean
```

## 3. What the teacher asked and where it is

| # | Requirement (from the teacher's feedback) | Where / how |
|---|-------------------------------------------|-------------|
| 1 | Race condition demo: N threads increment a shared counter without a lock (wrong total), then with a mutex (exact total). Parameters: threads, iterations | `src/race.c` - scenarios `race-unsafe`, `race-mutex` (+ `race-sem`) |
| 2 | Producer-Consumer with a bounded buffer, two counting semaphores (empty, full) + a mutex; never overflows / underflows | `src/prodcons.c` - checks overflow, underflow, lost and duplicated items |
| 3 | Command-line menu to choose scenario and parameters (threads, buffer size, iterations) | `src/main.c` - interactive menu **and** command-line options |
| 4 | Thread-safe, timestamped logger; all output through one mutex-protected function | `src/logger.c` - `log_info / log_event / log_plain / log_status` |
| 5 | Run every scenario repeatedly (e.g. 20 times) in a test script | `scripts/run_tests.sh` (`make test`) |
| 6 | Dining Philosophers: naive version that deadlocks + fixed version (ordering, or at most N-1 at the table) | `src/philosophers.c` - `phil-naive`, `phil-ordered`, `phil-limit` (we implemented **both** fixes) |
| 7 | Readers-Writers: reader-priority with a writer-starvation demo, then a fair version | `src/readers_writers.c` - `rw-reader-priority`, `rw-fair` (turnstile) |
| 8 | Statistics: throughput, waiting time, number of blocked operations; slow-motion mode with `usleep` | `src/common.c` (`stats_report`, `timed_*` wrappers); `--slow MS` option |
| 9 | Visualize critical sections as a timeline log (who is inside and when) | `src/timeline.c` - ENTER/EXIT lines with "inside now: [...]" and **OVERLAP** warnings |
| 10 | Original feature: bank-transfer deadlock + watchdog thread that detects deadlock by timeout | `src/bank.c`, `src/watchdog.c` - `bank-naive`, `bank-ordered`, `bank-recover` |
| 11 | Optional: mutex vs semaphore vs spinlock performance | `src/bench.c` - scenario `bench` |
| 12 | Optional: terminal animation of philosopher states | `--animate` (or menu question) for `phil-*`, see "Animation" below |
| 13 | C only (GCC with `-Wall -Wextra -pthread`), no Python | `Makefile` (also `-pedantic`; the build has **zero warnings**) |
| 14 | Recommended tools: ThreadSanitizer, valgrind (helgrind) | `make tsan`, `make test-tsan`, `make helgrind` |

## 4. The scenarios

| Key | What you see | Why |
|-----|--------------|-----|
| `race-unsafe` | final counter is **less** than N x iterations | `counter++` is read-add-write; two threads read the same old value and overwrite each other (lost update) |
| `race-mutex`, `race-sem` | exact total | only one thread is in the critical section at a time |
| `prodcons` | buffer picture `[##.]`, never overflow/underflow | `empty` counts free slots, `full` counts filled slots, mutex protects `in/out/count` |
| `phil-naive` | all philosophers hold one fork -> stuck -> watchdog report | circular wait (all four deadlock conditions hold) |
| `phil-ordered` | all meals finish | resource ordering breaks the circular wait |
| `phil-limit` | all meals finish | N-1 seats guarantee somebody can take both forks |
| `rw-reader-priority` | writers wait ~100% of the reader runtime | readers keep the room occupied -> writer starvation |
| `rw-fair` | writers get in after ~5% | turnstile blocks *new* readers while a writer waits |
| `bank-naive` | watchdog prints `T0 -> T1 -> T0` cycle, run aborted | T0 holds A wants B, T1 holds B wants A |
| `bank-ordered` | all transfers finish | always lock the lower account number first |
| `bank-recover` | deadlock detected, victim rolled back, all transfers finish, money conserved | deadlock **detection and recovery** instead of prevention |
| `bench` | table: time, Mops/s, blocked %, avg wait | mutex vs semaphore vs spinlock on the same job |

Try **slow motion** first - it makes everything visible:
`./build/syncsafe -s race-unsafe -t 2 -d 100` prints the timeline where two threads are
inside the critical section together (`!! OVERLAP`) and the counter ends at 3 instead of 6.

Slow motion makes everything visible. For example `./build/syncsafe -s race-unsafe -t 2 -d 100` prints a timeline where two threads are inside the critical section at the same time (`!! OVERLAP`).

### Main ideas in short

* Race condition: `counter++` is three steps (read, add, write). If two threads read the same old value, one update is lost.
* Mutex: only one thread can hold it, so only one thread is inside the critical section.
* Semaphore: a counter. A binary semaphore works like a mutex. Two counting semaphores (`empty` and `full`) control the bounded buffer in Producer-Consumer.
* Deadlock: threads wait for each other forever (circular wait). Prevented by resource ordering or by allowing at most N-1 philosophers at the table.
* Watchdog: a thread that checks whether the program still makes progress. If nothing changes for a while, it reports who waits for whom and aborts or recovers.

### Example output

The numbers change from run to run, because thread timing is different every time. (Timestamps are left out here to keep the lines short.)

```
$ ./build/syncsafe -s race-unsafe -t 4 -i 100000
[INFO] 4 threads x 100000 increments each -> expected final counter = 400000
[SUMMARY] expected counter = 400000, actual counter = 100000
[SUMMARY] lost updates = 300000 (75.00%)  <-- RACE CONDITION: threads overwrote each other

$ ./build/syncsafe -s race-mutex -t 4 -i 100000
[RESULT] scenario=race-mutex status=CORRECT expected=400000 actual=400000 lost=0
```

### Command line

```bash
./build/syncsafe --list
./build/syncsafe -s race-unsafe -t 8 -i 100000          # 8 threads, 100000 increments each
./build/syncsafe -s race-unsafe -t 2 -d 100              # slow motion: 100 ms per step + timeline
./build/syncsafe -s prodcons -t 3 -b 4 -i 5 -d 200       # 3 producers/consumers, buffer 4, slow motion
./build/syncsafe -s phil-naive --animate                 # deadlock, animated
./build/syncsafe -s bank-recover                         # watchdog detects + recovers
./build/syncsafe -s all                                  # every scenario with defaults
```

| Option | Meaning |
|--------|---------|
| `-s, --scenario KEY` | scenario key (see `--list`) or `all` |
| `-t, --threads N` | threads / philosophers / readers / producers (= consumers) |
| `-i, --iterations N` | increments / meals / reads / items / transfers per thread |
| `-b, --buffer N` | bounded-buffer size (`prodcons`) |
| `-w, --writers N` | number of writers (`rw-*`) |
| `-d, --slow MS` | slow motion: `usleep` MS milliseconds per step, and log every event |
| `--trace` | log every event even without slow motion (use small numbers!) |
| `--animate` | terminal animation (philosophers) |
| `--log-file FILE` | also write the log to a file |
| `--no-color` | plain output |

## 5. Terminal animation (dining philosophers)

```bash
./build/syncsafe -s phil-naive --animate
./build/syncsafe -s phil-ordered --animate
```

With `--animate` the philosophers are drawn around a table and the picture is redrawn in the same place while the program runs. Each philosopher has a face for his state (thinking, hungry, one fork, eating, done). A fork that is taken shows who holds it, for example `f2:P1`. The middle of the table shows the meals eaten and a CIRCULAR WAIT warning when everybody holds one fork. Below the table a bar shows the progress and two lines show the last state changes.

This is what the naive version looks like when it is stuck in the deadlock:

```
SyncSafe | Dining Philosophers: NAIVE (deadlock expected)  t=1.5s
                           (>_<)
                         P0 1 FORK
                 f4:P4...............f0:P0
      (>_<)  ....   !! CIRCULAR WAIT !!   ....  (>_<)
    P4 1 FORK           meals 0/10            P1 1 FORK
           f3:P3.    forks in use 5/5     .f1:P1
                 ..........f2:P2..........
              (>_<)                     (>_<)
            P3 1 FORK                 P2 1 FORK
meals [..............................] 0/10
  [ 0.08s] P3 grabbed ONE fork, waits for the 2nd
  [ 0.08s] P4 grabbed ONE fork, waits for the 2nd
```

After about two seconds the watchdog finds the deadlock and all philosophers change to ABORT. With `phil-ordered` or `phil-limit` everybody finishes and the middle shows "all finished".

How it works: the animation runs in its own thread. It only reads the state of the philosophers and never takes a lock, so it does not change how the philosophers synchronize. All drawing goes through `log_frame()` in `src/logger.c`, so the watchdog messages scroll above the picture and the picture is drawn again below them.

The round table needs a terminal of at least 60 x 21 characters and at most 8 philosophers. Otherwise the program uses a simple one-line animation automatically.

## 6. Testing

* `make test` runs each scenario 20 times, because race bugs do not appear in every run. The buggy demos must show their bug (`race-unsafe` gives a wrong total, `phil-naive` and `bank-naive` deadlock). The fixed versions must be CORRECT in every run. The logs are saved in `test_logs/`.
* ThreadSanitizer (`make test-tsan`): the fixed scenarios must give zero warnings. `race-unsafe` must be reported, because that data race is created on purpose.
* Helgrind (`make helgrind`): the same idea with valgrind. It is about 100 times slower, so small numbers are used.

Notes:

* On a one-core virtual machine a thread is rarely interrupted between the read and the write of `counter++`. So the unsafe version calls `sched_yield()` now and then to force a thread switch (see the comment at the top of `src/race.c`). The safe versions never do this.
* The watchdog timeout is 500 ms + 6 x slow-ms, so a deadlock report takes about half a second.
* While worker threads run, all output goes through `src/logger.c`, so lines never mix. Only the menu prompts (when no worker thread exists) use `printf`.

## 7. Project structure

```
syncsafe/
  Makefile                 build, debug, tsan, test, helgrind targets
  README.md                this file
  LICENSE                  MIT license
  .gitignore               keeps build output and logs out of git
  .github/                 pull request + issue templates
  docs/TEST_CASES.md       15 documented test cases
  CONTRIBUTIONS.md         what each team member did
  docs/images/             screenshots used in this README
  scripts/run_tests.sh     runs every scenario N times and checks the result
  src/
    main.c                 menu + command-line options + scenario table
    common.h / common.c    config, timing, instrumented lock wrappers, statistics
    logger.h / logger.c    the ONE mutex-protected timestamped output function
    timeline.h / .c        critical-section ENTER/EXIT tracker (overlap detection)
    watchdog.h / .c        timeout-based deadlock detector (+ victim recovery)
    race.c                 scenario 1: race condition (unsafe / mutex / semaphore)
    prodcons.c             scenario 2: bounded-buffer Producer-Consumer
    philosophers.c         scenario 3: Dining Philosophers (naive / ordered / limit)
    readers_writers.c      scenario 4: Readers-Writers (reader priority / fair)
    bank.c                 scenario 5: bank-transfer deadlock + watchdog (original)
    bench.c                scenario 6: mutex vs semaphore vs spinlock
```

## 8. Known limitations

* The program is for Linux (POSIX threads and semaphores). We tested it on Ubuntu in VirtualBox.
* The race condition in `race-unsafe` does not appear in every run on a one-core machine, so the unsafe version calls `sched_yield()` to force thread switches.
* The Readers-Writers starvation demo and the spinlock benchmark depend on timing and on the number of CPU cores, so the numbers change from run to run.
* The round-table animation needs a terminal of at least 60 x 21 characters and at most 8 philosophers. Otherwise a one-line animation is used.
* The program is a lab simulation. It does not use real bank data or real files.

## 9. Documents

* [CONTRIBUTIONS.md](CONTRIBUTIONS.md): what each team member did.
* [docs/TEST_CASES.md](docs/TEST_CASES.md): the 15 documented test cases.
* [docs/images/](docs/images/): screenshots used in this README.
* `scripts/run_tests.sh`: runs every scenario many times and checks the results.
