/* prodcons.c - Scenario 2: bounded-buffer Producer-Consumer.
 *
 *   empty : counting semaphore, starts at BUFFER_SIZE  (free slots)
 *   full  : counting semaphore, starts at 0            (filled slots)
 *   mutex : protects the buffer indices (in, out, count)
 *
 *   producer: wait(empty); lock; insert; unlock; post(full)
 *   consumer: wait(full);  lock; remove; unlock; post(empty)
 *
 * The program CHECKS that the buffer never overflows or underflows and that
 * every produced item is consumed exactly once. */
#include "scenarios.h"
#include "logger.h"
#include "timeline.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int           size, in, out, count, max_count;     /* guarded by mutex */
    int          *buf;
    unsigned char *seen;                               /* seen[item] = times consumed */
    long          overflow, underflow;                 /* must stay 0      */
    sem_t         empty, full;
    pthread_mutex_t mutex;
    cs_tracker_t  cs;
    pthread_barrier_t barrier;
    long          per_thread;
    int           n;                                   /* producers == consumers */
    int           trace;
    long          prod_delay_us, cons_delay_us;
} pc_ctx_t;

typedef struct {
    pc_ctx_t *c;
    int       id;
    int       is_producer;
    tstats_t  st;
} pc_arg_t;

/* draw the buffer as  [###..]  (# = filled slot) */
static void picture(const pc_ctx_t *c, char *out, size_t cap)
{
    size_t off = 0;
    out[off++] = '[';
    for (int i = 0; i < c->size && off + 3 < cap; i++) {
        int filled = ((i - c->out + c->size) % c->size) < c->count;
        out[off++] = filled ? '#' : '.';
    }
    out[off++] = ']';
    out[off] = '\0';
}

static void *producer(void *p)
{
    pc_arg_t *a = p;
    pc_ctx_t *c = a->c;
    char tag[16], pic[128];
    snprintf(tag, sizeof tag, "P%d", a->id);
    pthread_barrier_wait(&c->barrier);

    for (long i = 0; i < c->per_thread; i++) {
        int item = (int)(a->id * c->per_thread + i);      /* unique item id */
        if (c->prod_delay_us)
            sleep_us(c->prod_delay_us);                   /* "producing" takes time */

        if (c->trace) {
            int v;
            sem_getvalue(&c->empty, &v);
            if (v <= 0)
                log_event(tag, "buffer is FULL -> blocks on semaphore 'empty'");
        }
        timed_sem_wait(&c->empty, &a->st);                /* wait for a free slot */
        timed_mutex_lock(&c->mutex, &a->st);
        if (c->trace)
            cs_enter(&c->cs, a->id, tag);

        if (c->count >= c->size) {
            c->overflow++;                                /* would be a bug */
        } else {
            c->buf[c->in] = item;
            c->in = (c->in + 1) % c->size;
            c->count++;
            if (c->count > c->max_count)
                c->max_count = c->count;
        }
        if (c->trace) {
            picture(c, pic, sizeof pic);
            log_event(tag, "produced item %-5d buffer %s %d/%d", item, pic, c->count, c->size);
            cs_exit(&c->cs, a->id, tag);
        }
        pthread_mutex_unlock(&c->mutex);
        sem_post(&c->full);                               /* one more filled slot */
        a->st.ops++;
    }
    return NULL;
}

static void *consumer(void *p)
{
    pc_arg_t *a = p;
    pc_ctx_t *c = a->c;
    int slot = c->n + a->id;                              /* consumers use the upper slots */
    char tag[16], pic[128];
    snprintf(tag, sizeof tag, "C%d", a->id);
    pthread_barrier_wait(&c->barrier);

    for (long i = 0; i < c->per_thread; i++) {
        if (c->trace) {
            int v;
            sem_getvalue(&c->full, &v);
            if (v <= 0)
                log_event(tag, "buffer is EMPTY -> blocks on semaphore 'full'");
        }
        timed_sem_wait(&c->full, &a->st);                 /* wait for an item */
        timed_mutex_lock(&c->mutex, &a->st);
        if (c->trace)
            cs_enter(&c->cs, slot, tag);

        int item = -1;
        if (c->count <= 0) {
            c->underflow++;                               /* would be a bug */
        } else {
            item = c->buf[c->out];
            c->out = (c->out + 1) % c->size;
            c->count--;
            if (c->seen[item] < 255)
                c->seen[item]++;
        }
        if (c->trace) {
            picture(c, pic, sizeof pic);
            log_event(tag, "consumed item %-5d buffer %s %d/%d", item, pic, c->count, c->size);
            cs_exit(&c->cs, slot, tag);
        }
        pthread_mutex_unlock(&c->mutex);
        sem_post(&c->empty);                              /* one more free slot */
        a->st.ops++;

        if (c->cons_delay_us)
            sleep_us(c->cons_delay_us);                   /* "consuming" takes time */
    }
    return NULL;
}

