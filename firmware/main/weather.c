#include "weather.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

static float number(const cJSON *item)
{
    return cJSON_IsNumber(item) ? (float)item->valuedouble : NAN;
}

static const cJSON *array(const cJSON *group, const char *key, int count)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(group, key);
    return cJSON_IsArray(item) && cJSON_GetArraySize(item) == count ? item : NULL;
}

// Copies count values; null entries become NAN.
static bool floats(const cJSON *group, const char *key, int count, float *out)
{
    const cJSON *values = array(group, key, count);
    if (!values) return false;
    for (int i = 0; i < count; i++) out[i] = number(cJSON_GetArrayItem(values, i));
    return true;
}

static bool integers(const cJSON *group, const char *key, int count, int *out)
{
    float values[WEATHER_HOURS];
    if (!floats(group, key, count, values)) return false;
    for (int i = 0; i < count; i++) out[i] = isnan(values[i]) ? -1 : (int)values[i];
    return true;
}

static bool times(const cJSON *group, const char *key, int count, time_t *out)
{
    const cJSON *values = array(group, key, count);
    if (!values) return false;
    for (int i = 0; i < count; i++) {
        const cJSON *item = cJSON_GetArrayItem(values, i);
        if (!cJSON_IsNumber(item)) return false;
        out[i] = (time_t)item->valuedouble;
    }
    return true;
}

static float daily_first(const cJSON *daily, const char *key)
{
    const cJSON *values = cJSON_GetObjectItemCaseSensitive(daily, key);
    return cJSON_IsArray(values) ? number(cJSON_GetArrayItem(values, 0)) : NAN;
}

static bool parse_home(const cJSON *root, weather_t *out)
{
    const cJSON *offset = cJSON_GetObjectItemCaseSensitive(root, "utc_offset_seconds");
    const cJSON *abbreviation = cJSON_GetObjectItemCaseSensitive(root, "timezone_abbreviation");
    const cJSON *hourly = cJSON_GetObjectItemCaseSensitive(root, "hourly");
    const cJSON *daily = cJSON_GetObjectItemCaseSensitive(root, "daily");
    if (!cJSON_IsNumber(offset) || !cJSON_IsObject(hourly) || !cJSON_IsObject(daily)) return false;
    out->utc_offset = offset->valueint;
    if (cJSON_IsString(abbreviation))
        strncpy(out->timezone_abbreviation, abbreviation->valuestring, sizeof(out->timezone_abbreviation) - 1);
    // Every series must match its time axis exactly; a mismatch would misalign rows.
    const cJSON *hour_times = cJSON_GetObjectItemCaseSensitive(hourly, "time");
    const cJSON *day_times = cJSON_GetObjectItemCaseSensitive(daily, "time");
    if (!cJSON_IsArray(hour_times) || !cJSON_IsArray(day_times)) return false;
    int hours = cJSON_GetArraySize(hour_times), days = WEATHER_DAYS;
    if (hours != WEATHER_HOURS || cJSON_GetArraySize(day_times) != days) return false;
    out->hours = hours;
    // Humidity and wind direction are extras: without them, the rest still counts.
    float humidity[WEATHER_HOURS];
    out->humidity_low = out->humidity_high = NAN;
    if (floats(hourly, "relative_humidity_2m", hours, humidity))
        for (int i = 0; i < hours; i++) {
            out->humidity_low = fminf(out->humidity_low, humidity[i]);  // Both ignore NAN.
            out->humidity_high = fmaxf(out->humidity_high, humidity[i]);
        }
    out->wind_direction = daily_first(daily, "wind_direction_10m_dominant");
    out->air_quality = NAN;
    const struct { const char *key; float *values; } averages[] = {
        {"cloud_cover_mean", out->day_cloud}, {"wind_speed_10m_mean", out->day_wind}, {"dew_point_2m_mean", out->day_dew}};
    for (int i = 0; i < 3; i++)
        if (!floats(daily, averages[i].key, days, averages[i].values))
            for (int d = 0; d < days; d++) averages[i].values[d] = NAN;
    return times(hourly, "time", hours, out->hour_time) &&
           floats(hourly, "temperature_2m", hours, out->hour_temperature) &&
           floats(hourly, "precipitation_probability", hours, out->hour_probability) &&
           floats(hourly, "precipitation", hours, out->hour_precipitation) &&
           floats(hourly, "wind_gusts_10m", hours, out->hour_gusts) &&
           times(daily, "time", days, out->day_time) &&
           times(daily, "sunrise", days, out->sunrise) &&
           times(daily, "sunset", days, out->sunset) &&
           floats(daily, "temperature_2m_max", days, out->day_high) &&
           floats(daily, "temperature_2m_min", days, out->day_low) &&
           floats(daily, "precipitation_probability_max", days, out->day_probability) &&
           floats(daily, "precipitation_sum", days, out->day_precipitation) &&
           floats(daily, "snowfall_sum", days, out->day_snow) &&
           floats(daily, "wind_gusts_10m_max", days, out->day_gusts) &&
           integers(daily, "weather_code", days, out->day_code);
}

bool weather_parse(const char *json, weather_t *out)
{
    memset(out, 0, sizeof(*out));
    cJSON *root = cJSON_Parse(json);
    bool ok = cJSON_IsArray(root) && cJSON_GetArraySize(root) == 1 + WEATHER_REGIONS &&
              parse_home(cJSON_GetArrayItem(root, 0), out);
    for (int i = 0; ok && i < WEATHER_REGIONS; i++) {
        const cJSON *daily = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(root, i + 1), "daily");
        if (!cJSON_IsObject(daily)) { ok = false; break; }
        region_t *r = &out->region[i];
        r->high = daily_first(daily, "temperature_2m_max");
        r->low = daily_first(daily, "temperature_2m_min");
        r->probability = daily_first(daily, "precipitation_probability_max");
        r->snow = daily_first(daily, "snowfall_sum");
        r->gusts = daily_first(daily, "wind_gusts_10m_max");
        float code = daily_first(daily, "weather_code");
        r->code = isnan(code) ? -1 : (int)code;
    }
    cJSON_Delete(root);
    return ok;
}

