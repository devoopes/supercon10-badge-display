#pragma once
#include <stdbool.h>
#include <time.h>

#define WEATHER_HOURS 24
#define WEATHER_DAYS 7
#define WEATHER_REGIONS 3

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
    float humidity_low, humidity_high;  // Percent, over the next 24 hours.
    float wind_direction;   // Degrees the wind mostly comes from today: 90 is east.
    float air_quality;      // Worst US air quality index in the next 24 hours; NAN until air_parse().
    region_t region[WEATHER_REGIONS];  // Today's forecast for each regional location.
} weather_t;

// Query for api.open-meteo.com with several locations; the reply is a JSON array.
#define WEATHER_PATH_FORMAT "/v1/forecast?latitude=%s&longitude=%s&elevation=%s" \
    "&hourly=temperature_2m,precipitation_probability,precipitation,wind_gusts_10m,relative_humidity_2m" \
    "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max," \
    "precipitation_sum,snowfall_sum,wind_gusts_10m_max,wind_direction_10m_dominant,sunrise,sunset" \
    "&temperature_unit=fahrenheit&wind_speed_unit=mph&precipitation_unit=inch" \
    "&timezone=auto&timeformat=unixtime&forecast_days=7&forecast_hours=24"

// Returns true only for a complete, aligned forecast for every location.
bool weather_parse(const char *json, weather_t *out);
// Query for air-quality-api.open-meteo.com with one location, and the worst index from its reply (NAN if unreadable).
#define AIR_PATH_FORMAT "/v1/air-quality?latitude=%.*s&longitude=%.*s&hourly=us_aqi&forecast_hours=24"
float air_parse(const char *json);
const char *air_description(float index);
const char *weather_description(int code);
// Short zone name for the forecast's UTC offset, falling back to the provider's.
const char *weather_zone(const weather_t *);
