// The next four high and low tides, from NOAA's predictions.
// Options: station (NOAA's ID, "9410840") and name (for the screen).
#include "extra.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

#define TIDES 4

typedef struct {
    time_t at;
    float feet;  // Above the average of each day's lower low tide, like printed tide tables.
    bool high;
} tide_t;
_Static_assert(TIDES * sizeof(tide_t) <= EXTRA_BYTES, "make EXTRA_BYTES larger");

// Three days, in UTC.
static bool url(int part, char *out, size_t size, const option_t *options, time_t now)
{
    if (part) return false;
    struct tm t;
    char day[16];
    gmtime_r(&now, &t);
    strftime(day, sizeof(day), "%Y%m%d", &t);
    snprintf(out, size, "https://api.tidesandcurrents.noaa.gov/api/prod/datagetter?product=predictions&interval=hilo"
             "&datum=MLLW&units=english&time_zone=gmt&format=json&station=%s&begin_date=%s&range=72", option(options, "station"), day);
    return true;
}

static bool read(int part, const char *reply, time_t now, void *data)
{
    tide_t *out = data;
    cJSON *root = cJSON_Parse(reply);
    int count = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(root, "predictions")) {
        const cJSON *at = cJSON_GetObjectItemCaseSensitive(item, "t"), *feet = cJSON_GetObjectItemCaseSensitive(item, "v"),
                    *type = cJSON_GetObjectItemCaseSensitive(item, "type");
        if (!cJSON_IsString(at) || !cJSON_IsString(feet) || !cJSON_IsString(type)) break;
        char *end;
        tide_t tide = {utc_time(at->valuestring), strtof(feet->valuestring, &end), type->valuestring[0] == 'H'};
        if (!tide.at || end == feet->valuestring) break;
        if (tide.at > now && count < TIDES) out[count++] = tide;
    }
    cJSON_Delete(root);
    return count == TIDES;
}

static void draw(canvas_t *cv, int x, int y, int right, const weather_t *w, const option_t *options, time_t now)
{
    char text[48], clock[16];
    canvas_text(cv, x, y, "TIDES", &font_b14, INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, right, y + 2, option(options, "name"), &font_r12, INK_BLACK, ALIGN_RIGHT);
    if (!w->extra_known) {
        canvas_text(cv, x, y + 26, "Tide times unavailable", &font_r15, INK_BLACK, ALIGN_LEFT);
        return;
    }
    struct tm today = local(w, now);
    const tide_t *tide = (const tide_t *)w->extra;
    y += 23;
    for (int i = 0; i < TIDES; i++, tide++, y += 23) {
        const font_t *font = tide->high ? &font_b17 : &font_r17;
        for (int k = 0; k < 7; k++) {  // Up for high, down for low.
            int row = y + (tide->high ? 6 + k : 12 - k);
            canvas_fill(cv, x + 7 - k, row, x + 7 + k, row, INK_BLACK);
        }
        canvas_text(cv, x + 24, y, tide->high ? "High" : "Low", font, INK_BLACK, ALIGN_LEFT);
        struct tm t = local(w, tide->at);
        clock_text(clock, sizeof(clock), &t);
        *text = 0;
        if (t.tm_yday != today.tm_yday) strftime(text, sizeof(text), "%a ", &t);
        strcat(text, clock);
        canvas_text(cv, right - 90, y, text, font, INK_BLACK, ALIGN_RIGHT);
        value(text, sizeof(text), tide->feet, " ft", 1);
        canvas_text(cv, right, y, text, font, INK_BLACK, ALIGN_RIGHT);
    }
}

const extra_t extra_tides = {url, read, draw};
