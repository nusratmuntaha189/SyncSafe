/* bank.c - Scenario 5 (our ORIGINAL feature): bank-transfer deadlock + watchdog.
 *
 * Accounts are protected by one mutex each. Thread 2k moves money a -> b and
 * thread 2k+1 moves money b -> a (accounts 2k and 2k+1):
 *
 *      T0: lock(A) ... lock(B)          T1: lock(B) ... lock(A)
 *
 * T0 holds A and waits for B while T1 holds B and waits for A -> DEADLOCK.
 *
 *   naive   : lock "from" first, then "to". Watchdog detects the deadlock by
 *             timeout, prints the circular wait, aborts the run.
 *   ordered : always lock the lower account number first -> no deadlock.
 *   recover : naive locking, but the watchdog picks a VICTIM thread from the
 *             cycle, makes it release its lock (roll back) and retry later,
 *             so the other thread can finish. The run completes.
 *
 * Invariant checked at the end: total money in the bank never changes. */
#include "scenarios.h"
#include "logger.h"
#include "watchdog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { BANK_NAIVE, BANK_ORDERED, BANK_RECOVER } bank_mode_t;
#define INITIAL_BALANCE 1000L

typedef struct bank_ctx bank_ctx_t;
typedef struct {
    bank_ctx_t *c;
    int         id;
    tstats_t    st;
    long        done, rolled_back;
} bank_arg_t;

struct bank_ctx {
    bank_mode_t       mode;
    int               naccts, nthreads;
    long              transfers_each;
    pthread_mutex_t   lock[MAX_WORKERS];
    long              balance[MAX_WORKERS];        /* guarded by lock[i] */
    atomic_int        owner[MAX_WORKERS];          /* thread holding lock[i], -1 = free */
    atomic_int        waiting_for[MAX_WORKERS];    /* account a thread waits for, -1 = none */
    atomic_int        abort_flag[MAX_WORKERS];
    atomic_long       progress;
    pthread_barrier_t barrier;
    long              hold_us;
    bank_arg_t        args[MAX_WORKERS];
};

/* Move `amount` from -> to. Returns 0 on success, -1 if aborted by the watchdog. */
static int transfer(bank_arg_t *a, int from, int to, long amount, const char *tag)
{
    bank_ctx_t *c = a->c;
    int first = from, second = to;
    if (c->mode == BANK_ORDERED && from > to) {        /* lock ordering by account number */
        first = to;
        second = from;
    }

    atomic_store(&c->waiting_for[a->id], first);
    if (lock_or_abort(&c->lock[first], &a->st, &c->abort_flag[a->id]) != 0) {
        atomic_store(&c->waiting_for[a->id], -1);
        return -1;
    }
    atomic_store(&c->waiting_for[a->id], -1);
    atomic_store(&c->owner[first], a->id);
    atomic_fetch_add(&c->progress, 1);
    log_event(tag, "locked account %d (transfer %d -> %d, amount %ld)", first, from, to, amount);

    sleep_us(c->hold_us);                              /* work done while holding the 1st lock */

    atomic_store(&c->waiting_for[a->id], second);
    log_event(tag, "wants account %d", second);
    if (lock_or_abort(&c->lock[second], &a->st, &c->abort_flag[a->id]) != 0) {
        atomic_store(&c->waiting_for[a->id], -1);
        atomic_store(&c->owner[first], -1);
        pthread_mutex_unlock(&c->lock[first]);         /* roll back: nothing was changed yet */
        return -1;
    }
    atomic_store(&c->waiting_for[a->id], -1);
    atomic_store(&c->owner[second], a->id);
    atomic_fetch_add(&c->progress, 1);

    c->balance[from] -= amount;                        /* both locks held: safe */
    c->balance[to]   += amount;
    log_event(tag, "transferred %ld from account %d to account %d", amount, from, to);

    atomic_store(&c->owner[second], -1);
    pthread_mutex_unlock(&c->lock[second]);
    atomic_store(&c->owner[first], -1);
    pthread_mutex_unlock(&c->lock[first]);
    atomic_fetch_add(&c->progress, 1);
    return 0;
}

