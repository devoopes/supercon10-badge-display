#pragma once
#include <stdbool.h>

#define ALERT_MAX 4

// Active National Weather Service alerts for one point (api.weather.gov).
typedef struct {
    bool checked;           // A valid reply was received; count may be zero.
    int count;
    char event[ALERT_MAX][48];  // e.g. "Wind Advisory", duplicates removed.
} alerts_t;

#define ALERTS_HOST "https://api.weather.gov"
#define ALERTS_PATH_FORMAT "/alerts/active?point=%s"

void alerts_parse(const char *json, alerts_t *out);
