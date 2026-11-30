/* bench.c - Optional feature: mutex vs semaphore vs spinlock.
 * Same job for all three: N threads increment a shared counter `iterations`
 * times, each increment protected by the primitive under test. */
#include "scenarios.h"
#include "logger.h"

#include <stdio.h>
#include <string.h>

typedef enum { B_MUTEX, B_SEM, B_SPIN } bench_kind_t;
static const char *kind_name[] = { "mutex", "semaphore", "spinlock" };

typedef struct {
    bench_kind_t      kind;
    pthread_mutex_t   mutex;
    sem_t             sem;
    pthread_spinlock_t spin;
    pthread_barrier_t barrier;
    long              counter;                 /* protected by the primitive */
    long              iters;
} bench_ctx_t;

typedef struct { bench_ctx_t *c; tstats_t st; } bench_arg_t;

static void *bench_worker(void *p)
{
    bench_arg_t *a = p;
    bench_ctx_t *c = a->c;
    pthread_barrier_wait(&c->barrier);
    for (long i = 0; i < c->iters; i++) {
        switch (c->kind) {
        case B_MUTEX: timed_mutex_lock(&c->mutex, &a->st); break;
        case B_SEM:   timed_sem_wait(&c->sem, &a->st);     break;
        case B_SPIN:  timed_spin_lock(&c->spin, &a->st);   break;
        }
        c->counter++;                                       /* the critical section */
        switch (c->kind) {
        case B_MUTEX: pthread_mutex_unlock(&c->mutex); break;
        case B_SEM:   sem_post(&c->sem);               break;
        case B_SPIN:  pthread_spin_unlock(&c->spin);   break;
        }
        a->st.ops++;
    }
    return NULL;
}

result_t run_bench(const config_t *cfg)
{
    int  n     = cfg->threads;
    long iters = cfg->iterations;
    int  ok    = 1;

    log_info("INFO", "Benchmark: %d threads x %ld protected increments, three primitives", n, iters);
    log_info("BENCH", "%-10s %10s %12s %10s %14s %8s", "primitive", "time(ms)", "Mops/s",
             "blocked%", "avg wait(us)", "correct");

    for (int k = 0; k < 3; k++) {
        bench_ctx_t c;
        memset(&c, 0, sizeof c);
        c.kind  = (bench_kind_t)k;
        c.iters = iters;
        pthread_mutex_init(&c.mutex, NULL);
        sem_init(&c.sem, 0, 1);
        pthread_spin_init(&c.spin, PTHREAD_PROCESS_PRIVATE);
        pthread_barrier_init(&c.barrier, NULL, (unsigned)n + 1);

        pthread_t   tid[MAX_WORKERS];
        bench_arg_t args[MAX_WORKERS];
        for (int i = 0; i < n; i++) {
            memset(&args[i], 0, sizeof args[i]);
            args[i].c = &c;
            pthread_create(&tid[i], NULL, bench_worker, &args[i]);
        }
        pthread_barrier_wait(&c.barrier);
        long long t0 = now_ns();
        for (int i = 0; i < n; i++)
            pthread_join(tid[i], NULL);
        double sec = (double)(now_ns() - t0) / 1e9;

        tstats_t tot = {0, 0, 0};
        for (int i = 0; i < n; i++)
            stats_add(&tot, &args[i].st);
        int correct = (c.counter == (long)n * iters);
        ok &= correct;

        log_info("BENCH", "%-10s %10.2f %12.2f %9.2f%% %14.2f %8s", kind_name[k], sec * 1e3,
                 (double)tot.ops / sec / 1e6,
                 tot.ops ? 100.0 * (double)tot.blocked / (double)tot.ops : 0.0,
                 tot.blocked ? ((double)tot.wait_ns / 1e3) / (double)tot.blocked : 0.0,
                 correct ? "yes" : "NO");

        pthread_barrier_destroy(&c.barrier);
        pthread_spin_destroy(&c.spin);
        sem_destroy(&c.sem);
        pthread_mutex_destroy(&c.mutex);
    }
    log_info("NOTE", "mutex/semaphore sleep in the kernel while waiting; the spinlock burns CPU instead.");
    log_info("NOTE", "With few cores or long critical sections the spinlock usually loses.");

    result_t r = ok ? RES_CORRECT : RES_VIOLATION;
    report_result("bench", r, "threads=%d iterations=%ld", n, iters);
    return r;
}
