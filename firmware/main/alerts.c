#include "alerts.h"

#include <string.h>
#include "cJSON.h"

void alerts_parse(const char *json, alerts_t *out)
{
    memset(out, 0, sizeof(*out));
    cJSON *root = cJSON_Parse(json);
    const cJSON *features = cJSON_GetObjectItemCaseSensitive(root, "features");
    if (cJSON_IsArray(features)) {
        out->checked = true;
        const cJSON *feature;
        cJSON_ArrayForEach(feature, features) {
            const cJSON *properties = cJSON_GetObjectItemCaseSensitive(feature, "properties");
            const cJSON *event = cJSON_GetObjectItemCaseSensitive(properties, "event");
            if (!cJSON_IsString(event) || out->count == ALERT_MAX) continue;
            bool seen = false;
            for (int i = 0; i < out->count; i++) seen |= !strcmp(out->event[i], event->valuestring);
            if (!seen) strncpy(out->event[out->count++], event->valuestring, sizeof(out->event[0]) - 1);
        }
    }
    cJSON_Delete(root);
}
