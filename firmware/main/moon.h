#pragma once
#include <time.h>

typedef enum { MOON_NEW, MOON_FIRST_QUARTER, MOON_FULL, MOON_LAST_QUARTER } moon_event_t;

typedef struct {
    double phase;          // 0 new, 0.25 first quarter, 0.5 full, 0.75 last quarter.
    double illuminated;    // Fraction of the disc lit, 0..1.
    double age_days;       // Days since the last new moon.
    const char *name;
    moon_event_t next_event[4];
    time_t next_time[4];   // The next four principal phases after the given time.
} moon_t;

void moon_compute(time_t now, moon_t *out);
const char *moon_event_name(moon_event_t);
