/* philosophers.c - Scenario 3: Dining Philosophers.
 *
 * N philosophers sit around a table, one fork (mutex) between each pair.
 * To eat, a philosopher needs BOTH neighbouring forks.
 *   naive   : everybody takes the LEFT fork first, then the RIGHT one.
 *             If all take their left fork at the same time -> circular wait
 *             -> DEADLOCK (detected by the watchdog thread).
 *   ordered : resource ordering - always take the lower-numbered fork first.
 *             This breaks the circular wait, so no deadlock is possible.
 *   limit   : a counting semaphore lets at most N-1 philosophers try to eat
 *             at the same time, so at least one can always get two forks. */
#include "scenarios.h"
#include "logger.h"
#include "watchdog.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

typedef enum { PHIL_NAIVE, PHIL_ORDERED, PHIL_LIMIT } phil_mode_t;
enum { S_THINK, S_HUNGRY, S_HOLD, S_EAT, S_ABORT, S_DONE };
static const char *state_long[]  = { "thinking", "hungry", "holds ONE fork, waits for the other",
                                     "EATING", "gave up (deadlock abort)", "finished" };
static const char *state_short[] = { "think ", "HUNGRY", "hold  ", "EAT   ", "ABORT ", "done  " };
static const int   state_color[] = { 90, 33, 31, 32, 35, 36 };

typedef struct phil_ctx phil_ctx_t;
typedef struct {
    phil_ctx_t *c;
    int         id;
    tstats_t    st;
    long        meals;
} phil_arg_t;

struct phil_ctx {
    phil_mode_t       mode;
    int               n;
    long              meals_each;
    pthread_mutex_t   forks[MAX_WORKERS];
    atomic_int        fork_owner[MAX_WORKERS];   /* philosopher holding the fork, -1 = free */
    sem_t             room;                      /* "limit" mode: N-1 seats */
    atomic_int        state[MAX_WORKERS];
    atomic_int        abort_flag[MAX_WORKERS];
    atomic_long       progress;
    pthread_barrier_t barrier;
    long              think_us, hold_us, eat_us;
    atomic_int        anim_stop;
    int               table_mode;                /* 1 = round-table animation, 0 = one-line */
    const char       *title;                     /* short strategy name for the header      */
    long              total_meals;
    atomic_long       meals_done;                /* read by the animation thread            */
    long long         t0;
    phil_arg_t        args[MAX_WORKERS];
};

static void set_state(phil_ctx_t *c, int id, int s) { atomic_store(&c->state[id], s); }

static void *phil_thread(void *p)
{
    phil_arg_t *a = p;
    phil_ctx_t *c = a->c;
    int id = a->id;
    char tag[16];
    snprintf(tag, sizeof tag, "PHIL%d", id);

    int left = id, right = (id + 1) % c->n;
    int first = left, second = right;                    /* naive: left, then right */
    if (c->mode == PHIL_ORDERED && left > right) {       /* ordered: lower number first */
        first = right;
        second = left;
    }

    pthread_barrier_wait(&c->barrier);
    for (long m = 0; m < c->meals_each; m++) {
        set_state(c, id, S_THINK);
        if (m > 0)                                       /* first meal: hungry at once (worst case) */
            sleep_us(c->think_us);
        set_state(c, id, S_HUNGRY);
        log_event(tag, "is hungry (meal %ld of %ld)", m + 1, c->meals_each);

        if (c->mode == PHIL_LIMIT)
            timed_sem_wait(&c->room, &a->st);            /* take one of the N-1 seats */

        if (lock_or_abort(&c->forks[first], &a->st, &c->abort_flag[id]) != 0)
            goto gave_up;
        atomic_store(&c->fork_owner[first], id);
        set_state(c, id, S_HOLD);
        atomic_fetch_add(&c->progress, 1);
        log_event(tag, "picked up fork %d, now waiting for fork %d", first, second);

        sleep_us(c->hold_us);                            /* gives the others time to grab theirs */

        if (lock_or_abort(&c->forks[second], &a->st, &c->abort_flag[id]) != 0) {
            atomic_store(&c->fork_owner[first], -1);
            pthread_mutex_unlock(&c->forks[first]);
            goto gave_up;
        }
        atomic_store(&c->fork_owner[second], id);
        set_state(c, id, S_EAT);
        atomic_fetch_add(&c->progress, 1);
        log_event(tag, "EATING with forks %d and %d", first, second);
        sleep_us(c->eat_us);
        a->meals++;
        atomic_fetch_add(&c->meals_done, 1);

        atomic_store(&c->fork_owner[second], -1);
        pthread_mutex_unlock(&c->forks[second]);
        atomic_store(&c->fork_owner[first], -1);
        pthread_mutex_unlock(&c->forks[first]);
        if (c->mode == PHIL_LIMIT)
            sem_post(&c->room);
        atomic_fetch_add(&c->progress, 1);
        a->st.ops++;
        log_event(tag, "finished meal %ld, put both forks down", m + 1);
    }
    set_state(c, id, S_DONE);
    return NULL;

gave_up:
    set_state(c, id, S_ABORT);
    log_event(tag, "gave up waiting (watchdog aborted the run)");
    return NULL;
}

