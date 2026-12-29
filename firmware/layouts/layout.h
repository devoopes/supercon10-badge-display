#pragma once
// Layouts: how a screen is arranged. One .c file per layout in this folder, chosen by a badge's
// "layout" in config.yaml. CONTRIBUTING.md explains how to add one.
#include <stdbool.h>
#include <stddef.h>
#include "render.h"

struct layout {
    // Draws everything on a cleared canvas. alerts: home, then each region.
    void (*draw)(canvas_t *, const weather_t *, const status_t *, const alerts_t *alerts, time_t now,
                 const dashboard_info_t *);
    bool air;  // Shows air quality, which takes the badge one more download.
    bool extra;  // Shows the place's extra (see extras/), which may take a download too.
};

// Shared pieces, in render.c --------------------------------------------------------------------
void outline(canvas_t *, int x0, int y0, int x1, int y1, int width, int ink);
void rule(canvas_t *, int y);
void wrapped(canvas_t *, int x, int y, int width, int line_height, int max_lines, const char *s, const font_t *, int ink);
void battery(canvas_t *, int right, int supply_mv);
void icon(canvas_t *, int cx, int cy, int size, int code, int is_day);  // For a weather code
void snowflake(canvas_t *, int cx, int cy, int size, int width, int ink);
void moon_disc(canvas_t *, int cx, int cy, int r, double phase);
void footer(canvas_t *, const dashboard_info_t *);

void value(char *out, size_t size, float number, const char *suffix, int places);  // "--" if unknown
struct tm local(const weather_t *, time_t);
void clock_text(char *out, size_t size, const struct tm *);  // "9:05am"
void hour_text(char *out, size_t size, const struct tm *);   // "9a"

// What deserves attention: the same rules in every layout.
typedef enum { SNOW_NONE, SNOW_POSSIBLE, SNOW_FORECAST } snow_t;
bool hot(float temperature, const dashboard_info_t *);
bool gusty(float gusts, const dashboard_info_t *);
bool heavy_hour(float inches);
bool heavy_day(const weather_t *, int day);
bool snow_weather(const weather_t *);  // Cold enough for snow in the next 24 hours, or unknown
snow_t snow_on(const weather_t *, int day);
snow_t snow_days(const weather_t *, char *out, size_t size);
bool day_amount(char *out, size_t size, const weather_t *, int day, const dashboard_info_t *);
bool alert_text(char *out, size_t size, const weather_t *, const alerts_t *home, const dashboard_info_t *);
const font_t *alert_names(char *out, size_t size, const alerts_t *, int room);