result_t run_prodcons(const config_t *cfg)
{
    int  n     = cfg->threads;
    long per   = cfg->iterations;
    long total = (long)n * per;

    pc_ctx_t c;
    memset(&c, 0, sizeof c);
    c.size       = cfg->buffer;
    c.n          = n;
    c.per_thread = per;
    c.trace      = log_trace_enabled();
    c.buf        = calloc((size_t)c.size, sizeof(int));
    c.seen       = calloc((size_t)total, 1);
    if (!c.buf || !c.seen) {
        log_info("ERROR", "out of memory (buffer=%d, items=%ld)", c.size, total);
        free(c.buf);
        free(c.seen);
        return RES_VIOLATION;
    }
    if (cfg->slow_ms > 0) {                               /* producers faster than consumers */
        c.prod_delay_us = cfg->slow_ms * 500L;
        c.cons_delay_us = cfg->slow_ms * 1500L;
    }
    sem_init(&c.empty, 0, (unsigned)c.size);              /* all slots free   */
    sem_init(&c.full, 0, 0);                              /* no item yet      */
    pthread_mutex_init(&c.mutex, NULL);
    pthread_barrier_init(&c.barrier, NULL, (unsigned)(2 * n + 1));
    cs_init(&c.cs, "buffer");

    log_info("INFO", "Producer-Consumer: %d producers, %d consumers, buffer size %d, %ld items each",
             n, n, c.size, per);
    log_info("INFO", "semaphores: empty=%d (free slots), full=0 (filled slots) + one mutex", c.size);

    pthread_t tid[2 * MAX_WORKERS];
    pc_arg_t  args[2 * MAX_WORKERS];
    for (int i = 0; i < 2 * n; i++) {
        memset(&args[i], 0, sizeof args[i]);
        args[i].c = &c;
        args[i].is_producer = (i < n);
        args[i].id = (i < n) ? i : i - n;
        pthread_create(&tid[i], NULL, args[i].is_producer ? producer : consumer, &args[i]);
    }
    pthread_barrier_wait(&c.barrier);
    long long t0 = now_ns();
    for (int i = 0; i < 2 * n; i++)
        pthread_join(tid[i], NULL);
    double elapsed = (double)(now_ns() - t0) / 1e9;

    long missing = 0, dups = 0;
    for (long i = 0; i < total; i++) {
        if (c.seen[i] == 0)
            missing++;
        else if (c.seen[i] > 1)
            dups++;
    }
    tstats_t st = {0, 0, 0};
    for (int i = 0; i < 2 * n; i++)
        stats_add(&st, &args[i].st);

    log_info("SUMMARY", "items produced/consumed : %ld", total);
    log_info("SUMMARY", "buffer overflows        : %ld (must be 0)", c.overflow);
    log_info("SUMMARY", "buffer underflows       : %ld (must be 0)", c.underflow);
    log_info("SUMMARY", "items lost / duplicated : %ld / %ld (must be 0 / 0)", missing, dups);
    log_info("SUMMARY", "max buffer occupancy    : %d of %d, left in buffer at end: %d",
             c.max_count, c.size, c.count);
    stats_report("producer-consumer (all threads)", &st, elapsed);

    result_t r = (c.overflow == 0 && c.underflow == 0 && missing == 0 && dups == 0 && c.count == 0)
                     ? RES_CORRECT : RES_VIOLATION;
    report_result("prodcons", r, "items=%ld overflow=%ld underflow=%ld lost=%ld dup=%ld max_fill=%d/%d",
                  total, c.overflow, c.underflow, missing, dups, c.max_count, c.size);

    cs_destroy(&c.cs);
    pthread_barrier_destroy(&c.barrier);
    pthread_mutex_destroy(&c.mutex);
    sem_destroy(&c.empty);
    sem_destroy(&c.full);
    free(c.buf);
    free(c.seen);
    return r;
}
