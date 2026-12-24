// Major annual meteor showers, calculated rather than fetched. A shower peaks when the Earth
// reaches the same point of its orbit each year, given as the sun's ecliptic longitude
// (J2000). Longitudes and rates: International Meteor Organization working list, 2026-2027
// Meteor Shower Calendars. Left out: daytime, far-southern and minor (under 10 an hour) ones.
#include "meteors.h"

#include <math.h>
#include "moon.h"

#define RADIANS(d) ((d) * 3.14159265358979323846 / 180.0)
#define DEGREES_PER_DAY 0.98564736

static const struct {
    const char *name;
    double longitude;
    int rate;
} showers[] = {
    {"Quadrantids", 283.15, 80}, {"Lyrids", 32.32, 18},     {"Eta Aquariids", 45.5, 50},
    {"Delta Aquariids", 128, 25}, {"Perseids", 140.0, 100}, {"Orionids", 208, 20},
    {"Leonids", 235.27, 15},     {"Geminids", 262.2, 150},  {"Ursids", 270.7, 10},
};

// Low-precision solar position (Astronomical Almanac), good to about 0.01 degree: 15 minutes.
static double sun_longitude(double unix_seconds)
{
    double n = unix_seconds / 86400.0 + 2440587.5 - 2451545.0;
    double g = RADIANS(357.528 + 0.9856003 * n);
    double of_date = 280.460 + 0.9856474 * n + 1.915 * sin(g) + 0.020 * sin(2 * g);
    return of_date - 3.82394e-5 * n;  // Precession back to J2000
}

// When the sun is at this longitude, within half a year of the given time.
static time_t time_of(double longitude, time_t near)
{
    double t = (double)near;
    for (int i = 0; i < 6; i++) t += remainder(longitude - sun_longitude(t), 360.0) / DEGREES_PER_DAY * 86400.0;
    return (time_t)llround(t);
}

void meteors_next(time_t now, int utc_offset, meteor_shower_t *out)
{
    long today = (long)floor((double)(now + utc_offset) / 86400.0);
    out->name = NULL;
    for (unsigned i = 0; i < sizeof(showers) / sizeof(showers[0]); i++)
        for (int year = 0; year < 2; year++) {
            time_t peak = time_of(showers[i].longitude, now + year * 31558150LL);
            // A peak from noon to noon belongs to the night that starts on the first day.
            long evening = (long)floor((double)(peak + utc_offset - 43200) / 86400.0);
            if (evening < today || (out->name && peak >= out->peak)) continue;
            out->name = showers[i].name;
            out->rate = showers[i].rate;
            out->peak = peak;
            out->evening = (time_t)evening * 86400 + 43200 - utc_offset;
        }
    moon_t moon;
    moon_compute(out->evening + 43200, &moon);
    out->moon_lit = moon.illuminated;
}