/* called by the watchdog: print who holds / waits for what */
static int phil_diagnose(void *ctx)
{
    phil_ctx_t *c = ctx;
    int holding = 0;
    for (int i = 0; i < c->n; i++) {
        int s = atomic_load(&c->state[i]);
        log_info("WATCHDOG", "PHIL%d : %s", i, state_long[s]);
        if (s == S_HOLD)
            holding++;
    }
    if (holding == c->n)
        log_info("WATCHDOG", "circular wait: every philosopher holds his LEFT fork and waits for his "
                             "RIGHT fork, which is held by the next philosopher");
    return -1;                                           /* no single victim: abort all */
}

static void app(char *buf, size_t cap, size_t *off, const char *fmt, ...)
{
    if (*off >= cap - 1)
        return;
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(buf + *off, cap - *off, fmt, ap);
    va_end(ap);
    if (w < 0)
        return;
    *off = ((size_t)w >= cap - *off) ? cap - 1 : *off + (size_t)w;
}

/* ------------------------------------------------------------------ */
/* Terminal animation 1: one line (used for > 8 philosophers or when the   */
/* terminal is too small).                                                 */
/* ------------------------------------------------------------------ */
static void anim_line(phil_ctx_t *c)
{
    char line[1024];
    while (!atomic_load(&c->anim_stop)) {
        size_t off = 0;
        for (int i = 0; i < c->n; i++) {
            int s = atomic_load(&c->state[i]);
            if (log_color_enabled())
                app(line, sizeof line, &off, "P%d:\033[%dm%s\033[0m ", i, state_color[s], state_short[s]);
            else
                app(line, sizeof line, &off, "P%d:%s ", i, state_short[s]);
        }
        app(line, sizeof line, &off, "| forks:");
        for (int i = 0; i < c->n; i++) {
            int o = atomic_load(&c->fork_owner[i]);
            if (o < 0)
                app(line, sizeof line, &off, " -");
            else
                app(line, sizeof line, &off, " P%d", o);
        }
        log_status(line);
        usleep(80000);
    }
}

/* ------------------------------------------------------------------ */
/* Terminal animation 2: the ROUND TABLE (our own idea).                   */
/*   - philosophers sit around a table, a face shows their state           */
/*   - forks lie on the table rim; a held fork shows its owner (f2:P1)     */
/*   - the centre of the table shows live facts and warns about deadlock   */
/*   - a ticker lists the last state changes, a bar shows the meals        */
/* The animation thread only READS atomic variables, so it never needs a   */
/* lock and cannot disturb the philosophers (ThreadSanitizer stays clean). */
/* ------------------------------------------------------------------ */
#define TW 58                                   /* canvas width  */
#define TH 13                                   /* canvas height */
#define FRAME_LINES (1 + TH + 1 + 2 + 1)        /* header, canvas, bar, ticker(2), legend */

typedef struct { char ch; int col; } cell_t;

