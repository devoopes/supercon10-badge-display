// A Great Lake: its water temperature, and the highest waves over the next days.
// Options: latitude and longitude of a point on the water, and name (for the screen).
//
// Waves: Open-Meteo's marine forecast. Checked against four buoys near Chicago, June to November 2026: usually
// within half a foot, and a little low. So the screen shows whole feet, as a range.
// Water: NOAA's daily satellite analysis (GLSEA), usually two days old. Within 1 F of the Chicago buoy on average.
#include "extra.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

enum { WAVES, WATER, PARTS, DAYS = 7, ROUGH_FEET = 4 };  // Small craft advisories start at about 4 feet.

typedef struct {
    time_t day[DAYS];
    time_t water_at;     // 0 if unknown
    float highest[DAYS]; // Feet; NAN if unknown
    float water;         // Fahrenheit
    bool waves_known;
} lake_t;
_Static_assert(sizeof(lake_t) <= EXTRA_BYTES, "make EXTRA_BYTES larger");

static bool url(int part, char *out, size_t size, const option_t *options, time_t now)
{
    const char *latitude = option(options, "latitude"), *longitude = option(options, "longitude");
    if (part == WAVES)
        snprintf(out, size, "https://marine-api.open-meteo.com/v1/marine?latitude=%s&longitude=%s&daily=wave_height_max"
                 "&length_unit=imperial&timezone=auto&timeformat=unixtime&forecast_days=%d", latitude, longitude, DAYS);
    if (part == WATER)
        snprintf(out, size, "https://apps.glerl.noaa.gov/erddap/griddap/GLSEA_ACSPO_GCS.csv"
                 "?sst%%5B(last)%%5D%%5B(%s)%%5D%%5B(%s)%%5D", latitude, longitude);
    return part < PARTS;
}

static bool read_waves(const char *reply, lake_t *lake)
{
    cJSON *root = cJSON_Parse(reply);
    const cJSON *daily = cJSON_GetObjectItemCaseSensitive(root, "daily");
    const cJSON *days = cJSON_GetObjectItemCaseSensitive(daily, "time"), *feet = cJSON_GetObjectItemCaseSensitive(daily, "wave_height_max");
    bool ok = cJSON_GetArraySize(days) == DAYS && cJSON_GetArraySize(feet) == DAYS;
    for (int i = 0; ok && i < DAYS; i++) {
        const cJSON *day = cJSON_GetArrayItem(days, i), *high = cJSON_GetArrayItem(feet, i);
        ok = cJSON_IsNumber(day);
        if (!ok) break;
        lake->day[i] = (time_t)day->valuedouble;
        lake->highest[i] = cJSON_IsNumber(high) ? (float)high->valuedouble : NAN;
    }
    cJSON_Delete(root);
    return lake->waves_known = ok;
}

// Two lines of headings, then "2026-12-27T12:00:00Z,41.90,-87.55,5.53" in Celsius. "NaN" on land.
static bool read_water(const char *reply, time_t now, lake_t *lake)
{
    if (strncmp(reply, "time,latitude,longitude,sst", 27)) return false;
    const char *line = strchr(reply, '\n');
    line = line ? strchr(line + 1, '\n') : NULL;
    if (!line) return false;
    time_t at = utc_time(++line);
    for (int i = 0; line && i < 3; i++) line = strchr(line, ',') ? strchr(line, ',') + 1 : NULL;
    if (!line || !at || now - at > 10 * 86400) return false;
    char *end;
    float celsius = strtof(line, &end);
    if (end == line || !(celsius > -3 && celsius < 40)) return false;
    lake->water = celsius * 9 / 5 + 32;
    lake->water_at = at;
    return true;
}

static bool read(int part, const char *reply, time_t now, void *data)
{
    return part == WAVES ? read_waves(reply, data) : read_water(reply, now, data);
}

static void waves_text(char *out, size_t size, float feet)
{
    if (isnan(feet)) strcpy(out, "--");
    else if (feet < 1) strcpy(out, "Under 1 ft");
    else snprintf(out, size, "%d-%d ft", (int)feet, (int)feet + 1);
}

static void row(canvas_t *cv, int x, int y, int right, const char *label, const char *text, int ink)
{
    canvas_text(cv, x, y, label, &font_r15, ink, ALIGN_LEFT);
    canvas_text(cv, right, y - 1, text, &font_b17, ink, ALIGN_RIGHT);
}

static void draw(canvas_t *cv, int x, int y, int right, const weather_t *w, const option_t *options, time_t now)
{
    static const lake_t nothing;
    const lake_t *lake = w->extra_known ? (const lake_t *)w->extra : &nothing;
    char text[32], label[48] = "Water", day[16];
    snprintf(text, sizeof(text), "%s", option(options, "name"));
    for (char *s = text; *s; s++) if (*s >= 'a' && *s <= 'z') *s -= 'a' - 'A';
    canvas_text(cv, x, y, text, &font_b14, INK_BLACK, ALIGN_LEFT);
    struct tm t = local(w, lake->water_at);
    if (lake->water_at) strftime(label, sizeof(label), "Water on %a %b %d", &t);
    value(text, sizeof(text), lake->water_at ? lake->water : NAN, DEG, 0);
    row(cv, x, y + 24, right, label, text, INK_BLACK);
    if (!lake->waves_known) {
        row(cv, x, y + 47, right, "Wave forecast unavailable", "", INK_BLACK);
        return;
    }
    // Today, tomorrow, and the roughest day after that.
    int days[] = {0, 1, 2};
    for (int i = 3; i < DAYS; i++) if (!(lake->highest[i] <= lake->highest[days[2]]) && !isnan(lake->highest[i])) days[2] = i;
    for (int i = 0; i < 3; i++) {
        float feet = lake->highest[days[i]];
        t = local(w, lake->day[days[i]]);
        strftime(day, sizeof(day), "%a %b %d", &t);
        snprintf(label, sizeof(label), "%s%s", i == 2 ? "Highest after: " : i ? "Waves tomorrow" : "Waves today", i == 2 ? day : "");
        waves_text(text, sizeof(text), feet);
        row(cv, x, y + 47 + i * 23, right, label, text, feet >= ROUGH_FEET ? INK_RED : INK_BLACK);
    }
}

const extra_t extra_lake = {url, read, draw};
