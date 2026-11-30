/* watchdog.c - timeout-based deadlock detector */
#include "watchdog.h"
#include "logger.h"

#include <unistd.h>

static void *watchdog_main(void *arg)
{
    watchdog_t *w = arg;
    long last = atomic_load(w->progress);
    long long last_change = now_ns();

    while (!atomic_load(&w->stop)) {
        usleep(10000);                              /* poll every 10 ms */
        long cur = atomic_load(w->progress);
        long long now = now_ns();
        if (cur != last) {                          /* somebody made progress */
            last = cur;
            last_change = now;
            continue;
        }
        if ((now - last_change) / 1000000 < w->timeout_ms)
            continue;

        /* no progress for timeout_ms -> suspected deadlock */
        log_info("WATCHDOG", "!! no progress for %d ms -> DEADLOCK suspected", w->timeout_ms);
        int victim = w->diagnose ? w->diagnose(w->ctx) : -1;

        if (w->recover) {
            if (victim >= 0) {
                atomic_fetch_add(&w->detections, 1);
                log_info("WATCHDOG", "recovery: aborting worker %d (victim) so the others can continue",
                         victim);
                atomic_store(&w->flags[victim], 1);
            } else {
                log_info("WATCHDOG", "no circular wait found - false alarm, still watching");
            }
            last_change = now_ns();                 /* restart the timeout window */
        } else {
            atomic_fetch_add(&w->detections, 1);
            log_info("WATCHDOG", "no recovery configured: aborting ALL workers");
            for (int i = 0; i < w->nflags; i++)
                atomic_store(&w->flags[i], 1);
            break;
        }
    }
    return NULL;
}

void watchdog_start(watchdog_t *w)
{
    atomic_store(&w->stop, 0);
    atomic_store(&w->detections, 0);
    log_info("WATCHDOG", "started (timeout %d ms, mode: %s)", w->timeout_ms,
             w->recover ? "detect + recover" : "detect + abort");
    pthread_create(&w->tid, NULL, watchdog_main, w);
}

void watchdog_stop(watchdog_t *w)
{
    atomic_store(&w->stop, 1);
    pthread_join(w->tid, NULL);
}
