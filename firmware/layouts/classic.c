// Classic: every hour as a line, the week in columns, then the region, the moon and the status box.
#include "layout.h"
#include "meteors.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

// The sign at the top, for alerts and snow. Red, except when snow is only possible.
static void sign(canvas_t *cv, const weather_t *w, const alerts_t *home, const dashboard_info_t *info)
{
    char alert[96], days[64], row[2][112];
    bool warned = alert_text(alert, sizeof(alert), w, home, info), unknown = false;
    snow_t snow = snow_days(w, days, sizeof(days));
    if (!warned && info->location->alert_points[0] && !home->checked) {
        snprintf(alert, sizeof(alert), "ALERTS UNAVAILABLE");
        unknown = true;
    }
    if (!warned && !unknown && !snow) return;
    const char *title = snow == SNOW_FORECAST ? "SNOW" : "CHANCE OF SNOW";
    enum { FLAKE = 17, PAD = 11, GAP = 10, RIGHT = 604 };  // The battery can start just after RIGHT.
    int start = 20 + canvas_text_width(&font_b24, info->location->name) + 14;  // Stay off a long place name.
    if (snow && (warned || unknown)) {
        // A long list of snowy days must never push out a warning. The days still have their snowflakes.
        snprintf(row[0], sizeof(row[0]), "%s %s", title, days);
        if (canvas_text_width(&font_r11, row[0]) > RIGHT - start - 2 * PAD - 2 * FLAKE - GAP) snow = SNOW_NONE;
    }
    int rows = 2;
    if (snow && (warned || unknown)) {
        // Room for one line each. Snow in the forecast goes first.
        snprintf(row[snow == SNOW_FORECAST ? 0 : 1], sizeof(row[0]), "%s %s", title, days);
        snprintf(row[snow == SNOW_FORECAST ? 1 : 0], sizeof(row[0]), "%s", alert);
    } else if (snow) {
        snprintf(row[0], sizeof(row[0]), "%s", title);
        snprintf(row[1], sizeof(row[1]), "%s", days);
    } else {
        snprintf(row[0], sizeof(row[0]), "%s", alert);
        rows = 1;
    }
    int side = snow ? PAD + 2 * FLAKE + GAP : PAD + 4, most = RIGHT - start - side - PAD, words = 0;
    static const font_t *const sizes[] = {&font_b21, &font_b18, &font_b16, &font_b15, &font_b14, &font_b13, &font_r11};
    enum { SIZES = sizeof(sizes) / sizeof(sizes[0]) };
    const font_t *font[2];
    for (int i = 0; i < rows; i++) {
        int n = rows == 1 || (snow == SNOW_FORECAST && i == 0) ? 0 : 2;  // The first line of a red sign is biggest.
        while (n < SIZES - 1 && canvas_text_width(sizes[n], row[i]) > most) n++;
        font[i] = sizes[n];
        int width = canvas_text_width(font[i], row[i]);
        if (width > most) return;  // No room at all.
        if (width > words) words = width;
    }
    int width = side + words + (snow ? PAD : PAD + 4), left = 480 - width / 2;
    if (left + width > RIGHT) left = RIGHT - width;
    if (left < start) left = start;
    bool red = warned || snow == SNOW_FORECAST;
    int ink = red ? INK_WHITE : INK_BLACK, middle = left + side + words / 2;
    if (red) canvas_fill(cv, left, 7, left + width, 56, INK_RED);
    else outline(cv, left, 7, left + width, 56, 2, INK_BLACK);
    if (snow) snowflake(cv, left + PAD + FLAKE, 32, FLAKE, red ? 3 : 2, ink);
    for (int i = 0; i < rows; i++) {
        int center = rows == 1 ? 32 : i ? 43 : 20;
        canvas_text(cv, middle, center - font[i]->ascent * 5 / 8, row[i], font[i], ink, ALIGN_CENTER);
    }
}