static void put(cell_t g[TH][TW], int x, int y, int col, const char *str)
{
    if (y < 0 || y >= TH)
        return;
    for (; *str; str++, x++)
        if (x >= 0 && x < TW) {
            g[y][x].ch  = *str;
            g[y][x].col = col;
        }
}

static void put_center(cell_t g[TH][TW], int cx, int y, int col, const char *str)
{
    put(g, cx - (int)strlen(str) / 2, y, col, str);
}

/* convert one canvas row into text (with colour codes when colour is on) */
static void row_text(char *buf, size_t cap, size_t *off, const cell_t *row)
{
    int last = TW - 1;
    while (last >= 0 && row[last].ch == ' ')
        last--;                                  /* do not print trailing blanks */
    int cur = 0;
    for (int x = 0; x <= last; x++) {
        if (log_color_enabled() && row[x].col != cur) {
            cur = row[x].col;
            if (cur == 0)
                app(buf, cap, off, "\033[0m");
            else
                app(buf, cap, off, "\033[%dm", cur);
        }
        app(buf, cap, off, "%c", row[x].ch);
    }
    if (log_color_enabled() && cur != 0)
        app(buf, cap, off, "\033[0m");
}

static const char *state_face[]  = { "(-.-)", "(o_o)", "(>_<)", "(^o^)", "(x_x)", "(^_^)" };
static const char *state_label[] = { "thinks", "HUNGRY", "1 FORK", "EATING", "ABORT", "done" };
static const char *state_event[] = { "goes back to thinking", "is HUNGRY",
                                     "grabbed ONE fork, waits for the 2nd", "is EATING",
                                     "gave up (watchdog abort)", "has finished" };

typedef struct { char text[96]; } ticker_t;

static void draw_table(phil_ctx_t *c, char *out, size_t cap, int frame_no, const ticker_t tick[2])
{
    static cell_t g[TH][TW];                     /* only used by the animation thread */
    for (int y = 0; y < TH; y++)
        for (int x = 0; x < TW; x++) {
            g[y][x].ch  = ' ';
            g[y][x].col = 0;
        }

    const int    n = c->n, cx = TW / 2, cy = 6;
    const double PI = 3.14159265358979323846;
    int st[MAX_WORKERS], cnt[6] = {0, 0, 0, 0, 0, 0};
    for (int i = 0; i < n; i++) {
        st[i] = atomic_load(&c->state[i]);
        cnt[st[i]]++;
    }

    /* table rim (dots) */
    for (int t = 0; t < 120; t++) {
        double a = 2 * PI * t / 120;
        put(g, cx + (int)lround(17 * cos(a)), cy + (int)lround(2.2 * sin(a)), 90, ".");
    }

    /* forks sit on the rim, between two philosophers */
    int used = 0;
    for (int i = 0; i < n; i++) {
        double a = -PI / 2 + 2 * PI * (i + 0.5) / n;
        int    fx = cx + (int)lround(17 * cos(a)), fy = cy + (int)lround(2.2 * sin(a));
        int    o = atomic_load(&c->fork_owner[i]);
        char   txt[32];
        int    col = 90;
        if (o >= 0 && o < n) {
            snprintf(txt, sizeof txt, "f%d:P%d", i, o);
            col = state_color[atomic_load(&c->state[o])];
            used++;
        } else {
            snprintf(txt, sizeof txt, "f%d", i);
        }
        put_center(g, fx, fy, col, txt);
    }

    /* philosophers on the outer ellipse */
    for (int i = 0; i < n; i++) {
        double a = -PI / 2 + 2 * PI * i / n;
        int    px = cx + (int)lround(22 * cos(a)), py = cy + (int)lround(4 * sin(a));
        char   name[24];
        snprintf(name, sizeof name, "P%d %s", i, state_label[st[i]]);
        put_center(g, px, py, state_color[st[i]], state_face[st[i]]);
        put_center(g, px, py + 1, state_color[st[i]], name);
    }

    /* centre of the table: status, meals, forks */
    char mid[48];
    if (cnt[S_HOLD] == n)
        put_center(g, cx, cy - 1, (frame_no & 2) ? 91 : 31, "!! CIRCULAR WAIT !!");
    else if (cnt[S_ABORT] > 0)
        put_center(g, cx, cy - 1, 35, "watchdog freed them");
    else if (cnt[S_DONE] == n)
        put_center(g, cx, cy - 1, 36, "all finished");
    else
        put_center(g, cx, cy - 1, 32, "dining...");
    snprintf(mid, sizeof mid, "meals %ld/%ld", (long)atomic_load(&c->meals_done), c->total_meals);
    put_center(g, cx, cy, 0, mid);
    snprintf(mid, sizeof mid, "forks in use %d/%d", used, n);
    put_center(g, cx, cy + 1, 0, mid);

    /* ---- assemble the text ---- */
    size_t off = 0;
    double secs = (double)(now_ns() - c->t0) / 1e9;
    static const char spin[] = "|/-\\";
    app(out, cap, &off, "SyncSafe | Dining Philosophers: %s  t=%.1fs %c\n", c->title, secs,
        spin[frame_no & 3]);
    for (int y = 0; y < TH; y++) {
        row_text(out, cap, &off, g[y]);
        app(out, cap, &off, "\n");
    }
    long done  = (long)atomic_load(&c->meals_done);
    int  width = 30, fill = c->total_meals > 0 ? (int)(done * width / c->total_meals) : 0;
    app(out, cap, &off, "meals [");
    for (int i = 0; i < width; i++)
        app(out, cap, &off, "%c", i < fill ? '#' : '.');
    app(out, cap, &off, "] %ld/%ld\n", done, c->total_meals);
    for (int i = 0; i < 2; i++)
        app(out, cap, &off, "  %s\n", tick[i].text);
    if (log_color_enabled())
        app(out, cap, &off, "legend: \033[90mthinks\033[0m \033[33mHUNGRY\033[0m \033[31m1 FORK\033[0m "
                            "\033[32mEATING\033[0m \033[35mABORT\033[0m \033[36mdone\033[0m");
    else
        app(out, cap, &off, "legend: thinks, HUNGRY, 1 FORK, EATING, ABORT, done");
}

