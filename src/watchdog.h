/* watchdog.h - deadlock detector thread (timeout based).
 *
 * Workers increment *progress every time they make progress. If the counter
 * does not change for timeout_ms, every live worker is blocked: the watchdog
 * reports a suspected deadlock, calls diagnose() to print the state (and,
 * for the bank scenario, the circular wait), then either
 *   - recover = 1: aborts ONE victim returned by diagnose() so the rest can go on
 *   - recover = 0: aborts ALL workers and stops.
 * "Abort" means: set the worker's flag; lock_or_abort() then returns -1. */
#ifndef WATCHDOG_H
#define WATCHDOG_H

#include "common.h"

typedef struct {
    /* inputs (fill before watchdog_start) */
    atomic_long *progress;
    atomic_int  *flags;                /* one abort flag per worker          */
    int          nflags;
    int          timeout_ms;
    int          recover;
    int        (*diagnose)(void *ctx); /* prints state, returns victim or -1 */
    void        *ctx;
    /* outputs / internal */
    atomic_int   stop;
    atomic_int   detections;
    pthread_t    tid;
} watchdog_t;

void watchdog_start(watchdog_t *w);
void watchdog_stop(watchdog_t *w);     /* stops and joins the thread         */

#endif