static void header(canvas_t *cv, const weather_t *w, const alerts_t *home, time_t now, const dashboard_info_t *info)
{
    char text[128], clock[16], date[16];
    canvas_text(cv, 20, 12, info->location->name, &font_b24, INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, 20, 42, info->location->detail, &font_r12, INK_BLACK, ALIGN_LEFT);
    sign(cv, w, home, info);
    struct tm t = local(w, now);
    strftime(text, sizeof(text), "%A, %B %d", &t);
    canvas_text(cv, 940, 12, text, &font_b21, INK_BLACK, ALIGN_RIGHT);
    clock_text(clock, sizeof(clock), &t);
    strftime(date, sizeof(date), "%b %d", &t);
    snprintf(text, sizeof(text), "Updated %s %s %s", date, clock, weather_zone(w));
    canvas_text(cv, 940, 38, text, &font_r14, INK_BLACK, ALIGN_RIGHT);
    battery(cv, 940 - canvas_text_width(&font_r14, text) - 14, info->supply_mv);
    rule(cv, 63);
}

// Status box at the bottom, above the footer: a highway or rail line.
// Black when nothing is reported or only minor advisories; red for anything else,
// including "couldn't be read", with a heavy border for the most serious.
enum { ROAD_TOP = 549, ROAD_BOTTOM = 640 };

static void status_box(canvas_t *cv, const status_t *status, const weather_t *w, time_t now,
                       const dashboard_info_t *info)
{
    const location_t *loc = info->location;
    char text[220], clock[16];
    bool calm = status->level == STATUS_CLEAR || status->level == STATUS_MINOR;
    int ink = calm ? INK_BLACK : INK_RED;
    outline(cv, 20, ROAD_TOP, 940, ROAD_BOTTOM, status->level == STATUS_SEVERE ? 5 : 2, ink);
    snprintf(text, sizeof(text), "%s: %s", loc->status_label, status->headline);
    canvas_text(cv, 34, ROAD_TOP + 9, text, status->level == STATUS_SEVERE ? &font_b24 : &font_b21, ink, ALIGN_LEFT);
    if (status->level == STATUS_UNKNOWN)
        snprintf(text, sizeof(text), "%s could not be checked. Call %s for current conditions.",
                 loc->source->service, loc->status_phone);
    wrapped(cv, 34, ROAD_TOP + 35, 892, 18, 2, status->level == STATUS_UNKNOWN ? text : status->text, &font_r15, ink);
    struct tm t = local(w, now);
    clock_text(clock, sizeof(clock), &t);
    if (status->as_of[0])
        snprintf(text, sizeof(text), "%s report as of %s  " BULLET "  checked %s  " BULLET
                 "  conditions change; call %s", loc->source->agency, status->as_of, clock, loc->status_phone);
    else
        snprintf(text, sizeof(text), "Checked %s  " BULLET "  %s  " BULLET "  %s", clock, loc->source->note,
                 loc->status_phone);
    canvas_text(cv, 34, ROAD_TOP + 74, text, &font_r12, ink, ALIGN_LEFT);
}

