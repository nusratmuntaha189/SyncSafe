/* readers_writers.c - Scenario 4: Readers-Writers.
 *
 * Many readers may read together; a writer needs the data for itself.
 * Both versions use the "light switch" idea: the FIRST reader locks the room
 * (room_empty) for all readers, the LAST reader unlocks it.
 *
 *   reader-priority : nothing else. As long as readers keep overlapping, the
 *                     room is never empty, so writers WAIT (writer starvation).
 *   fair            : adds a `turnstile` semaphore. A waiting writer holds the
 *                     turnstile, so NEW readers queue behind it; the readers
 *                     already inside finish, the writer goes in, then everybody
 *                     continues. Nobody starves.
 *
 * The writer updates two numbers (a, b) in two steps. A reader that ever sees
 * a != b has read half-written data -> counted as a torn read (must be 0). */
#include "scenarios.h"
#include "logger.h"

#include <stdio.h>
#include <string.h>

typedef enum { RW_READER_PRIORITY, RW_FAIR } rw_mode_t;

typedef struct rw_ctx rw_ctx_t;
typedef struct {
    rw_ctx_t *c;
    int       id;
    tstats_t  st;
    long long lat_total_ns, lat_max_ns;   /* time from "wants access" to "has access" */
    long      done;
    long long first_ns, finish_ns;        /* relative to t0 */
} rw_arg_t;

struct rw_ctx {
    rw_mode_t         mode;
    pthread_mutex_t   rc_mutex;           /* protects readcount */
    int               readcount;
    sem_t             room_empty;         /* 1 = nobody inside */
    sem_t             turnstile;          /* fair mode only    */
    int               data_a, data_b;     /* the shared data   */
    atomic_int        active_readers, active_writers;
    atomic_long       violations, torn_reads;
    int               nreaders, nwriters;
    long              reads_each, writes_each;
    long              read_us, write_us, gap_us, write_gap_us;
    pthread_barrier_t barrier;
    long long         t0;
};

static void note_latency(rw_arg_t *a, long long t_req)
{
    long long lat = now_ns() - t_req;
    a->lat_total_ns += lat;
    if (lat > a->lat_max_ns)
        a->lat_max_ns = lat;
}

static void *reader(void *p)
{
    rw_arg_t *a = p;
    rw_ctx_t *c = a->c;
    char tag[16];
    snprintf(tag, sizeof tag, "R%d", a->id);

    pthread_barrier_wait(&c->barrier);
    sleep_us(c->read_us / c->nreaders * a->id);          /* stagger: reads keep overlapping */

    for (long k = 0; k < c->reads_each; k++) {
        long long t_req = now_ns();
        if (c->mode == RW_FAIR) {
            timed_sem_wait(&c->turnstile, &a->st);       /* wait behind a waiting writer */
            sem_post(&c->turnstile);
        }
        timed_mutex_lock(&c->rc_mutex, &a->st);          /* light switch: lock */
        if (++c->readcount == 1)
            timed_sem_wait(&c->room_empty, &a->st);      /* first reader locks the room */
        pthread_mutex_unlock(&c->rc_mutex);
        note_latency(a, t_req);

        int inside = atomic_fetch_add(&c->active_readers, 1) + 1;
        if (atomic_load(&c->active_writers) > 0)
            atomic_fetch_add(&c->violations, 1);         /* reader together with a writer! */
        int x = c->data_a, y = c->data_b;
        if (x != y)
            atomic_fetch_add(&c->torn_reads, 1);
        log_event(tag, "READING   data=%d   (readers inside: %d)", x, inside);
        sleep_us(c->read_us);
        atomic_fetch_sub(&c->active_readers, 1);
        log_event(tag, "done reading");

        pthread_mutex_lock(&c->rc_mutex);                /* light switch: unlock */
        if (--c->readcount == 0)
            sem_post(&c->room_empty);                    /* last reader frees the room */
        pthread_mutex_unlock(&c->rc_mutex);

        a->st.ops++;
        a->done++;
        sleep_us(c->gap_us);
    }
    a->finish_ns = now_ns() - c->t0;
    return NULL;
}

static void *writer(void *p)
{
    rw_arg_t *a = p;
    rw_ctx_t *c = a->c;
    char tag[16];
    snprintf(tag, sizeof tag, "W%d", a->id);

    pthread_barrier_wait(&c->barrier);
    sleep_us(c->read_us * 2);                            /* let the readers get going first */

    for (long k = 0; k < c->writes_each; k++) {
        long long t_req = now_ns();
        log_event(tag, "wants to WRITE (needs the room empty)");
        if (c->mode == RW_FAIR)
            timed_sem_wait(&c->turnstile, &a->st);       /* closes the door for new readers */
        timed_sem_wait(&c->room_empty, &a->st);
        note_latency(a, t_req);
        if (a->first_ns == 0)
            a->first_ns = now_ns() - c->t0;

        int w = atomic_fetch_add(&c->active_writers, 1) + 1;
        if (atomic_load(&c->active_readers) > 0 || w > 1)
            atomic_fetch_add(&c->violations, 1);         /* writer not alone! */
        int v = c->data_a + 1;
        c->data_a = v;                                   /* step 1 of the update */
        log_event(tag, "WRITING   data=%d  (exclusive access)", v);
        sleep_us(c->write_us);
        c->data_b = v;                                   /* step 2 of the update */
        atomic_fetch_sub(&c->active_writers, 1);

        if (c->mode == RW_FAIR)
            sem_post(&c->turnstile);
        sem_post(&c->room_empty);
        log_event(tag, "done writing");
        a->st.ops++;
        a->done++;
        sleep_us(c->write_gap_us);
    }
    a->finish_ns = now_ns() - c->t0;
    return NULL;
}

