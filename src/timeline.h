/* timeline.h - critical-section tracker.
 * Logs who ENTERS and EXITS a critical section and who is inside at that
 * moment. If two threads are inside together it flags an OVERLAP, which is
 * exactly what a race condition looks like on a timeline. */
#ifndef TIMELINE_H
#define TIMELINE_H

#include "common.h"

typedef struct {
    pthread_mutex_t m;                 /* protects the fields below         */
    const char *name;
    unsigned long long inside;         /* bit i set = slot i is inside      */
    char labels[MAX_SLOTS][12];
    long entries;
    long violations;                   /* entries that overlapped           */
} cs_tracker_t;

void cs_init(cs_tracker_t *t, const char *name);
void cs_destroy(cs_tracker_t *t);
void cs_enter(cs_tracker_t *t, int slot, const char *label);
void cs_exit(cs_tracker_t *t, int slot, const char *label);

#endif