static void *bank_thread(void *p)
{
    bank_arg_t *a = p;
    bank_ctx_t *c = a->c;
    char tag[16];
    snprintf(tag, sizeof tag, "T%d", a->id);
    unsigned seed = (unsigned)a->id * 7919u + 17u;

    int pair = a->id / 2;
    int acc_a = (2 * pair) % c->naccts, acc_b = (2 * pair + 1) % c->naccts;
    int from = (a->id % 2 == 0) ? acc_a : acc_b;
    int to   = (a->id % 2 == 0) ? acc_b : acc_a;

    pthread_barrier_wait(&c->barrier);
    long i = 0;
    while (i < c->transfers_each) {
        long amount = 1 + (long)(rand_r(&seed) % 50);
        if (transfer(a, from, to, amount, tag) == 0) {
            i++;
            a->done++;
            a->st.ops++;
            continue;
        }
        if (c->mode != BANK_RECOVER)
            break;                                     /* run was aborted: give up */
        /* we were chosen as the deadlock victim: back off and retry the transfer */
        atomic_store(&c->abort_flag[a->id], 0);
        a->rolled_back++;
        log_event(tag, "chosen as deadlock victim: transfer rolled back, retrying later");
        sleep_us(2000 + (long)(rand_r(&seed) % 4000));
    }
    return NULL;
}

/* called by the watchdog: print every thread's situation and find the cycle */
static int bank_diagnose(void *ctx)
{
    bank_ctx_t *c = ctx;
    for (int t = 0; t < c->nthreads; t++) {
        char holds[128] = "";
        size_t off = 0;
        for (int k = 0; k < c->naccts; k++)
            if (atomic_load(&c->owner[k]) == t)
                off += (size_t)snprintf(holds + off, sizeof holds - off, "%s%d", off ? "," : "", k);
        int w = atomic_load(&c->waiting_for[t]);
        if (w >= 0)
            log_info("WATCHDOG", "T%d holds account [%s] and WAITS for account %d (held by T%d)",
                     t, holds, w, atomic_load(&c->owner[w]));
        else
            log_info("WATCHDOG", "T%d holds account [%s], not waiting (running or finished)", t, holds);
    }
    /* follow the "waits for -> owned by" chain; a cycle back to the start = deadlock */
    for (int s = 0; s < c->nthreads; s++) {
        int cur = s;
        char chain[256];
        size_t off = (size_t)snprintf(chain, sizeof chain, "T%d", s);
        for (int step = 0; step <= c->nthreads; step++) {
            int w = atomic_load(&c->waiting_for[cur]);
            if (w < 0)
                break;
            int o = atomic_load(&c->owner[w]);
            if (o < 0)
                break;
            if (off < sizeof chain - 12)
                off += (size_t)snprintf(chain + off, sizeof chain - off, " -> T%d", o);
            if (o == s) {
                log_info("WATCHDOG", "circular wait found: %s   (each waits for a lock the next one holds)", chain);
                return s;                              /* victim = lowest thread id in the cycle */
            }
            cur = o;
        }
    }
    return -1;
}