static result_t run_rw(const config_t *cfg, rw_mode_t mode, const char *key)
{
    static const char *mode_text[] = {
        "READER PRIORITY (writers can starve)",
        "FAIR with a turnstile (no starvation)"
    };
    static rw_ctx_t c;
    memset(&c, 0, sizeof c);
    c.mode        = mode;
    c.nreaders    = cfg->threads;
    c.nwriters    = cfg->writers;
    c.reads_each  = cfg->iterations;
    c.writes_each = cfg->iterations >= 10 ? 3 : 2;
    long unit     = cfg->slow_ms ? cfg->slow_ms * 1000L : 5000L;
    c.read_us     = unit;
    c.write_us    = unit;
    c.gap_us      = 0;                        /* no pause between reads: readers always overlap,
                                               * even when the machine is busy (a pause would
                                               * let the room become empty by luck) */
    c.write_gap_us = unit * 3;
    pthread_mutex_init(&c.rc_mutex, NULL);
    sem_init(&c.room_empty, 0, 1);
    sem_init(&c.turnstile, 0, 1);
    pthread_barrier_init(&c.barrier, NULL, (unsigned)(c.nreaders + c.nwriters));

    log_info("INFO", "Readers-Writers: %d readers (%ld reads each), %d writers (%ld writes each)",
             c.nreaders, c.reads_each, c.nwriters, c.writes_each);
    log_info("INFO", "strategy: %s", mode_text[mode]);

    pthread_t tid[2 * MAX_WORKERS];
    static rw_arg_t args[2 * MAX_WORKERS];
    memset(args, 0, sizeof args);
    int total = c.nreaders + c.nwriters;
    c.t0 = now_ns();
    for (int i = 0; i < total; i++) {
        args[i].c  = &c;
        args[i].id = (i < c.nreaders) ? i : i - c.nreaders;
        pthread_create(&tid[i], NULL, (i < c.nreaders) ? reader : writer, &args[i]);
    }
    for (int i = 0; i < total; i++)
        pthread_join(tid[i], NULL);
    double elapsed = (double)(now_ns() - c.t0) / 1e9;

    tstats_t rst = {0, 0, 0}, wst = {0, 0, 0};
    long long rlat = 0, rmax = 0, wlat = 0, wmax = 0, readers_done = 0, first_write = 0;
    long rops = 0, wops = 0;
    for (int i = 0; i < total; i++) {
        rw_arg_t *a = &args[i];
        if (i < c.nreaders) {
            stats_add(&rst, &a->st);
            rlat += a->lat_total_ns; rops += a->done;
            if (a->lat_max_ns > rmax) rmax = a->lat_max_ns;
            if (a->finish_ns > readers_done) readers_done = a->finish_ns;
        } else {
            stats_add(&wst, &a->st);
            wlat += a->lat_total_ns; wops += a->done;
            if (a->lat_max_ns > wmax) wmax = a->lat_max_ns;
            if (a->first_ns && (first_write == 0 || a->first_ns < first_write)) first_write = a->first_ns;
        }
    }
    double pct = readers_done ? 100.0 * (double)first_write / (double)readers_done : 0;
    int starved = pct >= 80.0;

    log_info("SUMMARY", "reads done: %ld, writes done: %ld", rops, wops);
    log_info("SUMMARY", "reader wait for access : avg %.2f ms, max %.2f ms",
             rops ? (double)rlat / (double)rops / 1e6 : 0, (double)rmax / 1e6);
    log_info("SUMMARY", "writer wait for access : avg %.2f ms, max %.2f ms",
             wops ? (double)wlat / (double)wops / 1e6 : 0, (double)wmax / 1e6);
    log_info("SUMMARY", "first write started at %.1f ms; readers were busy until %.1f ms (%.0f%%)",
             (double)first_write / 1e6, (double)readers_done / 1e6, pct);
    if (starved)
        log_info("SUMMARY", "WRITER STARVATION: writers only got in when the readers were (almost) finished");
    else
        log_info("SUMMARY", "writers got in early - no starvation");
    log_info("SUMMARY", "violations (reader+writer together): %ld, torn reads: %ld (both must be 0)",
             (long)atomic_load(&c.violations), (long)atomic_load(&c.torn_reads));
    stats_report("readers", &rst, elapsed);
    stats_report("writers", &wst, elapsed);

    result_t r = (atomic_load(&c.violations) == 0 && atomic_load(&c.torn_reads) == 0)
                     ? RES_CORRECT : RES_VIOLATION;
    report_result(key, r, "reads=%ld writes=%ld first_write_ms=%.1f readers_done_ms=%.1f "
                          "writer_max_wait_ms=%.1f starvation=%s",
                  rops, wops, (double)first_write / 1e6, (double)readers_done / 1e6,
                  (double)wmax / 1e6, starved ? "yes" : "no");

    pthread_barrier_destroy(&c.barrier);
    sem_destroy(&c.turnstile);
    sem_destroy(&c.room_empty);
    pthread_mutex_destroy(&c.rc_mutex);
    return r;
}

result_t run_rw_reader_priority(const config_t *cfg) { return run_rw(cfg, RW_READER_PRIORITY, "rw-reader-priority"); }
result_t run_rw_fair(const config_t *cfg)            { return run_rw(cfg, RW_FAIR, "rw-fair"); }
