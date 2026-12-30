// Chicago 'L' alerts, from the CTA Customer Alerts API.
// Options: routes ("Red,Brn,P") and optionally stations (map IDs, "40380,40260").
#include "source.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

#define MAX_ENTRIES 12
typedef struct { bool local, major, minor; int score; char text[320]; } entry_t;

static const char *str(const cJSON *o, const char *k)
{
    const cJSON *i = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(i) ? i->valuestring : "";
}

// "Red,Brn,P" -> "No Red, Brown or Purple Line alerts right now."
static void no_alerts(status_t *out, const char *routes)
{
    static const struct { const char *id, *name; } lines[] = {{"Red", "Red"}, {"Blue", "Blue"}, {"Brn", "Brown"},
        {"G", "Green"}, {"Org", "Orange"}, {"P", "Purple"}, {"Pink", "Pink"}, {"Y", "Yellow"}};
    char text[120] = "No ";
    for (const char *p = routes; *p;) {
        size_t n = strcspn(p, ","), used = strlen(text);
        bool last = !p[n];
        for (unsigned i = 0; i < sizeof(lines) / sizeof(lines[0]); i++)
            if (strlen(lines[i].id) == n && !strncmp(p, lines[i].id, n))
                snprintf(text + used, sizeof(text) - used, "%s%s", p == routes ? "" : last ? " or " : ", ", lines[i].name);
        p += n + !last;
    }
    size_t used = strlen(text);
    snprintf(text + used, sizeof(text) - used, " Line alerts right now.");
    source_add(out, text);
}

static int compare(const void *a, const void *b)
{
    const entry_t *x = a, *y = b;
    if (x->minor != y->minor) return x->minor ? 1 : -1;
    if (x->local != y->local) return x->local ? -1 : 1;
    return y->score - x->score;
}

static void parse(char *reply, const option_t *options, time_t now, status_t *out)
{
    (void)now;
    const char *routes = option(options, "routes"), *stations = option(options, "stations");
    cJSON *root = cJSON_Parse(reply);
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(root, "CTAAlerts"), "Alert");
    const char *error = str(cJSON_GetObjectItemCaseSensitive(root, "CTAAlerts"), "ErrorCode");
    bool any = cJSON_IsObject(list) || cJSON_GetArraySize(list) > 0;
    if (!any && strcmp(error, "0") && strcmp(error, "50")) {  // 50: no alerts match.
        cJSON_Delete(root);
        return;
    }
    static entry_t entries[MAX_ENTRIES + 1];  // One spare, to drop the least important when full.
    int count = 0;
    const cJSON *alert;
    // A single alert isn't wrapped in an array, so step through by hand.
    for (alert = cJSON_IsArray(list) ? list->child : list; alert; alert = cJSON_IsArray(list) ? alert->next : NULL) {
        const cJSON *services = cJSON_GetObjectItemCaseSensitive(
            cJSON_GetObjectItemCaseSensitive(alert, "ImpactedService"), "Service");
        bool on_route = false, local = false;
        const cJSON *svc;
        if (cJSON_IsObject(services)) {  // A single service isn't wrapped in an array.
            on_route = !strcmp(str(services, "ServiceType"), "R") && in_list(routes, str(services, "ServiceId"));
            local = !strcmp(str(services, "ServiceType"), "T") && in_list(stations, str(services, "ServiceId"));
        } else cJSON_ArrayForEach(svc, services) {
            const char *type = str(svc, "ServiceType"), *id = str(svc, "ServiceId");
            if (!strcmp(type, "R") && in_list(routes, id)) on_route = true;
            if (!strcmp(type, "T") && in_list(stations, id)) local = true;
        }
        if (!on_route && !local) continue;
        int score = atoi(str(alert, "SeverityScore"));
        bool major = !strcmp(str(alert, "MajorAlert"), "1") || score >= 70;
        bool elevator = !strcmp(str(alert, "Impact"), "Elevator Status");
        // Away from our stations, only real service problems count; elevators and notes elsewhere don't.
        if (!local && (elevator || score < 35) && !major) continue;
        entry_t *e = &entries[count++];
        e->local = local;
        e->major = major;
        e->minor = elevator || score < 35;
        e->score = score;
        char headline[100], description[200];
        tidy(headline, sizeof(headline), str(alert, "Headline"));
        tidy(description, sizeof(description), str(alert, "ShortDescription"));
        first_sentence(description);
        snprintf(e->text, sizeof(e->text), "%s: %s", headline, description);
        if (count > MAX_ENTRIES) qsort(entries, count--, sizeof(entries[0]), compare);
    }
    cJSON_Delete(root);
    qsort(entries, count, sizeof(entries[0]), compare);
    int serious = 0, local_serious = 0, majors = 0;
    for (int i = 0; i < count; i++) {
        source_add(out, entries[i].text);
        if (entries[i].minor) continue;
        serious++;
        local_serious += entries[i].local;
        majors += entries[i].major;
    }
    if (majors) source_set(out, STATUS_SEVERE, "MAJOR DELAYS OR SUSPENSION");
    else if (local_serious) source_set(out, STATUS_ALERT, "SERVICE CHANGE AT A LOCAL STATION");
    else if (serious) source_set(out, STATUS_ALERT, "%d SERVICE DISRUPTION%s ON THE LINES", serious, serious == 1 ? "" : "S");
    else if (count) source_set(out, STATUS_MINOR, "NO MAJOR DISRUPTIONS");
    else {
        source_set(out, STATUS_CLEAR, "NO DISRUPTIONS REPORTED");
        no_alerts(out, routes);
    }
}

const source_t source_cta = {"CTA service alerts", "CTA", "CTA alerts active now", parse, SOURCE_TRAIN, false};
