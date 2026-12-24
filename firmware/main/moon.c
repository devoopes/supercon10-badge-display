// Moon phases from John Walker's public-domain moontool (truephase), which uses
// Meeus-style periodic corrections; principal phases are accurate to minutes.
#include "moon.h"

#include <math.h>

#define SYNODIC_MONTH 29.53058868
#define TORAD(d) ((d) * 3.14159265358979323846 / 180.0)
#define DSIN(d) sin(TORAD(d))
#define DCOS(d) cos(TORAD(d))

static double julian(time_t t) { return t / 86400.0 + 2440587.5; }
static time_t unix_time(double jd) { return (time_t)llround((jd - 2440587.5) * 86400.0); }

static double true_phase(double k, double phase)
{
    k += phase;
    double t = k / 1236.85, t2 = t * t, t3 = t2 * t;
    double pt = 2415020.75933 + SYNODIC_MONTH * k + 0.0001178 * t2 - 0.000000155 * t3 +
                0.00033 * DSIN(166.56 + 132.87 * t - 0.009173 * t2);
    double m = 359.2242 + 29.10535608 * k - 0.0000333 * t2 - 0.00000347 * t3;
    double mp = 306.0253 + 385.81691806 * k + 0.0107306 * t2 + 0.00001236 * t3;
    double f = 21.2964 + 390.67050646 * k - 0.0016528 * t2 - 0.00000239 * t3;
    if (phase < 0.01 || fabs(phase - 0.5) < 0.01) {
        pt += (0.1734 - 0.000393 * t) * DSIN(m) + 0.0021 * DSIN(2 * m) - 0.4068 * DSIN(mp) +
              0.0161 * DSIN(2 * mp) - 0.0004 * DSIN(3 * mp) + 0.0104 * DSIN(2 * f) -
              0.0051 * DSIN(m + mp) - 0.0074 * DSIN(m - mp) + 0.0004 * DSIN(2 * f + m) -
              0.0004 * DSIN(2 * f - m) - 0.0006 * DSIN(2 * f + mp) + 0.0010 * DSIN(2 * f - mp) +
              0.0005 * DSIN(m + 2 * mp);
    } else {
        pt += (0.1721 - 0.0004 * t) * DSIN(m) + 0.0021 * DSIN(2 * m) - 0.6280 * DSIN(mp) +
              0.0089 * DSIN(2 * mp) - 0.0004 * DSIN(3 * mp) + 0.0079 * DSIN(2 * f) -
              0.0119 * DSIN(m + mp) - 0.0047 * DSIN(m - mp) + 0.0003 * DSIN(2 * f + m) -
              0.0004 * DSIN(2 * f - m) - 0.0006 * DSIN(2 * f + mp) + 0.0021 * DSIN(2 * f - mp) +
              0.0003 * DSIN(m + 2 * mp) + 0.0004 * DSIN(m - 2 * mp) - 0.0003 * DSIN(2 * m + mp);
        double w = 0.0028 - 0.0004 * DCOS(m) + 0.0003 * DCOS(mp);
        pt += phase < 0.5 ? w : -w;
    }
    return pt;
}

const char *moon_event_name(moon_event_t event)
{
    static const char *names[] = {"New moon", "First quarter", "Full moon", "Last quarter"};
    return names[event];
}

void moon_compute(time_t now, moon_t *out)
{
    double jd = julian(now);
    double k = floor((jd - 2415020.75933) / SYNODIC_MONTH) - 1;
    // Find the new moons around now, then the next four principal phases.
    double previous_new = true_phase(k, 0), next_new = true_phase(k + 1, 0);
    while (next_new <= jd) { k += 1; previous_new = next_new; next_new = true_phase(k + 1, 0); }
    out->age_days = jd - previous_new;
    out->phase = out->age_days / (next_new - previous_new);
    out->illuminated = (1 - cos(2 * 3.14159265358979323846 * out->phase)) / 2;
    int found = 0;
    for (double lunation = k; found < 4; lunation += 1)
        for (int quarter = 0; quarter < 4 && found < 4; quarter++) {
            double when = true_phase(lunation, quarter / 4.0);
            if (when > jd) {
                out->next_event[found] = (moon_event_t)quarter;
                out->next_time[found++] = unix_time(when);
            }
        }
    // Name a principal phase only within a day of it; otherwise the span between.
    static const char *spans[] = {"Waxing crescent", "Waxing gibbous", "Waning gibbous", "Waning crescent"};
    out->name = spans[(int)(out->phase * 4) & 3];
    for (int quarter = 0; quarter <= 4; quarter++) {
        double when = true_phase(k, quarter / 4.0);
        if (quarter == 4) when = next_new;
        if (fabs(when - jd) < 1.0) out->name = moon_event_name((moon_event_t)(quarter & 3));
    }
}
