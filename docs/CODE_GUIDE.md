# SyncSafe - Code Guide and Viva Preparation

The teacher's rule: *you may use AI, but you must be able to explain every part of the code, change it
live and predict its output.* This guide is for **all three team members**. Read it with the code open.

---

## 1. The six ideas you must be able to explain

| Idea | One-sentence answer | Where in the code |
|------|--------------------|-------------------|
| **Race condition** | The result depends on the timing of threads because they read-modify-write shared data without protection. | `race.c` (`RACE_UNSAFE`) |
| **Critical section** | The part of the code that touches shared data; only one thread may be inside at a time (mutual exclusion). | the three lines `read / sleep / write` in `race_worker` |
| **Mutex** | A lock with an *owner*: `pthread_mutex_lock` blocks until free, only the owner unlocks. | `pthread_mutex_t` everywhere |
| **Semaphore** | An integer with atomic `wait` (decrement, block at 0) and `post` (increment). Binary = 0/1 (like a lock), counting = number of free resources. | `sem_t` in `prodcons.c`, `readers_writers.c` |
| **Deadlock** | Threads wait for each other forever. Needs 4 conditions: mutual exclusion, hold-and-wait, no preemption, **circular wait**. | `philosophers.c`, `bank.c` |
| **Starvation** | A thread is ready but is never served because others keep going first. | `rw-reader-priority` |

## 2. File by file

### `common.h / common.c`
* `config_t` - all user parameters (0 = "use the default").
* `now_ns()` - `clock_gettime(CLOCK_MONOTONIC)`; `sleep_us()` - `usleep` in chunks (usleep is only valid below 1 s).
* `timed_mutex_lock / timed_sem_wait / timed_spin_lock` - **first `trylock`**; if that fails the operation is
  *blocked*: count it (`blocked++`) and measure how long the real blocking call takes (`wait_ns`).
  This is how we get the "number of blocked operations" and "waiting time" statistics.
* `lock_or_abort` - like a mutex lock, but loops on `pthread_mutex_timedlock` (20 ms) and looks at an
  abort flag, so the watchdog can free a thread that is stuck in a deadlock.
* `tstats_t` - every thread has its **own** stats struct, so no locking is needed; `main` adds them up after `pthread_join`.

### `logger.c`
* One `pthread_mutex_t g_lock`. `emit()` is the only function that prints while threads run.
* The timestamp is taken **inside** the lock, so the lines are always in time order.
* `log_event` prints only in trace/slow-motion mode; `log_info` always.

### `timeline.c`
* A bit mask `inside` says who is in the critical section. `cs_enter` sets the bit; if another bit was already
  set -> **OVERLAP** (mutual exclusion broken). `cs_exit` clears it. It has its own small mutex.

### `watchdog.c`
* Workers do `progress++` whenever they achieve something. The watchdog polls every 10 ms; if `progress` did not
  change for `timeout_ms` -> everybody is blocked -> deadlock suspected.
* `diagnose()` prints the state. For the bank it follows *thread waits for account -> account owned by thread*
  and finds the cycle `T0 -> T1 -> T0`.
* Recover mode: set the abort flag of **one victim**; it releases its lock (rollback), the other thread proceeds.
  Otherwise: abort all workers.

### `race.c`
* `volatile long counter` + explicit `seen = counter; counter = seen + 1;` = the real read/add/write steps.
* `pthread_barrier` makes all threads start at the same moment (more contention).
* Three modes: no lock / mutex / binary semaphore (`sem_init(&sem, 0, 1)`).

### `prodcons.c`
* `empty = N`, `full = 0`. Producer: `wait(empty)` -> `lock` -> insert -> `unlock` -> `post(full)`.
  Consumer: `wait(full)` -> `lock` -> remove -> `unlock` -> `post(empty)`.
* **Order matters:** if you take the mutex *before* `wait(empty)`, a producer can sleep on a full buffer while holding
  the mutex, so no consumer can ever enter -> deadlock.
* Checks: overflow = 0, underflow = 0, `seen[item] == 1` for every item, buffer empty at the end.

### `philosophers.c`
* `forks[i]` are mutexes. Philosopher *i* uses forks *i* (left) and *(i+1) % N* (right).
* naive = left then right -> circular wait. ordered = lower number first. limit = semaphore `room` = N-1.
* Everybody starts hungry at the same time (`pthread_barrier`) and waits `hold_us` after the first fork - this is
  the worst case, so the deadlock shows up almost every time.