static void anim_table(phil_ctx_t *c)
{
    char     frame[6144];
    ticker_t tick[2] = {{"(waiting for the first move...)"}, {""}};
    int      prev[MAX_WORKERS], frame_no = 0, first = 1;
    for (int i = 0; i < c->n; i++)
        prev[i] = -1;

    for (;;) {
        int stop = atomic_load(&c->anim_stop);   /* draw one LAST picture after the stop flag */
        for (int i = 0; i < c->n; i++) {
            int s = atomic_load(&c->state[i]);
            if (s != prev[i]) {
                if (!(first && s == S_THINK)) {  /* skip the boring start state */
                    tick[0] = tick[1];
                    snprintf(tick[1].text, sizeof tick[1].text, "[%5.2fs] P%d %s",
                             (double)(now_ns() - c->t0) / 1e9, i, state_event[s]);
                }
                prev[i] = s;
            }
        }
        first = 0;
        draw_table(c, frame, sizeof frame, frame_no++, tick);
        log_frame(frame, FRAME_LINES);
        if (stop)
            break;
        usleep(80000);
    }
}

static void *anim_thread(void *p)
{
    phil_ctx_t *c = p;
    if (c->table_mode)
        anim_table(c);
    else
        anim_line(c);
    return NULL;
}

/* the round table needs a real terminal that is big enough */
static int table_fits(int n)
{
    struct winsize ws;
    if (n > 8 || !isatty(STDOUT_FILENO) || ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) != 0)
        return 0;
    return ws.ws_row >= FRAME_LINES + 3 && ws.ws_col >= TW + 2;
}

