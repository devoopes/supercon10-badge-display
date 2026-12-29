// A Great Lake: its water temperature or ice, and the highest waves over the next days.
// Options: latitude and longitude of a point on the water, and name (for the screen).
//
// Waves: Open-Meteo's marine forecast. Checked against four buoys near Chicago, June to November 2026: usually
// within half a foot, and a little low. So the screen shows whole feet, as a range.
// Water: NOAA's daily satellite analysis (GLSEA), usually two days old. Within 1 F of the Chicago buoy on average.
// Ice: NOAA's daily ice cover, just as old. Needed because the wave forecast ignores ice: in the winter of 2026 it
// gave waves of 2 feet in Green Bay under 100% ice. So with this much ice, waves aren't shown.
#include "extra.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

enum { WAVES, WATER, ICE, PARTS, DAYS = 7, ICE_SHOWN = 10, ICE_NO_WAVES = 50, ROUGH_FEET = 4 };  // Small craft advisories start at about 4 feet.

typedef struct {
    time_t day[DAYS];
    time_t water_at, ice_at;  // 0 if unknown
    float highest[DAYS]; // Feet; NAN if unknown
    float celsius, ice;  // The water, and percent covered
    bool waves_known;
} lake_t;
_Static_assert(sizeof(lake_t) <= EXTRA_BYTES, "make EXTRA_BYTES larger");

static bool url(int part, char *out, size_t size, const option_t *options, time_t now)
{
    const char *latitude = option(options, "latitude"), *longitude = option(options, "longitude");
    if (part == WAVES)
        snprintf(out, size, "https://marine-api.open-meteo.com/v1/marine?latitude=%s&longitude=%s&daily=wave_height_max"
                 "&length_unit=imperial&timezone=auto&timeformat=unixtime&forecast_days=%d", latitude, longitude, DAYS);
    else
        snprintf(out, size, "https://apps.glerl.noaa.gov/erddap/griddap/%s%%5B(last)%%5D%%5B(%s)%%5D%%5B(%s)%%5D",
                 part == ICE ? "GL_Ice_Concentration_GCS.csv?ice_concentration" : "GLSEA_ACSPO_GCS.csv?sst", latitude, longitude);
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

// Two lines of headings, then "2026-12-27T12:00:00Z,41.90,-87.55,5.53". "NaN" on land. name is the last heading.
static bool read_noaa(const char *reply, const char *name, float low, float high, time_t now, time_t *at, float *value)
{
    char heading[64];
    int length = snprintf(heading, sizeof(heading), "time,latitude,longitude,%s", name);
    if (strncmp(reply, heading, length)) return false;
    const char *line = strchr(reply, '\n');
    line = line ? strchr(line + 1, '\n') : NULL;
    if (!line) return false;
    time_t day = utc_time(++line);
    for (int i = 0; line && i < 3; i++) line = strchr(line, ',') ? strchr(line, ',') + 1 : NULL;
    if (!line || !day || now - day > 10 * 86400) return false;
    char *end;
    float number = strtof(line, &end);
    if (end == line || !(number >= low && number <= high)) return false;
    *value = number;
    *at = day;
    return true;
}

static bool read(int part, const char *reply, time_t now, void *data)
{
    lake_t *lake = data;
    if (part == WAVES) return read_waves(reply, lake);
    if (part == ICE) return read_noaa(reply, "ice_concentration", 0, 101, now, &lake->ice_at, &lake->ice);
    return read_noaa(reply, "sst", -3, 40, now, &lake->water_at, &lake->celsius);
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
    bool icy = lake->ice_at && lake->ice >= ICE_SHOWN;
    struct tm t = local(w, icy ? lake->ice_at : lake->water_at);
    if (icy) strftime(label, sizeof(label), "Ice cover on %a %b %d", &t);
    else if (lake->water_at) strftime(label, sizeof(label), "Water on %a %b %d", &t);
    if (icy) snprintf(text, sizeof(text), "%.0f%%", (double)fminf(lake->ice, 100));
    else value(text, sizeof(text), lake->water_at ? lake->celsius * 9 / 5 + 32 : NAN, DEG, 0);
    row(cv, x, y + 24, right, label, text, INK_BLACK);
    // NOAA sets the water to 0.2 C where there's ice, which helps if the ice itself couldn't be read.
    if (icy ? lake->ice >= ICE_NO_WAVES : !lake->ice_at && lake->water_at && lake->celsius < 0.3f) {
        row(cv, x, y + 47, right, icy ? "Mostly ice, so no wave forecast" : "Ice likely, so no wave forecast", "", INK_BLACK);
        return;
    }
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
