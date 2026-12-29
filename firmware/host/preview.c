// Renders a dashboard on a computer for previewing. Not part of the firmware.
// Usage: preview <location> forecast.json status.(html|json) out.ppm [unix_time] [supply_mv]
//                [screen screens] [alerts.json x4: home, then regions]
//        preview urls <location>   prints the forecast URL, status URL and 4 alert URLs, air quality URL and
//                                  any extra URLs ("-" = none), one per line, exactly as the badge builds them. Used by ../../screen.
//        preview list              prints each place's name
// Places come from config.yaml, by their name or an alias.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "render.h"
#include "extra.h"
#include "places.h"  // Written by badge-config.
#include "alerts.h"

static char *slurp(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file) { perror(path); exit(1); }
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    rewind(file);
    char *data = malloc(size + 1);
    data[fread(data, 1, size, file)] = 0;
    fclose(file);
    return data;
}

static const location_t *find_location(const char *name)
{
    for (unsigned i = 0; i < sizeof(place_names) / sizeof(place_names[0]); i++)
        if (!strcmp(name, place_names[i].name)) return place_names[i].location;
    fprintf(stderr, "unknown place '%s'\n", name);
    exit(2);
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "list")) {
        for (unsigned i = 0; i < sizeof(place_names) / sizeof(place_names[0]); i++)
            if (!strcmp(place_names[i].name, place_names[i].location->id)) puts(place_names[i].name);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "urls")) {
        const location_t *loc = find_location(argv[2]);
        printf("https://api.open-meteo.com" WEATHER_PATH_FORMAT "\n", loc->latitudes, loc->longitudes, loc->elevations);
        printf("%s\n", loc->status_url);
        for (int i = 0; i < 1 + WEATHER_REGIONS; i++) {
            if (loc->alert_points[i]) printf(ALERTS_HOST ALERTS_PATH_FORMAT "\n", loc->alert_points[i]);
            else printf("-\n");
        }
        int latitude = (int)strcspn(loc->latitudes, ","), longitude = (int)strcspn(loc->longitudes, ",");
        printf("https://air-quality-api.open-meteo.com" AIR_PATH_FORMAT "\n", latitude, loc->latitudes, longitude,
               loc->longitudes);
        char extra[768];
        for (int i = 0; loc->extra->url && loc->extra->url(i, extra, sizeof(extra), loc->extra_options, time(NULL)); i++) puts(extra);
        return 0;
    }
    const layout_t *layout = layout_names[0].layout;
    float air = NAN;
    const char *extra[8];  // One reply for each part, in order.
    int parts = 0;
    while (argc > 2 && !strncmp(argv[1], "--", 2)) {
        if (!strcmp(argv[1], "--air")) air = air_parse(slurp(argv[2]));
        else if (!strcmp(argv[1], "--extra") && parts < 8) extra[parts++] = slurp(argv[2]);
        else if (!strcmp(argv[1], "--layout")) {
            layout = NULL;
            for (unsigned i = 0; i < sizeof(layout_names) / sizeof(layout_names[0]); i++)
                if (!strcmp(layout_names[i].name, argv[2])) layout = layout_names[i].layout;
        }
        argc -= 2;
        argv += 2;
    }
    if (argc < 5 || !layout) {
        fprintf(stderr, "usage: %s [--layout NAME] [--air air.json] [--extra reply]... <location> forecast.json status out.ppm [time] [mv] [screen screens] "
                        "[alerts x4]\n", argv[0]);
        return 2;
    }
    const location_t *loc = find_location(argv[1]);
    static weather_t weather;
    if (!weather_parse(slurp(argv[2]), &weather)) { fprintf(stderr, "forecast did not parse\n"); return 1; }
    if (loc->low_model) correct_lows(&weather, loc->low_model);
    time_t now = argc > 5 ? atol(argv[5]) : time(NULL);
    status_t status;
    source_read(loc->source, slurp(argv[3]), loc->options, now, &status);
    dashboard_info_t info = {loc, argc > 6 ? atoi(argv[6]) : -1, argc > 7 ? atoi(argv[7]) : 1,
                             argc > 8 ? atoi(argv[8]) : 1, layout};
    weather.air_quality = air;
    for (int i = 0; i < parts && loc->extra->read; i++) weather.extra_known |= loc->extra->read(i, extra[i], now, weather.extra);
    alerts_t alerts[1 + WEATHER_REGIONS] = {0};
    for (int i = 0; i < 1 + WEATHER_REGIONS && argc > 9 + i; i++) alerts_parse(slurp(argv[9 + i]), &alerts[i]);
    static uint8_t black[CANVAS_PLANE_BYTES], red[CANVAS_PLANE_BYTES];
    canvas_t cv = {black, red};
    render_dashboard(&cv, &weather, &status, alerts, now, &info);
    FILE *out = fopen(argv[4], "wb");
    fprintf(out, "P6 %d %d 255\n", CANVAS_WIDTH, CANVAS_HEIGHT);
    for (int i = 0; i < CANVAS_WIDTH * CANVAS_HEIGHT; i++) {
        uint8_t bit = 0x80 >> (i & 7);
        if (black[i >> 3] & bit && red[i >> 3] & bit) { fprintf(stderr, "pixel %d in both planes\n", i); return 1; }
        const char *rgb = black[i >> 3] & bit ? "\x10\x10\x10" : red[i >> 3] & bit ? "\xc8\x10\x10" : "\xf2\xf0\xea";
        fwrite(rgb, 1, 3, out);
    }
    fclose(out);
    printf("%s: status level %d (%s), %d hours\n", loc->name, status.level, status.headline, weather.hours);
    return 0;
}
