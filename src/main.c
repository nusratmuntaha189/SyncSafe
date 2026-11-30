/* main.c - SyncSafe: command-line menu + command-line options.
 *
 *   ./syncsafe                      interactive menu
 *   ./syncsafe --list               list scenario keys
 *   ./syncsafe -s race-unsafe -t 8 -i 100000
 *
 * NOTE: the menu/prompts use printf/scanf, but they only run while NO worker
 * thread exists. While threads are running, everything is printed through
 * the mutex-protected logger (logger.c), so lines never interleave. */
#include "common.h"
#include "logger.h"
#include "scenarios.h"

#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    const char *key;
    const char *title;
    const char *thr_label;          /* what "threads" means here          */
    const char *it_label;           /* what "iterations" means here       */
    int         def_threads;
    long        def_iters, def_iters_slow;
    int         min_threads;
    int         uses_buffer, uses_writers, is_phil, is_bench;
    result_t  (*run)(const config_t *);
} scenario_t;

static const scenario_t SCENARIOS[] = {
 {"race-unsafe", "Race condition - NO lock (wrong total)",
  "Number of threads", "Increments per thread", 4, 100000, 3, 1, 0,0,0,0, run_race_unsafe},
 {"race-mutex", "Race condition - fixed with a MUTEX (exact total)",
  "Number of threads", "Increments per thread", 4, 100000, 3, 1, 0,0,0,0, run_race_mutex},
 {"race-sem", "Race condition - fixed with a BINARY SEMAPHORE",
  "Number of threads", "Increments per thread", 4, 100000, 3, 1, 0,0,0,0, run_race_sem},
 {"prodcons", "Producer-Consumer - bounded buffer (2 counting semaphores + mutex)",
  "Producers (= consumers)", "Items per producer", 3, 10000, 4, 1, 1,0,0,0, run_prodcons},
 {"phil-naive", "Dining Philosophers - NAIVE (deadlocks)",
  "Philosophers", "Meals per philosopher", 5, 3, 2, 2, 0,0,1,0, run_phil_naive},
 {"phil-ordered", "Dining Philosophers - FIXED: resource ordering",
  "Philosophers", "Meals per philosopher", 5, 3, 2, 2, 0,0,1,0, run_phil_ordered},
 {"phil-limit", "Dining Philosophers - FIXED: at most N-1 at the table",
  "Philosophers", "Meals per philosopher", 5, 3, 2, 2, 0,0,1,0, run_phil_limit},
 {"rw-reader-priority", "Readers-Writers - reader priority (writer starvation)",
  "Readers", "Reads per reader", 5, 40, 4, 2, 0,1,0,0, run_rw_reader_priority},
 {"rw-fair", "Readers-Writers - FAIR turnstile version (no starvation)",
  "Readers", "Reads per reader", 5, 40, 4, 2, 0,1,0,0, run_rw_fair},
 {"bank-naive", "Bank transfer - NAIVE lock order (deadlock + watchdog)",
  "Threads (pairs transfer in opposite directions)", "Transfers per thread", 4, 5, 2, 2, 0,0,0,0, run_bank_naive},
 {"bank-ordered", "Bank transfer - FIXED: ordered locking",
  "Threads (pairs transfer in opposite directions)", "Transfers per thread", 4, 5, 2, 2, 0,0,0,0, run_bank_ordered},
 {"bank-recover", "Bank transfer - watchdog DETECTS + RECOVERS",
  "Threads (pairs transfer in opposite directions)", "Transfers per thread", 4, 5, 2, 2, 0,0,0,0, run_bank_recover},
 {"bench", "Benchmark: mutex vs semaphore vs spinlock",
  "Number of threads", "Increments per thread", 4, 100000, 100000, 1, 0,0,0,1, run_bench},
};
#define NSCEN ((int)(sizeof SCENARIOS / sizeof SCENARIOS[0]))

static const scenario_t *find_scenario(const char *key)
{
    for (int i = 0; i < NSCEN; i++)
        if (strcmp(SCENARIOS[i].key, key) == 0)
            return &SCENARIOS[i];
    return NULL;
}

