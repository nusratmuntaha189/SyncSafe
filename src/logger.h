/* logger.h - the ONE thread-safe, timestamped output function.
 * Every line printed while worker threads are running goes through here,
 * so lines never interleave. */
#ifndef LOGGER_H
#define LOGGER_H

void log_init(int use_color, const char *log_file);
void log_close(void);
void log_reset_clock(void);          /* timestamps restart from 0           */
int  log_color_enabled(void);

void log_set_trace(int on);          /* enable/disable log_event()          */
int  log_trace_enabled(void);

/* Always printed:  [   12.345 ms] [TAG      ] message */
void log_info(const char *tag, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
/* Printed only when tracing is on (slow-motion or --trace). */
void log_event(const char *tag, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
/* Printed without timestamp (banners, tables). */
void log_plain(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* One-line animation: overwrites the same terminal line. */
void log_status(const char *text);
void log_status_end(void);

/* Multi-line animation: the whole picture is redrawn IN PLACE (cursor moves
 * up, lines are overwritten). Log lines printed meanwhile (e.g. by the
 * watchdog) scroll above the picture, which is then drawn again below them.
 * 'frame' = lines separated by '\n' (no trailing newline), 'lines' = how many.
 * The cursor is hidden while a frame is active and restored by
 * log_frame_end() (or on Ctrl+C). */
void log_frame(const char *frame, int lines);
void log_frame_end(void);

#endif
