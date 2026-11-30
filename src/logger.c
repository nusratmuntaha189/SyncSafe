/* logger.c - single mutex-protected, timestamped output function */
#include "logger.h"
#include "common.h"

#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <unistd.h>

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static FILE      *g_file;
static int        g_color;
static int        g_status_active;   /* an animation line is currently shown */
static long long  g_t0;
static atomic_int g_trace;

/* multi-line animation frame (see log_frame) */
static char       g_frame[8192];
static int        g_frame_lines;     /* lines of the frame now on screen, 0 = none */
static int        g_sigint_set;

/* print the stored frame; every line ends with "erase to end of line" so that
 * a shorter new line never leaves old characters behind */
static void frame_write(void)
{
    for (const char *p = g_frame; *p; p++) {
        if (*p == '\n')
            fputs("\033[K\n", stdout);
        else
            fputc(*p, stdout);
    }
    fputs("\033[J", stdout);           /* clear everything below the frame */
}

/* move the cursor to the first line of the frame and wipe the frame */
static void frame_erase(void)
{
    fputc('\r', stdout);
    if (g_frame_lines > 1)
        fprintf(stdout, "\033[%dA", g_frame_lines - 1);
    fputs("\033[J", stdout);
}

/* Ctrl+C while the cursor is hidden: show it again, then die as usual */
static void on_sigint(int sig)
{
    static const char restore[] = "\033[0m\033[?25h\n";
    ssize_t w = write(STDOUT_FILENO, restore, sizeof restore - 1);
    (void)w;
    signal(sig, SIG_DFL);
    raise(sig);
}

void log_init(int use_color, const char *log_file)
{
    g_color = use_color;
    g_t0 = now_ns();
    if (log_file) {
        g_file = fopen(log_file, "w");
        if (!g_file)
            perror("cannot open log file");
    }
}

void log_close(void)
{
    if (g_file) {
        fclose(g_file);
        g_file = NULL;
    }
}

void log_reset_clock(void)
{
    pthread_mutex_lock(&g_lock);
    g_t0 = now_ns();
    pthread_mutex_unlock(&g_lock);
}

int  log_color_enabled(void)  { return g_color; }
void log_set_trace(int on)    { atomic_store(&g_trace, on); }
int  log_trace_enabled(void)  { return atomic_load(&g_trace); }

/* different tags (P0, P1, T3 ...) get different colours */
static int tag_color(const char *tag)
{
    unsigned sum = 0;
    for (; *tag; tag++)
        sum += (unsigned char)*tag;
    return 31 + (int)(sum % 6);
}

/* The only place that writes to the terminal while threads are running. */
static void emit(const char *tag, const char *msg)
{
    pthread_mutex_lock(&g_lock);
    if (g_status_active) {              /* wipe the animation line first */
        fputs("\r\033[K", stdout);
        g_status_active = 0;
    }
    if (g_frame_lines > 0)              /* lift the multi-line picture away */
        frame_erase();
    if (tag == NULL) {
        fprintf(stdout, "%s\n", msg);
        if (g_file)
            fprintf(g_file, "%s\n", msg);
    } else {
        double ms = (double)(now_ns() - g_t0) / 1e6;   /* taken under the lock => ordered */
        if (g_color)
            fprintf(stdout, "\033[90m[%10.3f ms]\033[0m \033[%dm[%-9s]\033[0m %s\n",
                    ms, tag_color(tag), tag, msg);
        else
            fprintf(stdout, "[%10.3f ms] [%-9s] %s\n", ms, tag, msg);
        if (g_file)
            fprintf(g_file, "[%10.3f ms] [%-9s] %s\n", ms, tag, msg);
    }
    if (g_frame_lines > 0)              /* ... and draw it again below the new line */
        frame_write();
    fflush(stdout);
    if (g_file)
        fflush(g_file);
    pthread_mutex_unlock(&g_lock);
}

static void vlog(const char *tag, const char *fmt, va_list ap)
{
    char buf[1024];
    vsnprintf(buf, sizeof buf, fmt, ap);   /* format outside the lock */
    emit(tag, buf);
}

void log_info(const char *tag, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vlog(tag, fmt, ap);
    va_end(ap);
}

void log_event(const char *tag, const char *fmt, ...)
{
    if (!atomic_load(&g_trace))
        return;
    va_list ap;
    va_start(ap, fmt);
    vlog(tag, fmt, ap);
    va_end(ap);
}

void log_plain(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vlog(NULL, fmt, ap);
    va_end(ap);
}

void log_status(const char *text)
{
    pthread_mutex_lock(&g_lock);
    fprintf(stdout, "\r\033[K%s", text);
    fflush(stdout);
    g_status_active = 1;
    pthread_mutex_unlock(&g_lock);
}

void log_status_end(void)
{
    pthread_mutex_lock(&g_lock);
    if (g_status_active) {
        fputc('\n', stdout);
        fflush(stdout);
        g_status_active = 0;
    }
    pthread_mutex_unlock(&g_lock);
}

void log_frame(const char *frame, int lines)
{
    pthread_mutex_lock(&g_lock);
    if (g_frame_lines > 0) {                       /* go back to the top of the old frame */
        fputc('\r', stdout);
        if (g_frame_lines > 1)
            fprintf(stdout, "\033[%dA", g_frame_lines - 1);
    } else {                                       /* first frame: hide the cursor */
        fputs("\033[?25l", stdout);
        if (!g_sigint_set) {
            signal(SIGINT, on_sigint);
            g_sigint_set = 1;
        }
    }
    snprintf(g_frame, sizeof g_frame, "%s", frame);
    g_frame_lines = lines;
    frame_write();
    fflush(stdout);
    pthread_mutex_unlock(&g_lock);
}

void log_frame_end(void)
{
    pthread_mutex_lock(&g_lock);
    if (g_frame_lines > 0) {
        fputs("\033[0m\033[?25h\n", stdout);     /* leave the last picture, show cursor */
        fflush(stdout);
        g_frame_lines = 0;
    }
    pthread_mutex_unlock(&g_lock);
}
