/* timeline.c - critical-section enter/exit tracker */
#include "timeline.h"
#include "logger.h"

#include <stdio.h>
#include <string.h>

void cs_init(cs_tracker_t *t, const char *name)
{
    memset(t, 0, sizeof *t);
    pthread_mutex_init(&t->m, NULL);
    t->name = name;
}

void cs_destroy(cs_tracker_t *t)
{
    pthread_mutex_destroy(&t->m);
}

static void list_inside(const cs_tracker_t *t, char *out, size_t cap)
{
    size_t off = 0;
    out[0] = '\0';
    for (int i = 0; i < MAX_SLOTS; i++) {
        if (!(t->inside & (1ULL << i)))
            continue;
        int w = snprintf(out + off, cap - off, "%s%s", off ? " " : "", t->labels[i]);
        if (w < 0 || (size_t)w >= cap - off)
            break;
        off += (size_t)w;
    }
}

void cs_enter(cs_tracker_t *t, int slot, const char *label)
{
    char who[600];
    pthread_mutex_lock(&t->m);
    snprintf(t->labels[slot], sizeof t->labels[slot], "%s", label);
    int overlap = (t->inside != 0);
    t->inside |= 1ULL << slot;
    t->entries++;
    if (overlap)
        t->violations++;
    list_inside(t, who, sizeof who);
    log_event(label, "--> ENTER critical section '%s'   inside now: [%s]%s", t->name, who,
              overlap ? "   !! OVERLAP - mutual exclusion broken" : "");
    pthread_mutex_unlock(&t->m);
}

void cs_exit(cs_tracker_t *t, int slot, const char *label)
{
    char who[600];
    pthread_mutex_lock(&t->m);
    t->inside &= ~(1ULL << slot);
    list_inside(t, who, sizeof who);
    log_event(label, "<-- EXIT  critical section '%s'   inside now: [%s]", t->name, who);
    pthread_mutex_unlock(&t->m);
}
