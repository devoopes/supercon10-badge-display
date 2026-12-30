// LA Metro rail alerts: the JSON behind metro.net's alerts page (GTFS-realtime style, undocumented).
// Options: line (route ID, "801") and optionally stops (the start of each stop ID, "80139,80138").
#include "source.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

#define MAX_ENTRIES 12
#define WINDOW_SECONDS (48 * 3600)  // Alerts active now or starting within this window.

typedef struct {
    bool at_stop, now, minor, no_service;
    time_t start;
    char text[320];  // "AT YOUR STATION - " + header (80) + ": " + description (200)
} entry_t;

static double number(const cJSON *object, const char *key)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsNumber(item) ? item->valuedouble : 0;
}

static const char *string(const cJSON *object, const char *key)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsString(item) ? item->valuestring : "";
}

static int compare(const void *a, const void *b)
{
    const entry_t *x = a, *y = b;
    if (x->at_stop != y->at_stop) return x->at_stop ? -1 : 1;
    if (x->minor != y->minor) return x->minor ? 1 : -1;
    if (x->now != y->now) return x->now ? -1 : 1;
    return x->start < y->start ? -1 : x->start > y->start;
}

static void parse(char *reply, const option_t *options, time_t now, status_t *out)
{
    const char *route = option(options, "line"), *stops = option(options, "stops");
    const char *station = strchr(stops, ',') ? "A LOCAL STATION" : "YOUR STATION";
    cJSON *root = cJSON_Parse(reply);
    if (!cJSON_IsArray(root)) {
        cJSON_Delete(root);
        return;
    }
    static entry_t entries[MAX_ENTRIES + 1];  // One spare, to drop the least important when full.
    int count = 0;
    const cJSON *alert;
    cJSON_ArrayForEach(alert, root) {
        const cJSON *entities = cJSON_GetObjectItemCaseSensitive(alert, "informedEntities");
        bool on_route = false, at_stop = false;
        const cJSON *entity;
        cJSON_ArrayForEach(entity, entities) {
            if (strcmp(string(entity, "routeId"), route)) continue;
            on_route = true;
            const char *stop = string(entity, "stopId");
            if (*stop)
                for (const char *p = stops; *p;) {
                    size_t n = strcspn(p, ",");
                    if (!strncmp(stop, p, n)) at_stop = true;
                    p += n + (p[n] == ',');
                }
        }
        if (!on_route) continue;
        const cJSON *period = cJSON_GetObjectItemCaseSensitive(alert, "activePeriod");
        time_t start = (time_t)number(period, "start"), end = (time_t)number(period, "end");
        if ((end && end <= now) || start >= now + WINDOW_SECONDS) continue;
        const char *effect = string(alert, "effect");
        bool minor = !strcmp(effect, "ACCESSIBILITY_ISSUE");
        if (minor && !at_stop) continue;  // Elevators and escalators elsewhere don't matter here.
        entry_t *e = &entries[count++];
        e->at_stop = at_stop;
        e->now = start <= now;
        e->minor = minor;
        e->no_service = !strcmp(effect, "NO_SERVICE");
        e->start = start;
        char header[80], description[200];
        tidy(header, sizeof(header), string(alert, "headerText"));
        tidy(description, sizeof(description), string(alert, "descriptionText"));
        first_sentence(description);  // So the box fits more than one alert.
        snprintf(e->text, sizeof(e->text), "%s%s%s%s: %s", at_stop ? "AT " : "", at_stop ? station : "",
                 at_stop ? " - " : "", header, description);
        if (count > MAX_ENTRIES) qsort(entries, count--, sizeof(entries[0]), compare);
    }
    cJSON_Delete(root);
    qsort(entries, count, sizeof(entries[0]), compare);

    int major = 0, at_stop_major = 0, no_service = 0, no_service_at_stop = 0;
    for (int i = 0; i < count; i++) {
        if (entries[i].minor) continue;
        major++;
        at_stop_major += entries[i].at_stop;
        no_service += entries[i].no_service;
        no_service_at_stop += entries[i].no_service && entries[i].at_stop;
        source_add(out, entries[i].text);
    }
    if (!major)
        for (int i = 0; i < count; i++) source_add(out, entries[i].text);
    if (no_service_at_stop) source_set(out, STATUS_SEVERE, "NO SERVICE AT %s", station);
    else if (no_service) source_set(out, STATUS_SEVERE, "NO SERVICE ON PART OF THE LINE");
    else if (at_stop_major) source_set(out, STATUS_MINOR, "SERVICE CHANGE AT %s", station);  // Trains still run: black.
    else if (major) source_set(out, STATUS_MINOR, "%d SERVICE DISRUPTION%s ON THE LINE", major, major == 1 ? "" : "S");
    else if (count) source_set(out, STATUS_MINOR, "NO MAJOR DISRUPTIONS");
    else {
        source_set(out, STATUS_CLEAR, "NO DISRUPTIONS REPORTED");
        source_add(out, "No service alerts on this line now or in the next 48 hours.");
    }
}

const source_t source_la_metro = {"Metro service alerts", "Metro", "alerts active now or starting within 48 hours", parse, SOURCE_TRAIN, false};
