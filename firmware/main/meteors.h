#pragma once
#include <time.h>

typedef struct {
    const char *name;
    int rate;           // Meteors an hour at the peak under a perfect sky (IMO's ZHR).
    time_t peak;
    time_t evening;     // Local noon of the date whose night is closest to the peak.
    double moon_lit;    // Fraction of the moon lit in the middle of that night.
} meteor_shower_t;

// The next major shower whose peak night starts today or later, local time.
void meteors_next(time_t now, int utc_offset, meteor_shower_t *out);