// Hourly temperature, and rain or snow only for the hours that may have some.
static void next_24_hours(canvas_t *cv, const weather_t *w, const dashboard_info_t *info)
{
    enum { TOP = 74, CURVE = 126, CURVE_HEIGHT = 48, RAIN = 196 };
    char text[48];
    snprintf(text, sizeof(text), "Hour %s", weather_zone(w));
    canvas_text(cv, 20, TOP, text, &font_b13, INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, 20, CURVE + 12, "Temp " DEG "F", &font_b13, INK_BLACK, ALIGN_LEFT);
    canvas_line(cv, 104, TOP - 2, 104, 233, 1, INK_BLACK);
    float lo = INFINITY, hi = -INFINITY;
    bool known = false, wet = false;
    for (int i = 0; i < w->hours; i++) {
        if (!isnan(w->hour_temperature[i])) {
            lo = fminf(lo, w->hour_temperature[i]);
            hi = fmaxf(hi, w->hour_temperature[i]);
        }
        if (!isnan(w->hour_probability[i]) || !isnan(w->hour_precipitation[i])) known = true;
        if (w->hour_probability[i] >= 10 || w->hour_precipitation[i] >= 0.005f) wet = true;  // False for NAN.
    }
    if (lo > hi) { lo = 0; hi = 1; }
    float span = fmaxf(hi - lo, 10), column = 828.0f / 24;
    if (wet) {
        canvas_text(cv, 20, RAIN, "Precip %", &font_b13, INK_BLACK, ALIGN_LEFT);
        canvas_text(cv, 20, RAIN + 20, "Inches", &font_b13, INK_BLACK, ALIGN_LEFT);
    } else {
        canvas_text(cv, 526, RAIN + 14, known ? (snow_weather(w) ? "No rain or snow expected in the next 24 hours" : "No rain expected in the next 24 hours") : "Rain and snow forecast unavailable",
                    &font_r14, INK_BLACK, ALIGN_CENTER);
    }
    int px = -1, py = 0;
    for (int i = 0; i < w->hours; i++) {
        int x = (int)lroundf(112 + column * (i + 0.5f));
        struct tm t = local(w, w->hour_time[i]);
        hour_text(text, sizeof(text), &t);
        canvas_text(cv, x, TOP, text, &font_b14, INK_BLACK, ALIGN_CENTER);
        float temperature = w->hour_temperature[i];
        if (!isnan(temperature)) {
            int y = (int)lroundf(CURVE + CURVE_HEIGHT - (temperature - lo) / span * CURVE_HEIGHT);
            if (px >= 0) canvas_line(cv, px, py, x, y, 2, INK_BLACK);
            canvas_disc(cv, x, y, 2, INK_BLACK);
            value(text, sizeof(text), temperature, "", 0);
            canvas_text(cv, x, y - 23, text, &font_b16, hot(temperature, info) ? INK_RED : INK_BLACK, ALIGN_CENTER);
            px = x;
            py = y;
        } else {
            px = -1;
            canvas_text(cv, x, CURVE + 12, "--", &font_r14, INK_BLACK, ALIGN_CENTER);
        }
        float chance = w->hour_probability[i], inches = w->hour_precipitation[i];
        if (!(chance >= 10 || inches >= 0.005f)) continue;
        value(text, sizeof(text), chance, "%", 0);
        canvas_text(cv, x, RAIN, text, &font_r13, chance >= 40 ? INK_RED : INK_BLACK, ALIGN_CENTER);
        if (!(inches >= 0.005f)) continue;
        bool heavy = heavy_hour(inches);
        value(text, sizeof(text), inches, "", 2);
        canvas_text(cv, x, RAIN + 20, text, heavy ? &font_b13 : &font_r13, heavy ? INK_RED : INK_BLACK, ALIGN_CENTER);
    }
    rule(cv, 239);
}