/* Fill in defaults and check ranges. Returns 0 if OK. */
static int resolve(const scenario_t *s, config_t *cfg)
{
    if (cfg->animate && s->is_phil && cfg->slow_ms == 0)
        cfg->slow_ms = 300;                      /* an animation needs slow motion */
    if (cfg->threads <= 0)    cfg->threads = s->def_threads;
    if (cfg->iterations <= 0) cfg->iterations = cfg->slow_ms > 0 ? s->def_iters_slow : s->def_iters;
    if (cfg->buffer <= 0)     cfg->buffer = 5;
    if (cfg->writers <= 0)    cfg->writers = 2;

    if (cfg->threads < s->min_threads || cfg->threads > MAX_WORKERS) {
        fprintf(stderr, "error: threads must be between %d and %d for '%s'\n",
                s->min_threads, MAX_WORKERS, s->key);
        return -1;
    }
    if (cfg->writers > MAX_WORKERS || cfg->buffer > 1000000 || cfg->slow_ms > 10000) {
        fprintf(stderr, "error: writers <= %d, buffer <= 1000000, slow <= 10000 ms\n", MAX_WORKERS);
        return -1;
    }
    if ((double)cfg->threads * (double)cfg->iterations > 20000000.0 && s->uses_buffer) {
        fprintf(stderr, "error: too many items (threads x iterations must be <= 20,000,000)\n");
        return -1;
    }
    return 0;
}

/* returns 0 when the scenario ran, -1 when the parameters were invalid */
static int run_scenario(const scenario_t *s, config_t cfg)
{
    if (resolve(s, &cfg) != 0)
        return -1;
    log_set_trace((cfg.trace || cfg.slow_ms > 0) && !(cfg.animate && s->is_phil));
    log_reset_clock();
    log_plain("%s", "");
    log_plain("=== %s ===", s->title);
    s->run(&cfg);
    log_set_trace(0);
    return 0;
}

/* ---------------- interactive menu ---------------- */

static int read_line(char *buf, size_t n)
{
    if (!fgets(buf, (int)n, stdin))
        return -1;
    buf[strcspn(buf, "\r\n")] = '\0';
    return 0;
}

static int prompt_long(const char *label, long def, long *out)
{
    char line[64];
    printf("  %s [%ld]: ", label, def);
    fflush(stdout);
    if (read_line(line, sizeof line) != 0)
        return -1;
    char *p = line;
    while (*p == ' ')
        p++;
    if (*p == '\0') {
        *out = def;
        return 0;
    }
    char *end;
    long v = strtol(p, &end, 10);
    if (end == p || v < 0) {
        printf("  not a valid number, using the default\n");
        *out = def;
    } else {
        *out = v;
    }
    return 0;
}

static int prompt_yn(const char *label, int *out)
{
    char line[64];
    printf("  %s [y/N]: ", label);
    fflush(stdout);
    if (read_line(line, sizeof line) != 0)
        return -1;
    *out = (line[0] == 'y' || line[0] == 'Y');
    return 0;
}

static int menu_run(const scenario_t *s)
{
    config_t cfg;
    memset(&cfg, 0, sizeof cfg);
    long v;
    printf("\n--- %s ---\n  (press Enter to accept the value in [brackets])\n", s->title);

    if (!s->is_bench) {
        if (prompt_long("Slow-motion delay in ms, 0 = off (try 300)", 0, &v)) return -1;
        cfg.slow_ms = (int)v;
    }
    long def_it = cfg.slow_ms > 0 ? s->def_iters_slow : s->def_iters;
    if (prompt_long(s->thr_label, s->def_threads, &v)) return -1;
    cfg.threads = (int)v;
    if (prompt_long(s->it_label, def_it, &v)) return -1;
    cfg.iterations = v;
    if (s->uses_buffer) {
        if (prompt_long("Buffer size", 5, &v)) return -1;
        cfg.buffer = (int)v;
    }
    if (s->uses_writers) {
        if (prompt_long("Number of writers", 2, &v)) return -1;
        cfg.writers = (int)v;
    }
    if (s->is_phil) {
        if (prompt_yn("Round-table animation of philosopher states (needs a terminal >= 60x21)?", &cfg.animate)) return -1;
    }
    if (!s->is_bench && cfg.slow_ms == 0 && !cfg.animate) {
        if (prompt_yn("Log every single event (use small numbers!)?", &cfg.trace)) return -1;
    }
    run_scenario(s, cfg);
    printf("\nPress Enter to return to the menu...");
    fflush(stdout);
    char tmp[16];
    return read_line(tmp, sizeof tmp);
}

static void print_menu(void)
{
    printf("\n==================================================================\n");
    printf("  SyncSafe - Process Synchronization Lab (POSIX threads, C)\n");
    printf("==================================================================\n");
    for (int i = 0; i < NSCEN; i++)
        printf("  %2d) %s\n", i + 1, SCENARIOS[i].title);
    printf("   a) run ALL scenarios with default parameters\n");
    printf("   q) quit\n");
    printf("Choose: ");
    fflush(stdout);
}