static result_t run_phil(const config_t *cfg, phil_mode_t mode, const char *key)
{
    static const char *mode_title[] = { "NAIVE (deadlock expected)", "FIXED: resource ordering",
                                        "FIXED: at most N-1 at the table" };
    static const char *mode_text[] = {
        "NAIVE (left fork first) - deadlock expected",
        "FIXED by resource ordering (lower-numbered fork first)",
        "FIXED by allowing at most N-1 philosophers at the table"
    };
    int  n     = cfg->threads;
    long meals = cfg->iterations;

    static phil_ctx_t c;                                 /* large: keep off the stack */
    memset(&c, 0, sizeof c);
    c.mode = mode;
    c.n = n;
    c.meals_each = meals;
    c.title = mode_title[mode];
    c.total_meals = (long)n * meals;
    long unit = cfg->slow_ms * 1000L;
    c.think_us = unit ? unit : 500;
    c.hold_us  = unit ? unit : 2000;
    c.eat_us   = unit ? unit : 1000;
    for (int i = 0; i < n; i++) {
        pthread_mutex_init(&c.forks[i], NULL);
        atomic_store(&c.fork_owner[i], -1);
    }
    sem_init(&c.room, 0, (unsigned)(n > 1 ? n - 1 : 1));
    pthread_barrier_init(&c.barrier, NULL, (unsigned)n);

    log_info("INFO", "Dining Philosophers: %d philosophers, %ld meals each", n, meals);
    log_info("INFO", "strategy: %s", mode_text[mode]);

    watchdog_t wd = {
        .progress = &c.progress, .flags = c.abort_flag, .nflags = n,
        .timeout_ms = 500 + 6 * cfg->slow_ms, .recover = 0,
        .diagnose = phil_diagnose, .ctx = &c
    };
    long long t0 = now_ns();
    c.t0 = t0;
    watchdog_start(&wd);

    pthread_t tid[MAX_WORKERS], anim = 0;
    int animating = cfg->animate;
    c.table_mode = animating && table_fits(n);
    if (animating && !c.table_mode)
        log_info("INFO", "terminal too small (or > 8 philosophers): using the one-line animation");
    if (animating)
        pthread_create(&anim, NULL, anim_thread, &c);
    for (int i = 0; i < n; i++) {
        c.args[i].c = &c;
        c.args[i].id = i;
        pthread_create(&tid[i], NULL, phil_thread, &c.args[i]);
    }
    for (int i = 0; i < n; i++)
        pthread_join(tid[i], NULL);
    double elapsed = (double)(now_ns() - t0) / 1e9;
    watchdog_stop(&wd);
    if (animating) {
        atomic_store(&c.anim_stop, 1);
        pthread_join(anim, NULL);
        if (c.table_mode)
            log_frame_end();                             /* keep the last picture on screen */
        else
            log_status_end();
    }

    long eaten = 0;
    tstats_t st = {0, 0, 0};
    for (int i = 0; i < n; i++) {
        eaten += c.args[i].meals;
        stats_add(&st, &c.args[i].st);
        log_info("SUMMARY", "PHIL%d ate %ld of %ld meals", i, c.args[i].meals, meals);
    }
    long wanted = (long)n * meals;
    int  dl = atomic_load(&wd.detections);
    log_info("SUMMARY", "total meals: %ld of %ld, deadlocks detected by watchdog: %d", eaten, wanted, dl);
    stats_report(mode_text[mode], &st, elapsed);

    result_t r;
    if (eaten == wanted)
        r = RES_CORRECT;
    else
        r = dl ? RES_DEADLOCK : RES_VIOLATION;
    if (r == RES_DEADLOCK)
        log_info("SUMMARY", "the philosophers were stuck forever (circular wait) - the watchdog freed them");
    else if (r == RES_CORRECT && mode == PHIL_NAIVE)
        log_info("SUMMARY", "lucky run: the timing avoided the deadlock this time (run again!)");
    report_result(key, r, "meals=%ld/%ld deadlocks=%d", eaten, wanted, dl);

    sem_destroy(&c.room);
    pthread_barrier_destroy(&c.barrier);
    for (int i = 0; i < n; i++)
        pthread_mutex_destroy(&c.forks[i]);
    return r;
}

result_t run_phil_naive(const config_t *cfg)   { return run_phil(cfg, PHIL_NAIVE,   "phil-naive"); }
result_t run_phil_ordered(const config_t *cfg) { return run_phil(cfg, PHIL_ORDERED, "phil-ordered"); }
result_t run_phil_limit(const config_t *cfg)   { return run_phil(cfg, PHIL_LIMIT,   "phil-limit"); }
