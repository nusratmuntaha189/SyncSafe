/* race.c - Scenario 1: race condition demo.
 *
 * N threads each do   counter = counter + 1   `iterations` times.
 *   unsafe : no protection              -> lost updates, wrong total
 *   mutex  : pthread_mutex_t around it  -> exact total
 *   sem    : binary semaphore around it -> exact total
 *
 * The increment is deliberately written as three steps (read, add, write) on
 * a volatile variable, so the compiler cannot merge them into one instruction.
 * That is what a real "counter++" is at machine level.
 *
 * NOTE: on a multi-core CPU the race shows up by itself. On a 1-core virtual
 * machine a thread is almost never interrupted between the read and the write,
 * so the unsafe version calls sched_yield() now and then (about every 64th iteration) to make the
 * thread switch (and the lost updates) happen there too. The safe versions
 * never need it. */
#include "scenarios.h"
#include "logger.h"
#include "timeline.h"

#include <sched.h>
#include <stdio.h>
#include <string.h>

typedef enum { RACE_UNSAFE, RACE_MUTEX, RACE_SEM } race_mode_t;

typedef struct {
    race_mode_t       mode;
    volatile long     counter;          /* the shared resource              */
    pthread_mutex_t   mutex;
    sem_t             sem;              /* binary semaphore (initial value 1) */
    pthread_barrier_t barrier;          /* all threads start together       */
    cs_tracker_t      cs;
    long              iters;
    int               trace;
    long              slow_us;
} race_ctx_t;

typedef struct {
    race_ctx_t *c;
    int         id;
    tstats_t    st;
} race_arg_t;

static void *race_worker(void *p)
{
    race_arg_t *a = p;
    race_ctx_t *c = a->c;
    char tag[16];
    snprintf(tag, sizeof tag, "T%d", a->id);

    unsigned rnd = 12345u + (unsigned)a->id * 7919u;      /* tiny private random generator */
    pthread_barrier_wait(&c->barrier);

    for (long i = 0; i < c->iters; i++) {
        /* ---- entry section ---- */
        if (c->mode == RACE_MUTEX)
            timed_mutex_lock(&c->mutex, &a->st);
        else if (c->mode == RACE_SEM)
            timed_sem_wait(&c->sem, &a->st);

        /* ---- critical section ---- */
        if (c->trace)
            cs_enter(&c->cs, a->id, tag);
        long seen = c->counter;                           /* 1. read  */
        log_event(tag, "read  counter = %ld", seen);
        if (c->slow_us)
            sleep_us(c->slow_us);                         /* slow motion: others can sneak in */
        else if (c->mode == RACE_UNSAFE) {
            rnd = rnd * 1103515245u + 12345u;
            if (((rnd >> 16) & 63) == 0)
                sched_yield();                            /* widen the race window (see note above) */
        }
        c->counter = seen + 1;                            /* 2+3. add and write */
        log_event(tag, "wrote counter = %ld", seen + 1);
        if (c->trace)
            cs_exit(&c->cs, a->id, tag);

        /* ---- exit section ---- */
        if (c->mode == RACE_MUTEX)
            pthread_mutex_unlock(&c->mutex);
        else if (c->mode == RACE_SEM)
            sem_post(&c->sem);
        a->st.ops++;
    }
    return NULL;
}

static result_t run_race(const config_t *cfg, race_mode_t mode, const char *key)
{
    static const char *mode_text[] = {
        "NO protection (race condition expected)",
        "protected by a MUTEX",
        "protected by a BINARY SEMAPHORE"
    };
    int  n     = cfg->threads;
    long iters = cfg->iterations;

    race_ctx_t c;
    memset(&c, 0, sizeof c);
    c.mode    = mode;
    c.iters   = iters;
    c.trace   = log_trace_enabled();
    c.slow_us = cfg->slow_ms * 1000L;
    pthread_mutex_init(&c.mutex, NULL);
    sem_init(&c.sem, 0, 1);
    pthread_barrier_init(&c.barrier, NULL, (unsigned)n + 1);   /* +1 = main thread */
    cs_init(&c.cs, "counter");

    log_info("INFO", "Race condition demo: %s", mode_text[mode]);
    log_info("INFO", "%d threads x %ld increments each -> expected final counter = %ld",
             n, iters, (long)n * iters);

    pthread_t  tid[MAX_WORKERS];
    race_arg_t args[MAX_WORKERS];
    for (int i = 0; i < n; i++) {
        memset(&args[i], 0, sizeof args[i]);
        args[i].c  = &c;
        args[i].id = i;
        pthread_create(&tid[i], NULL, race_worker, &args[i]);
    }

    pthread_barrier_wait(&c.barrier);                 /* release everybody */
    long long t0 = now_ns();
    for (int i = 0; i < n; i++)
        pthread_join(tid[i], NULL);
    double elapsed = (double)(now_ns() - t0) / 1e9;

    tstats_t total = {0, 0, 0};
    for (int i = 0; i < n; i++)
        stats_add(&total, &args[i].st);

    long expected = (long)n * iters;
    long actual   = c.counter;
    long lost     = expected - actual;

    log_info("SUMMARY", "expected counter = %ld, actual counter = %ld", expected, actual);
    if (lost != 0)
        log_info("SUMMARY", "lost updates = %ld (%.2f%%)  <-- RACE CONDITION: threads overwrote each other",
                 lost, 100.0 * (double)lost / (double)expected);
    else if (mode == RACE_UNSAFE)
        log_info("SUMMARY", "no update was lost this time - the race is non-deterministic. "
                            "Try more threads / iterations or slow-motion mode.");
    else
        log_info("SUMMARY", "exact total: mutual exclusion works, no update was lost");
    if (c.trace)
        log_info("SUMMARY", "critical-section entries = %ld, overlapping entries = %ld",
                 c.cs.entries, c.cs.violations);
    stats_report(mode_text[mode], &total, elapsed);

    result_t r;
    if (mode == RACE_UNSAFE)
        r = lost ? RES_INCORRECT : RES_CORRECT;
    else
        r = lost ? RES_VIOLATION : RES_CORRECT;
    report_result(key, r, "expected=%ld actual=%ld lost=%ld", expected, actual, lost);

    cs_destroy(&c.cs);
    pthread_barrier_destroy(&c.barrier);
    sem_destroy(&c.sem);
    pthread_mutex_destroy(&c.mutex);
    return r;
}

result_t run_race_unsafe(const config_t *cfg) { return run_race(cfg, RACE_UNSAFE, "race-unsafe"); }
result_t run_race_mutex(const config_t *cfg)  { return run_race(cfg, RACE_MUTEX,  "race-mutex"); }
result_t run_race_sem(const config_t *cfg)    { return run_race(cfg, RACE_SEM,    "race-sem"); }