static void next_7_days(canvas_t *cv, const weather_t *w, const dashboard_info_t *info)
{
    enum { TOP = 247 };
    char text[48], a[16], b[16];
    canvas_text(cv, 20, TOP, "TODAY + NEXT 6 DAYS", &font_b18, INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, 940, TOP + 3, "HIGH / LOW " DEG "F   " BULLET "   MAX HOURLY PRECIP %   " BULLET
                "   TOTAL INCHES   " BULLET "   RED = HEAT, SNOW, HEAVY RAIN OR WIND", &font_r12, INK_BLACK, ALIGN_RIGHT);
    // Today gets a wide column, with its sunrise and sunset; the other six share the rest.
    enum { TODAY = 316, TODAY_MIDDLE = 120, SUN = 226 };
    float column = (920.0f - TODAY) / (WEATHER_DAYS - 1);
    for (int i = 0; i < WEATHER_DAYS; i++) {
        float left = i ? 20 + TODAY + (i - 1) * column : 20;
        int cx = i ? (int)lroundf(left + column / 2) : TODAY_MIDDLE;
        if (i) canvas_line(cv, (int)lroundf(left), TOP + 32, (int)lroundf(left), TOP + 126, 1, INK_BLACK);
        struct tm t = local(w, w->day_time[i]);
        if (i == 0) snprintf(text, sizeof(text), "Today");
        else strftime(text, sizeof(text), "%a %d", &t);
        snow_t level = snow_on(w, i);
        int shift = level ? 9 : 0;  // Keeps the snowflake and the name centered together.
        if (level) snowflake(cv, cx + shift - canvas_text_width(&font_b17, text) / 2 - 13, TOP + 42, 9, 2,
                             level == SNOW_FORECAST ? INK_RED : INK_BLACK);
        canvas_text(cv, cx + shift, TOP + 32, text, &font_b17, INK_BLACK, ALIGN_CENTER);

        value(a, sizeof(a), w->day_high[i], DEG, 0);
        value(b, sizeof(b), w->day_low[i], DEG, 0);
        snprintf(text, sizeof(text), "%s / %s", a, b);
        const font_t *font = !i ? &font_b34 : canvas_text_width(&font_b18, text) <= column - 8 ? &font_b18 : &font_b16;
        canvas_text(cv, cx, TOP + (i ? 61 : 54), text, font, hot(w->day_high[i], info) ? INK_RED : INK_BLACK, ALIGN_CENTER);

        value(a, sizeof(a), w->day_probability[i], "%", 0);
        int ink = day_amount(b, sizeof(b), w, i, info) ? INK_RED : INK_BLACK;
        if (i) {
            canvas_text(cv, cx, TOP + 88, a, &font_r15, ink, ALIGN_CENTER);
            canvas_text(cv, cx, TOP + 107, b, &font_r15, ink, ALIGN_CENTER);
        } else {
            snprintf(text, sizeof(text), "%s  %s", a, b);
            canvas_text(cv, cx, TOP + 101, text, &font_r17, ink, ALIGN_CENTER);
        }
    }
    const struct { const char *name; time_t at; int y; } sun[] = {{"Sunrise", w->sunrise[0], TOP + 34},
                                                                {"Sunset", w->sunset[0], TOP + 80}};
    for (int i = 0; i < 2; i++) {
        struct tm t = local(w, sun[i].at);
        clock_text(text, sizeof(text), &t);
        canvas_text(cv, SUN, sun[i].y, sun[i].name, &font_r14, INK_BLACK, ALIGN_LEFT);
        canvas_text(cv, SUN, sun[i].y + 16, text, &font_b21, INK_BLACK, ALIGN_LEFT);
    }
    rule(cv, TOP + 138);
}

static void regional(canvas_t *cv, const weather_t *w, const alerts_t *alerts, const dashboard_info_t *info)
{
    enum { TOP = 393, ROW = 40, HILO = 262, PRECIP = 356, SNOW = 430, GUSTS = 506 };
    char text[48], a[16], b[16];
    canvas_text(cv, 20, TOP, "REGIONAL TODAY", &font_b16, INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, HILO, TOP + 4, "HIGH / LOW", &font_r11, INK_BLACK, ALIGN_CENTER);
    canvas_text(cv, PRECIP, TOP + 4, "PRECIP", &font_r11, INK_BLACK, ALIGN_CENTER);
    canvas_text(cv, SNOW, TOP + 4, "SNOW", &font_r11, INK_BLACK, ALIGN_CENTER);
    canvas_text(cv, GUSTS, TOP + 4, "GUSTS", &font_r11, INK_BLACK, ALIGN_CENTER);
    for (int i = 0; i < WEATHER_REGIONS; i++) {
        const region_t *r = &w->region[i];
        int y = TOP + 26 + i * ROW;
        icon(cv, 38, y + 15, 32, r->code, 1);
        canvas_text(cv, 66, y, info->location->region_names[i], &font_b17, INK_BLACK, ALIGN_LEFT);
        if (alerts[i].count) {
            char names[160];
            const font_t *font = alert_names(names, sizeof(names), &alerts[i], 148);
            canvas_text(cv, 66, y + (font == &font_b13 ? 20 : 22), names, font, INK_RED, ALIGN_LEFT);
        } else {
            canvas_text(cv, 66, y + 21, info->location->region_details[i], &font_r11, INK_BLACK, ALIGN_LEFT);
        }
        value(a, sizeof(a), r->high, DEG, 0);
        value(b, sizeof(b), r->low, DEG, 0);
        snprintf(text, sizeof(text), "%s / %s", a, b);
        canvas_text(cv, HILO, y + 4, text, &font_b17, hot(r->high, info) ? INK_RED : INK_BLACK, ALIGN_CENTER);
        value(text, sizeof(text), r->probability, "%", 0);
        canvas_text(cv, PRECIP, y + 5, text, &font_r15, INK_BLACK, ALIGN_CENTER);
        bool snow = !isnan(r->snow) && r->snow > 0;
        value(text, sizeof(text), r->snow, "\"", 1);
        canvas_text(cv, SNOW, y + 5, text, snow ? &font_b15 : &font_r15, snow ? INK_RED : INK_BLACK, ALIGN_CENTER);
        value(text, sizeof(text), r->gusts, " mph", 0);
        bool windy = gusty(r->gusts, info);
        canvas_text(cv, GUSTS, y + 5, text, windy ? &font_b15 : &font_r15, windy ? INK_RED : INK_BLACK, ALIGN_CENTER);
    }
    canvas_line(cv, 575, TOP - 2, 575, ROAD_TOP - 10, 1, INK_BLACK);
}