static void menu_loop(void)
{
    char line[64];
    for (;;) {
        print_menu();
        if (read_line(line, sizeof line) != 0)
            return;
        if (line[0] == 'q' || line[0] == 'Q' || strcmp(line, "0") == 0)
            return;
        if (line[0] == 'a' || line[0] == 'A') {
            config_t cfg;
            memset(&cfg, 0, sizeof cfg);
            for (int i = 0; i < NSCEN; i++)
                run_scenario(&SCENARIOS[i], cfg);
            continue;
        }
        int k = atoi(line);
        if (k >= 1 && k <= NSCEN) {
            if (menu_run(&SCENARIOS[k - 1]) != 0)
                return;
        } else {
            printf("Please choose a number from 1 to %d, 'a' or 'q'.\n", NSCEN);
        }
    }
}

/* ---------------- command line ---------------- */

static void usage(const char *prog)
{
    printf("Usage: %s [options]\n\n"
           "  (no options)            interactive menu\n"
           "  -l, --list              list scenario keys\n"
           "  -s, --scenario KEY      run one scenario (KEY or 'all')\n"
           "  -t, --threads N         threads / philosophers / readers / producers\n"
           "  -i, --iterations N      increments / meals / reads / items / transfers per thread\n"
           "  -b, --buffer N          bounded-buffer size (prodcons)\n"
           "  -w, --writers N         number of writers (rw-*)\n"
           "  -d, --slow MS           slow-motion: sleep MS milliseconds per step (usleep)\n"
           "      --trace             log every event (use small numbers)\n"
           "      --animate           terminal animation (phil-*)\n"
           "      --log-file FILE     also write the log to FILE\n"
           "      --no-color          disable colours\n"
           "  -h, --help              this help\n",
           prog);
}

int main(int argc, char **argv)
{
    static const struct option opts[] = {
        {"list", no_argument, 0, 'l'},        {"scenario", required_argument, 0, 's'},
        {"threads", required_argument, 0, 't'}, {"iterations", required_argument, 0, 'i'},
        {"buffer", required_argument, 0, 'b'}, {"writers", required_argument, 0, 'w'},
        {"slow", required_argument, 0, 'd'},   {"trace", no_argument, 0, 1000},
        {"animate", no_argument, 0, 1001},     {"log-file", required_argument, 0, 1002},
        {"no-color", no_argument, 0, 1003},    {"help", no_argument, 0, 'h'},
        {0, 0, 0, 0}
    };
    config_t cfg;
    memset(&cfg, 0, sizeof cfg);
    const char *scenario = NULL, *log_file = NULL;
    int color = isatty(STDOUT_FILENO), list = 0, c;

    while ((c = getopt_long(argc, argv, "ls:t:i:b:w:d:h", opts, NULL)) != -1) {
        switch (c) {
        case 'l': list = 1; break;
        case 's': scenario = optarg; break;
        case 't': cfg.threads = atoi(optarg); break;
        case 'i': cfg.iterations = atol(optarg); break;
        case 'b': cfg.buffer = atoi(optarg); break;
        case 'w': cfg.writers = atoi(optarg); break;
        case 'd': cfg.slow_ms = atoi(optarg); break;
        case 1000: cfg.trace = 1; break;
        case 1001: cfg.animate = 1; break;
        case 1002: log_file = optarg; break;
        case 1003: color = 0; break;
        case 'h': usage(argv[0]); return 0;
        default:  usage(argv[0]); return 2;
        }
    }
    if (list) {
        for (int i = 0; i < NSCEN; i++)
            printf("%-20s %s\n", SCENARIOS[i].key, SCENARIOS[i].title);
        return 0;
    }

    log_init(color, log_file);
    int rc = 0;
    if (scenario == NULL) {
        menu_loop();
    } else if (strcmp(scenario, "all") == 0) {
        for (int i = 0; i < NSCEN; i++)
            run_scenario(&SCENARIOS[i], cfg);
    } else {
        const scenario_t *s = find_scenario(scenario);
        if (!s) {
            fprintf(stderr, "unknown scenario '%s' (try --list)\n", scenario);
            rc = 2;
        } else if (run_scenario(s, cfg) != 0) {
            rc = 2;                              /* invalid parameters */
        }
    }
    log_close();
    return rc;
}
