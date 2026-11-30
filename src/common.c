/* common.c - clock, sleep, instrumented lock wrappers, statistics */
#include "common.h"
#include "logger.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

long long now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

/* usleep() is only guaranteed for < 1 second, so sleep in chunks. */
void sleep_us(long us)
{
    while (us > 0) {
        long chunk = us > 500000 ? 500000 : us;
        usleep((useconds_t)chunk);
        us -= chunk;
    }
}

const char *result_name(result_t r)
{
    switch (r) {
    case RES_CORRECT:   return "CORRECT";
    case RES_INCORRECT: return "INCORRECT";
    case RES_DEADLOCK:  return "DEADLOCK";
    default:            return "VIOLATION";
    }
}

void report_result(const char *scenario, result_t r, const char *fmt, ...)
{
    char details[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(details, sizeof details, fmt, ap);
    va_end(ap);
    log_info("RESULT", "scenario=%s status=%s %s", scenario, result_name(r), details);
}

/* ---- instrumented waiting: try first, count it as "blocked" if it fails ---- */

void timed_mutex_lock(pthread_mutex_t *m, tstats_t *s)
{
    if (pthread_mutex_trylock(m) == 0)
        return;
    s->blocked++;
    long long t0 = now_ns();
    pthread_mutex_lock(m);
    s->wait_ns += now_ns() - t0;
}

void timed_sem_wait(sem_t *sem, tstats_t *s)
{
    if (sem_trywait(sem) == 0)
        return;
    s->blocked++;
    long long t0 = now_ns();
    while (sem_wait(sem) == -1 && errno == EINTR)
        ;
    s->wait_ns += now_ns() - t0;
}

void timed_spin_lock(pthread_spinlock_t *l, tstats_t *s)
{
    if (pthread_spin_trylock(l) == 0)
        return;
    s->blocked++;
    long long t0 = now_ns();
    pthread_spin_lock(l);
    s->wait_ns += now_ns() - t0;
}

int lock_or_abort(pthread_mutex_t *m, tstats_t *s, atomic_int *abort_flag)
{
    /* An abort request always wins: even if we get the lock, hand it back. */
    if (atomic_load(abort_flag))
        return -1;
    if (pthread_mutex_trylock(m) == 0)
        return 0;
    s->blocked++;
    long long t0 = now_ns();
    for (;;) {
        /* wait at most 20 ms, then look at the abort flag again */
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += 20 * 1000000L;
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000L;
        }
        int got = (pthread_mutex_timedlock(m, &ts) == 0);
        if (atomic_load(abort_flag)) {
            if (got)
                pthread_mutex_unlock(m);
            s->wait_ns += now_ns() - t0;
            return -1;
        }
        if (got) {
            s->wait_ns += now_ns() - t0;
            return 0;
        }
    }
}

void stats_add(tstats_t *total, const tstats_t *part)
{
    total->ops     += part->ops;
    total->blocked += part->blocked;
    total->wait_ns += part->wait_ns;
}

void stats_report(const char *label, const tstats_t *t, double elapsed_s)
{
    double thr  = elapsed_s > 0 ? (double)t->ops / elapsed_s : 0;
    double pct  = t->ops ? 100.0 * (double)t->blocked / (double)t->ops : 0;
    double avg  = t->blocked ? ((double)t->wait_ns / 1e3) / (double)t->blocked : 0;

    log_info("STATS", "--- statistics: %s ---", label);
    log_info("STATS", "operations         : %ld", t->ops);
    log_info("STATS", "elapsed time       : %.2f ms", elapsed_s * 1e3);
    log_info("STATS", "throughput         : %.0f ops/s", thr);
    log_info("STATS", "blocked operations : %ld (%.1f%% of all operations)", t->blocked, pct);
    log_info("STATS", "total waiting time : %.3f ms (avg %.1f us per blocked op)",
             (double)t->wait_ns / 1e6, avg);
}
