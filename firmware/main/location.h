#pragma once
#include <stdbool.h>
#include "source.h"
#include "weather.h"

typedef struct extra extra_t;  // See extras/extra.h

// Everything that differs between the screens a badge can show. badge-config writes these from
// config.yaml at the start of each build, into the build folder.
typedef struct {
    const char *id;                         // The place's name in config.yaml, e.g. "lakeside"
    const char *name, *detail;              // Header, e.g. "LAKESIDE, CA"
    // Home first, then each regional point, comma-separated, in the same order everywhere.
    // Elevations (meters) make the model forecast for that height, e.g. a pass summit.
    const char *latitudes, *longitudes, *elevations;
    const char *region_names[WEATHER_REGIONS], *region_details[WEATHER_REGIONS];
    // National Weather Service alert points ("lat,lon"), home then regions; NULL to skip.
    const char *alert_points[1 + WEATHER_REGIONS];
    const extra_t *extra;        // What the corner of the screen shows: see extras/
    const option_t *extra_options;
    const low_model_t *low_model;           // Its own correction for overnight lows; NULL if none
    float heat_f;    // Temperatures at or above this are red.
    float gust_mph;  // Forecast gusts at or above this are red; 0 turns gust warnings off.
    // The status box at the bottom: see sources/.
    const source_t *source;
    const option_t *options;     // The source's settings for this place
    const char *status_url;
    const char *status_label;    // Box heading, e.g. "SR-1 BIG SUR"
    const char *status_phone;    // Shown so people can call and check
    const char *credits;         // Footer data credits
} location_t;