void correct_lows(weather_t *w, const low_model_t *m)
{
    enum { COLDEST_HOUR = 6 };
    float forecast[WEATHER_DAYS], off[WEATHER_DAYS];
    for (int d = 0; d < WEATHER_DAYS; d++) {
        forecast[d] = w->day_low[d];
        float low = m->base + m->low * forecast[d] + m->cloud * w->day_cloud[d] + m->wind * w->day_wind[d] + m->dew * w->day_dew[d];
        // Anything unknown leaves the forecast as it is. It only ever makes a night colder, and by 15 degrees at most.
        off[d] = isnan(low) || forecast[d] > m->up_to ? 0 : fminf(fmaxf(forecast[d] - low, 0), 15);
        w->day_low[d] -= off[d];
    }
    // The hours follow: the full change at the day's coldest, none at its warmest, and smoothly from one night to the next.
    for (int i = 0; i < w->hours; i++) {
        int d = 0;
        while (d + 1 < WEATHER_DAYS && w->day_time[d + 1] <= w->hour_time[i]) d++;
        float range = w->day_high[d] - forecast[d], t = w->hour_temperature[i];
        if (isnan(t) || !(range >= 1)) continue;
        float nights = ((float)(w->hour_time[i] - w->day_time[d]) / 3600 - COLDEST_HOUR) / 24;  // Since this day's coldest.
        int other = nights < 0 ? d - 1 : d + 1;
        float change = off[d];
        if (other >= 0 && other < WEATHER_DAYS) change += (off[other] - off[d]) * fabsf(nights);
        float share = fminf(fmaxf((w->day_high[d] - t) / range, 0), 1);
        w->hour_temperature[i] = fmaxf(t - change * share, fminf(t, w->day_low[d]));
    }
}

float air_parse(const char *json)
{
    cJSON *root = cJSON_Parse(json);
    const cJSON *values = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(root, "hourly"), "us_aqi");
    float worst = NAN;
    const cJSON *item;
    cJSON_ArrayForEach(item, values) worst = fmaxf(worst, number(item));  // fmaxf ignores NAN.
    cJSON_Delete(root);
    return worst;
}

void tides_url(char *out, size_t size, const char *station, time_t now)
{
    struct tm t;
    char day[16];
    gmtime_r(&now, &t);
    strftime(day, sizeof(day), "%Y%m%d", &t);
    snprintf(out, size, "https://api.tidesandcurrents.noaa.gov/api/prod/datagetter?product=predictions&interval=hilo"
             "&datum=MLLW&units=english&time_zone=gmt&format=json&station=%s&begin_date=%s&range=72", station, day);
}

// "2026-12-29 09:52", in UTC. 0 if it isn't a time.
static time_t utc_time(const char *s)
{
    int year, month, day, hour, minute;
    if (sscanf(s, "%4d-%2d-%2d %2d:%2d", &year, &month, &day, &hour, &minute) != 5) return 0;
    // Days since 1970, counting years from March so that a leap day comes last.
    if (month < 3) { month += 12; year--; }
    long days = 365L * year + year / 4 - year / 100 + year / 400 + (153 * (month - 3) + 2) / 5 + day - 1 - 719468;
    return (time_t)days * 86400 + hour * 3600 + minute * 60;
}

bool tides_parse(const char *json, time_t now, tide_t out[TIDES])
{
    memset(out, 0, TIDES * sizeof(*out));
    cJSON *root = cJSON_Parse(json);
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
    if (count < TIDES) memset(out, 0, TIDES * sizeof(*out));
    return count == TIDES;
}

// The US EPA's names, shortened to fit.
const char *air_description(float index)
{
    if (isnan(index)) return "";
    return index <= 50 ? "Good" : index <= 100 ? "Moderate" : index <= 150 ? "Sensitive" : index <= 200 ? "Unhealthy"
        : index <= 300 ? "Very bad" : "Hazardous";
}

const char *weather_description(int code)
{
    switch (code) {
    case 0: return "Clear";
    case 1: return "Mainly clear";
    case 2: return "Partly cloudy";
    case 3: return "Overcast";
    case 45: case 48: return "Fog";
    case 51: case 53: case 55: return "Drizzle";
    case 56: case 57: return "Freezing drizzle";
    case 61: return "Light rain";
    case 63: return "Rain";
    case 65: return "Heavy rain";
    case 66: case 67: return "Freezing rain";
    case 71: return "Light snow";
    case 73: return "Snow";
    case 75: return "Heavy snow";
    case 77: return "Snow grains";
    case 80: case 81: return "Rain showers";
    case 82: return "Heavy showers";
    case 85: case 86: return "Snow showers";
    case 95: return "Thunderstorm";
    case 96: case 99: return "Thunderstorm, hail";
    default: return "Unknown";
    }
}

const char *weather_zone(const weather_t *w)
{
    // Open-Meteo reports "GMT-8" style abbreviations; both screens are in Pacific time.
    static const struct { int offset; const char *name; } zones[] = {{-28800, "PST"}, {-25200, "PDT"}, {-21600, "CST"}, {-18000, "CDT"}};
    for (unsigned i = 0; i < sizeof(zones) / sizeof(zones[0]); i++)
        if (zones[i].offset == w->utc_offset) return zones[i].name;
    return w->timezone_abbreviation;
}