### `readers_writers.c`
* "Light switch": the **first** reader does `wait(room_empty)`, the **last** one does `post(room_empty)`;
  `readcount` is protected by `rc_mutex`.
* Fair version adds `turnstile`: a waiting writer holds it, so new readers queue behind it.
* The writer updates `a` then `b`; a reader seeing `a != b` = *torn read* (must never happen).

### `bank.c`
* `transfer(from, to)`: lock first, `sleep` (work), lock second, move money, unlock both.
* Threads 2k and 2k+1 transfer in opposite directions between the same two accounts -> circular wait.
* `BANK_ORDERED` locks the smaller account number first. `BANK_RECOVER` lets the watchdog pick a victim.
* Invariant: total money before == after.

### `main.c`
* `SCENARIOS[]` table: key, title, defaults, function pointer. The menu, `--list` and `--scenario` all use it.

---

## 3. Likely questions (with short answers)

1. **Why is the total wrong without a lock?** `counter++` is three steps; two threads can read the same value, both add 1, both write the same result -> one increment is lost.
2. **Why does a mutex fix it?** It makes the three steps one indivisible critical section.
3. **Mutex vs binary semaphore?** A mutex has an owner (only the locker may unlock); a semaphore has no owner (any thread may `post`) and can also be a counter.
4. **Why two semaphores in Producer-Consumer?** `empty` blocks producers when the buffer is full, `full` blocks consumers when it is empty. One mutex alone cannot make a thread *wait for a condition*.
5. **What does the mutex protect there?** `in`, `out`, `count` and the array slots.
6. **What happens if we swap `wait(empty)` and `lock(mutex)`?** Possible deadlock (see above).
7. **Name the 4 deadlock conditions.** Mutual exclusion, hold and wait, no preemption, circular wait.
8. **Which one do you break for the philosophers?** Ordering breaks *circular wait*; the N-1 limit prevents the cycle from closing.
9. **Why is `phil-naive` not always deadlocked in real life?** Timing: if one philosopher finishes before the others pick up forks, the cycle never forms. We force the worst case with a barrier and a delay.
10. **How does your watchdog detect a deadlock?** No `progress` change for the timeout. It is a heuristic (a very slow system could cause a false alarm), so in recover mode we also check that a real cycle exists.
11. **How do you recover?** Choose a victim in the cycle, make it release its lock (rollback) and retry later.
12. **What is starvation? Show it.** `rw-reader-priority`: writers waited ~100% of the reader runtime. Fair version: ~5%.
13. **Why `trylock` first in `timed_mutex_lock`?** To know whether the operation had to block; only blocked operations are timed, so the measurement is cheap.
14. **Why `volatile` on the counter?** So the compiler cannot merge read/add/write into one instruction or keep the value in a register - we want to show the three steps.
15. **Why `sched_yield()` in the unsafe mode?** On a 1-core machine a thread is rarely preempted inside the 3-instruction window; the yield makes the race visible. On multi-core it is not needed.
16. **What does ThreadSanitizer report for `race-unsafe`?** A data race on `counter`. For the safe versions: nothing.
17. **Why is each thread's statistics struct private?** No sharing -> no locking -> no new race condition in our own measurement code.
18. **Why one logger mutex?** Lines from different threads never mix; the timestamp is taken under the lock so the order is exact.
19. **Spinlock vs mutex?** A spinlock busy-waits (wastes CPU, good only for very short sections on multi-core); a mutex sleeps in the kernel.

## 4. Live-change exercises (practise these!)

* Run `race-unsafe` with `-t 2 -i 5 -d 100` and **predict** the final counter before you look.
* In `prodcons`, set the buffer to 1 (`-b 1`): what is `max_fill`? Why do the producers block so often?
* In `philosophers.c`, change `first/second` so that the **last** philosopher takes the right fork first. Does the deadlock disappear? (Yes - it breaks the cycle. Why?)
* In `readers_writers.c`, remove `sem_post(&c->turnstile)` from the reader. What happens? (The turnstile token is never given back, so the very next reader blocks forever.)
* In `bank.c`, change `hold_us` to 0. Is the deadlock less likely? Why?
* In `race.c`, delete the `pthread_mutex_unlock`. What happens and why?
