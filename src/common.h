/* common.h - types and helpers shared by every SyncSafe scenario */
#ifndef COMMON_H
#define COMMON_H

#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>

#define MAX_WORKERS 32               /* upper limit for --threads            */
#define MAX_SLOTS   (2 * MAX_WORKERS) /* producers + consumers need 2 slots  */

/* All parameters the user can choose (menu or command line).
 * A value of 0 means "use the scenario's default". */
typedef struct {
    int  threads;      /* threads / philosophers / readers / ...             */
    long iterations;   /* iterations / meals / reads / transfers per thread  */
    int  buffer;       /* bounded-buffer size                                */
    int  writers;      /* readers-writers: number of writer threads          */
    int  slow_ms;      /* slow-motion delay (usleep) per step, 0 = off       */
    int  trace;        /* log every single event                             */
    int  animate;      /* terminal animation (dining philosophers)           */
} config_t;

/* Outcome of one scenario run (printed as "status=..." in the RESULT line). */
typedef enum {
    RES_CORRECT = 0,   /* finished and every check passed                    */
    RES_INCORRECT,     /* wrong final answer (e.g. lost updates)             */
    RES_DEADLOCK,      /* watchdog had to abort the run                      */
    RES_VIOLATION      /* a safety property was broken (bug in the solution) */
} result_t;

const char *result_name(result_t r);
void report_result(const char *scenario, result_t r, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

/* Per-thread statistics. Each thread owns one, so no locking is needed;
 * the main thread adds them up after pthread_join(). */
typedef struct {
    long      ops;        /* completed operations                           */
    long      blocked;    /* operations that had to wait (lock was busy)    */
    long long wait_ns;    /* total time spent waiting                       */
} tstats_t;

long long now_ns(void);          /* monotonic clock in nanoseconds          */
void      sleep_us(long us);     /* usleep() that also accepts > 1 second   */

/* Lock / wait wrappers that count "blocked operations" and waiting time. */
void timed_mutex_lock(pthread_mutex_t *m, tstats_t *s);
void timed_sem_wait(sem_t *sem, tstats_t *s);
void timed_spin_lock(pthread_spinlock_t *l, tstats_t *s);

/* Like timed_mutex_lock, but gives up (returns -1) when *abort_flag becomes
 * non-zero. Used by the deadlock scenarios so the watchdog can free them. */
int  lock_or_abort(pthread_mutex_t *m, tstats_t *s, atomic_int *abort_flag);

void stats_add(tstats_t *total, const tstats_t *part);
void stats_report(const char *label, const tstats_t *t, double elapsed_s);

#endif