static result_t run_bank(const config_t *cfg, bank_mode_t mode, const char *key)
{
    static const char *mode_text[] = {
        "NAIVE lock order (from, then to) - deadlock expected, watchdog aborts",
        "FIXED by lock ordering (lower account number first)",
        "NAIVE lock order + watchdog DETECTS the deadlock and RECOVERS (victim rollback)"
    };
    static bank_ctx_t c;
    memset(&c, 0, sizeof c);
    c.mode = mode;
    c.nthreads = cfg->threads;
    c.naccts = ((c.nthreads + 1) / 2) * 2;             /* two accounts per thread pair */
    if (c.naccts > MAX_WORKERS)
        c.naccts = MAX_WORKERS;
    c.transfers_each = cfg->iterations;
    c.hold_us = cfg->slow_ms ? cfg->slow_ms * 1000L : 2000L;
    for (int i = 0; i < c.naccts; i++) {
        pthread_mutex_init(&c.lock[i], NULL);
        c.balance[i] = INITIAL_BALANCE;
        atomic_store(&c.owner[i], -1);
    }
    for (int t = 0; t < c.nthreads; t++)
        atomic_store(&c.waiting_for[t], -1);
    pthread_barrier_init(&c.barrier, NULL, (unsigned)c.nthreads);

    long money_before = (long)c.naccts * INITIAL_BALANCE;
    log_info("INFO", "Bank transfers: %d threads, %d accounts (balance %ld each), %ld transfers per thread",
             c.nthreads, c.naccts, INITIAL_BALANCE, c.transfers_each);
    log_info("INFO", "strategy: %s", mode_text[mode]);

    watchdog_t wd = {
        .progress = &c.progress, .flags = c.abort_flag, .nflags = c.nthreads,
        .timeout_ms = 500 + 6 * cfg->slow_ms, .recover = (mode == BANK_RECOVER),
        .diagnose = bank_diagnose, .ctx = &c
    };
    long long t0 = now_ns();
    watchdog_start(&wd);

    pthread_t tid[MAX_WORKERS];
    for (int i = 0; i < c.nthreads; i++) {
        c.args[i].c = &c;
        c.args[i].id = i;
        pthread_create(&tid[i], NULL, bank_thread, &c.args[i]);
    }
    for (int i = 0; i < c.nthreads; i++)
        pthread_join(tid[i], NULL);
    double elapsed = (double)(now_ns() - t0) / 1e9;
    watchdog_stop(&wd);

    long done = 0, rolled = 0, money_after = 0;
    tstats_t st = {0, 0, 0};
    for (int i = 0; i < c.nthreads; i++) {
        done += c.args[i].done;
        rolled += c.args[i].rolled_back;
        stats_add(&st, &c.args[i].st);
    }
    for (int i = 0; i < c.naccts; i++)
        money_after += c.balance[i];
    long wanted = (long)c.nthreads * c.transfers_each;
    int  dl = atomic_load(&wd.detections);

    log_info("SUMMARY", "transfers completed: %ld of %ld", done, wanted);
    log_info("SUMMARY", "deadlocks detected by watchdog: %d, transfers rolled back (victims): %ld", dl, rolled);
    log_info("SUMMARY", "total money before = %ld, after = %ld  (must be equal)", money_before, money_after);
    stats_report(mode_text[mode], &st, elapsed);

    result_t r;
    if (money_before != money_after)
        r = RES_VIOLATION;
    else if (done == wanted)
        r = RES_CORRECT;
    else
        r = dl ? RES_DEADLOCK : RES_VIOLATION;
    if (r == RES_DEADLOCK)
        log_info("SUMMARY", "DEADLOCK: the transfers could never finish; the watchdog aborted the run");
    else if (r == RES_CORRECT && mode == BANK_RECOVER && dl > 0)
        log_info("SUMMARY", "deadlock(s) were detected AND recovered - all transfers finished, money conserved");
    else if (r == RES_CORRECT && mode == BANK_NAIVE)
        log_info("SUMMARY", "lucky run: no deadlock this time (run again!)");
    report_result(key, r, "transfers=%ld/%ld deadlocks=%d rolled_back=%ld money=%ld/%ld",
                  done, wanted, dl, rolled, money_after, money_before);

    pthread_barrier_destroy(&c.barrier);
    for (int i = 0; i < c.naccts; i++)
        pthread_mutex_destroy(&c.lock[i]);
    return r;
}

result_t run_bank_naive(const config_t *cfg)   { return run_bank(cfg, BANK_NAIVE,   "bank-naive"); }
result_t run_bank_ordered(const config_t *cfg) { return run_bank(cfg, BANK_ORDERED, "bank-ordered"); }
result_t run_bank_recover(const config_t *cfg) { return run_bank(cfg, BANK_RECOVER, "bank-recover"); }
