/* scenarios.h - one entry point per demo scenario */
#ifndef SCENARIOS_H
#define SCENARIOS_H

#include "common.h"

/* 1. Race condition */
result_t run_race_unsafe(const config_t *cfg);
result_t run_race_mutex(const config_t *cfg);
result_t run_race_sem(const config_t *cfg);
/* 2. Producer-Consumer (bounded buffer) */
result_t run_prodcons(const config_t *cfg);
/* 3. Dining Philosophers */
result_t run_phil_naive(const config_t *cfg);
result_t run_phil_ordered(const config_t *cfg);
result_t run_phil_limit(const config_t *cfg);
/* 4. Readers-Writers */
result_t run_rw_reader_priority(const config_t *cfg);
result_t run_rw_fair(const config_t *cfg);
/* 5. Bank transfer deadlock + watchdog (original feature) */
result_t run_bank_naive(const config_t *cfg);
result_t run_bank_ordered(const config_t *cfg);
result_t run_bank_recover(const config_t *cfg);
/* 6. Mutex vs semaphore vs spinlock benchmark */
result_t run_bench(const config_t *cfg);

#endif
