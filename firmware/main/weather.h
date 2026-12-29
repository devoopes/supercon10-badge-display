#pragma once
#include <stdbool.h>
#include <time.h>

#define WEATHER_HOURS 24
#define WEATHER_DAYS 7
#define WEATHER_REGIONS 3
#define EXTRA_BYTES 128

typedef struct {
    float high, low, probability, snow, gusts;
    int code;
} region_t;

// Missing values from the provider are NAN so they render as "--", never as zero.
typedef struct {
    int utc_offset;
    char timezone_abbreviation[16];
    int hours;
    time_t hour_time[WEATHER_HOURS];
    float hour_temperature[WEATHER_HOURS], hour_probability[WEATHER_HOURS], hour_precipitation[WEATHER_HOURS],
          hour_gusts[WEATHER_HOURS];
    time_t day_time[WEATHER_DAYS], sunrise[WEATHER_DAYS], sunset[WEATHER_DAYS];
    float day_high[WEATHER_DAYS], day_low[WEATHER_DAYS], day_probability[WEATHER_DAYS],
          day_precipitation[WEATHER_DAYS], day_snow[WEATHER_DAYS], day_gusts[WEATHER_DAYS];
    int day_code[WEATHER_DAYS];
    float day_cloud[WEATHER_DAYS], day_wind[WEATHER_DAYS], day_dew[WEATHER_DAYS];  // Averages, for correct_lows().
    float humidity_low, humidity_high;  // Percent, over the next 24 hours.
    float wind_direction;   // Degrees the wind mostly comes from today: 90 is east.
    float air_quality;      // Worst US air quality index in the next 24 hours; NAN until air_parse().
    bool extra_known;       // Whether the place's extra (see extras/) read its download
    _Alignas(8) unsigned char extra[EXTRA_BYTES];  // What it read
    region_t region[WEATHER_REGIONS];  // Today's forecast for each regional location.
} weather_t;

// Query for api.open-meteo.com with several locations; the reply is a JSON array.
#define WEATHER_PATH_FORMAT "/v1/forecast?latitude=%s&longitude=%s&elevation=%s" \
    "&hourly=temperature_2m,precipitation_probability,precipitation,wind_gusts_10m,relative_humidity_2m" \
    "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max," \
    "precipitation_sum,snowfall_sum,wind_gusts_10m_max,wind_direction_10m_dominant,sunrise,sunset," \
    "cloud_cover_mean,wind_speed_10m_mean,dew_point_2m_mean" \
    "&temperature_unit=fahrenheit&wind_speed_unit=mph&precipitation_unit=inch" \
    "&timezone=auto&timeformat=unixtime&forecast_days=7&forecast_hours=24"

// Returns true only for a complete, aligned forecast for every location.
bool weather_parse(const char *json, weather_t *out);
// A place's own correction for overnight lows, learned from a nearby thermometer:
// low = base + low * forecast low + cloud * percent + wind * mph + dew * dew point.
// Used up to a forecast low of up_to, the warmest night it was learned on.
typedef struct { float base, low, cloud, wind, dew, up_to; } low_model_t;
void correct_lows(weather_t *, const low_model_t *);
// Query for air-quality-api.open-meteo.com with one location, and the worst index from its reply (NAN if unreadable).
#define AIR_PATH_FORMAT "/v1/air-quality?latitude=%.*s&longitude=%.*s&hourly=us_aqi&forecast_hours=24"
float air_parse(const char *json);
const char *air_description(float index);
time_t utc_time(const char *);  // "2026-12-29 09:52" or "2026-12-29T09:52:00Z"; 0 if it isn't a time
const char *weather_description(int code);
// Short zone name for the forecast's UTC offset, falling back to the provider's.
const char *weather_zone(const weather_t *);