static void moon_panel(canvas_t *cv, const weather_t *w, time_t now)
{
    enum { LEFT = 595, TEXT = 712, TOP = 393 };
    char text[48];
    moon_t m;
    moon_compute(now, &m);
    canvas_text(cv, LEFT, TOP, "MOON", &font_b16, INK_BLACK, ALIGN_LEFT);
    moon_disc(cv, LEFT + 52, TOP + 84, 44, m.phase);
    canvas_text(cv, TEXT, TOP + 2, m.name, &font_b18, INK_BLACK, ALIGN_LEFT);
    snprintf(text, sizeof(text), "%d%% lit  " BULLET "  %.1f days old", (int)lround(m.illuminated * 100), m.age_days);
    canvas_text(cv, TEXT, TOP + 26, text, &font_r14, INK_BLACK, ALIGN_LEFT);
    for (int i = 0; i < 3; i++) {
        struct tm t = local(w, m.next_time[i]);
        int y = TOP + 47 + i * 20;
        canvas_text(cv, TEXT, y, moon_event_name(m.next_event[i]), &font_r14,
                    m.next_event[i] == MOON_FULL ? INK_RED : INK_BLACK, ALIGN_LEFT);
        strftime(text, sizeof(text), "%a %b %d", &t);
        canvas_text(cv, 940, y, text, &font_b14, INK_BLACK, ALIGN_RIGHT);
    }
    // The next major meteor shower: the evening its peak night starts. Red on the day itself.
    meteor_shower_t shower;
    meteors_next(now, w->utc_offset, &shower);
    struct tm evening = local(w, shower.evening), today = local(w, now);
    bool tonight = evening.tm_year == today.tm_year && evening.tm_yday == today.tm_yday;
    int ink = tonight ? INK_RED : INK_BLACK;
    canvas_fill(cv, TEXT, TOP + 109, 940, TOP + 109, INK_BLACK);
    canvas_text(cv, TEXT, TOP + 114, shower.name, &font_b14, ink, ALIGN_LEFT);
    if (tonight) strcpy(text, "Tonight");
    else strftime(text, sizeof(text), "%a %b %d", &evening);
    canvas_text(cv, 940, TOP + 114, text, &font_b14, ink, ALIGN_RIGHT);
    snprintf(text, sizeof(text), "Meteors  " BULLET "  up to %d/hr  " BULLET "  moon %d%%", shower.rate,
             (int)lround(shower.moon_lit * 100));
    canvas_text(cv, TEXT, TOP + 133, text, &font_r11, INK_BLACK, ALIGN_LEFT);
}

static void draw(canvas_t *cv, const weather_t *w, const status_t *status, const alerts_t *alerts, time_t now,
                 const dashboard_info_t *info)
{
    header(cv, w, alerts, now, info);
    next_24_hours(cv, w, info);
    next_7_days(cv, w, info);
    regional(cv, w, alerts + 1, info);
    moon_panel(cv, w, now);
    status_box(cv, status, w, now, info);
    footer(cv, info);
}

const layout_t layout_classic = {.draw = draw};
