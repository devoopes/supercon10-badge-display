// Ridge: today's temperatures large, and the next 24 hours as a mountain range against the sky.
#include "layout.h"
#include "meteors.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { LEFT = 24, RIGHT = 936, GROUND = 326, BAND = 364 };

static void capitals(char *s)
{
    for (; *s; s++) if (*s >= 'a' && *s <= 'z') *s -= 'a' - 'A';
}

static void header(canvas_t *cv, const weather_t *w, time_t now, const dashboard_info_t *info)
{
    char text[64], clock[16];
    canvas_text(cv, LEFT, 12, info->location->name, &font_b24, INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, LEFT, 42, info->location->detail, &font_r12, INK_BLACK, ALIGN_LEFT);
    struct tm t = local(w, now);
    strftime(text, sizeof(text), "%A, %B %d", &t);
    canvas_text(cv, RIGHT, 12, text, &font_b21, INK_BLACK, ALIGN_RIGHT);
    clock_text(clock, sizeof(clock), &t);
    snprintf(text, sizeof(text), "Updated %s %s", clock, weather_zone(w));
    canvas_text(cv, RIGHT, 38, text, &font_r14, INK_BLACK, ALIGN_RIGHT);
    battery(cv, RIGHT - canvas_text_width(&font_r14, text) - 14, info->supply_mv);
}

// Today's high and low, as large as fits, with its weather above the low.
static void today(canvas_t *cv, const weather_t *w, const dashboard_info_t *info)
{
    static const font_t *const sizes[][2] = {{&font_b104, &font_b48}, {&font_b72, &font_b34}};
    enum { ROOM = 366, BASELINE = 151 };
    char high[16], low[48], chance[16], amount[16], text[40];
    value(high, sizeof(high), w->day_high[0], DEG, 0);
    value(text, sizeof(text), w->day_low[0], DEG, 0);
    snprintf(low, sizeof(low), "/ %s", text);
    int n = canvas_text_width(sizes[0][0], high) + 8 + canvas_text_width(sizes[0][1], low) > ROOM;
    const font_t *big = sizes[n][0], *small = sizes[n][1];
    int x = 20 + canvas_text_width(big, high) + 8;
    canvas_text(cv, 20, BASELINE - big->ascent, high, big, hot(w->day_high[0], info) ? INK_RED : INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, x, BASELINE - small->ascent, low, small, INK_BLACK, ALIGN_LEFT);
    value(chance, sizeof(chance), w->day_probability[0], "%", 0);
    int ink = day_amount(amount, sizeof(amount), w, 0, info) ? INK_RED : INK_BLACK;
    if (w->day_code[0] >= 0) icon(cv, x + 18, 84, 30, w->day_code[0], 1);
    snprintf(text, sizeof(text), "%s  %s", chance, amount);
    const font_t *font = ink == INK_RED ? &font_b15 : &font_r15;
    if (x + 40 + canvas_text_width(font, text) > 20 + ROOM) font = &font_b13;  // Stay off the sun.
    canvas_text(cv, x + 40, 76, text, font, ink, ALIGN_LEFT);
}

static void fact(canvas_t *cv, int x, int y, const char *label, const char *text, int ink)
{
    canvas_text(cv, x, y, label, &font_r13, INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, x, y + 15, text, &font_b18, ink, ALIGN_LEFT);
}

// Beside the temperatures: the next sunset and sunrise, the moon, the air, the humidity and the wind.
static void sky(canvas_t *cv, const weather_t *w, time_t now, const dashboard_info_t *info)
{
    enum { TOP = 76, SECOND = 128, STEP = 182, X = 400, TEXT = 58 };
    char text[40];
    bool risen = now >= w->sunrise[0], down = now >= w->sunset[0];
    const struct { const char *name; time_t at; bool rise; } sun[2] = {
        {risen && !down ? "Sunset" : "Sunrise", down ? w->sunrise[1] : risen ? w->sunset[0] : w->sunrise[0], !risen || down},
        {risen && !down ? "Sunrise" : "Sunset", down ? w->sunset[1] : risen ? w->sunrise[1] : w->sunset[0], risen && !down}};
    for (int i = 0; i < 2; i++) {
        int x = X + i * STEP, line = TOP + 32;
        canvas_disc(cv, x + 22, line, 20, INK_RED);
        if (sun[i].rise) canvas_disc(cv, x + 22, line, 16, INK_WHITE);
        canvas_fill(cv, x, line, x + 44, line + 22, INK_WHITE);
        canvas_fill(cv, x - 6, line, x + 50, line + 2, INK_RED);
        struct tm t = local(w, sun[i].at);
        clock_text(text, sizeof(text), &t);
        fact(cv, x + TEXT, TOP, sun[i].name, text, INK_BLACK);
    }
    moon_t moon;
    moon_compute(now, &moon);
    moon_disc(cv, X + 2 * STEP + 28, TOP + 18, 20, moon.phase);
    snprintf(text, sizeof(text), "%d%% lit", (int)lround(moon.illuminated * 100));
    fact(cv, X + 2 * STEP + TEXT, TOP, moon.name, text, INK_BLACK);

    // Air quality above 100 is unhealthy for some people.
    if (isnan(w->air_quality)) strcpy(text, "--");
    else snprintf(text, sizeof(text), "%.0f %s", (double)w->air_quality, air_description(w->air_quality));
    fact(cv, X + TEXT, SECOND, "Air quality (AQI)", text, w->air_quality > 100 ? INK_RED : INK_BLACK);
    if (isnan(w->humidity_low)) strcpy(text, "--");
    else snprintf(text, sizeof(text), "%.0f" "-%.0f%%", (double)w->humidity_low, (double)w->humidity_high);
    fact(cv, X + STEP + TEXT, SECOND, "Humidity", text, INK_BLACK);
    // The strongest gust, and where the wind mostly comes from.
    static const char *const compass[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    int x = X + 2 * STEP + TEXT, ink = gusty(w->day_gusts[0], info) ? INK_RED : INK_BLACK;
    value(text, sizeof(text), w->day_gusts[0], "", 0);
    fact(cv, x, SECOND, "Wind", text, ink);
    if (isnan(w->day_gusts[0])) return;
    x += canvas_text_width(&font_b18, text) + 4;
    canvas_text(cv, x, SECOND + 20, "mph", &font_r12, ink, ALIGN_LEFT);
    if (!isnan(w->wind_direction))
        canvas_text(cv, x + canvas_text_width(&font_r12, "mph") + 6, SECOND + 15,
                    compass[(int)lroundf(w->wind_direction / 45) & 7], &font_b18, ink, ALIGN_LEFT);
}

static float larger(float a, float b) { return isnan(a) ? b : isnan(b) ? a : fmaxf(a, b); }

// The next 24 hours. Each label covers two hours: the temperature at the first, and the best
// chance and total inches of both. Heavy rain is red.
static void ridge(canvas_t *cv, const weather_t *w, const dashboard_info_t *info)
{
    enum { PEAK = 188, VALLEY = 242, HOUR = 40, STEPS = 5 };
    float lo = INFINITY, hi = -INFINITY, height[WEATHER_HOURS + 2], last = NAN;
    char text[32];
    for (int i = 0; i < w->hours; i++) {
        if (isnan(w->hour_temperature[i])) continue;
        lo = fminf(lo, w->hour_temperature[i]);
        hi = fmaxf(hi, w->hour_temperature[i]);
        if (isnan(last)) last = w->hour_temperature[i];
    }
    if (lo > hi) lo = hi = last = 0;
    float span = fmaxf(hi - lo, 10);
    for (int i = 0; i < w->hours; i++) {  // An unknown hour continues the one before it.
        if (!isnan(w->hour_temperature[i])) last = w->hour_temperature[i];
        height[i + 1] = VALLEY - (last - lo) / span * (VALLEY - PEAK);
    }
    height[0] = height[1];
    height[w->hours + 1] = height[w->hours];
    // The jagged edge is decoration, and the same every time. The hours themselves are exact.
    unsigned random = 7;
    float from = height[0];
    for (int x = 0, point = 0; x < CANVAS_WIDTH; point++) {
        int hour = (point + 1) / STEPS, part = (point + 1) % STEPS;
        if (hour > w->hours) break;
        float to = height[hour] + (part ? (height[hour + 1] - height[hour]) * part / STEPS : 0);
        random = random * 1103515245u + 12345u;
        if (part) to += (float)(random >> 16 & 7) - 3.5f;
        for (int k = 0; k < HOUR / STEPS && x < CANVAS_WIDTH; k++, x++)
            canvas_fill(cv, x, (int)lroundf(from + (to - from) * k / (HOUR / STEPS)), x, GROUND, INK_BLACK);
        from = to;
    }
    for (int i = 0; i + 1 < w->hours; i += 2) {
        int x = (i + 1) * HOUR;
        struct tm t = local(w, w->hour_time[i]);
        hour_text(text, sizeof(text), &t);
        strcat(text, "m");
        canvas_text(cv, x, 309, text, &font_r13, INK_WHITE, ALIGN_CENTER);
        value(text, sizeof(text), w->hour_temperature[i], DEG, 0);
        // White on black; a hot hour is red in a white box, because red on black is hard to read.
        int y = (int)lroundf(fmaxf(height[i + 1], height[i + 2])) + 7;
        bool scorching = hot(w->hour_temperature[i], info);
        if (scorching) canvas_fill(cv, x - 22, y, x + 22, y + 19, INK_WHITE);
        canvas_text(cv, x, y, text, &font_b17, scorching ? INK_RED : INK_WHITE, ALIGN_CENTER);
        float chance = larger(w->hour_probability[i], w->hour_probability[i + 1]);
        float a = w->hour_precipitation[i], b = w->hour_precipitation[i + 1];
        float inches = isnan(a) ? b : isnan(b) ? a : a + b;
        bool measurable = inches >= 0.005f, heavy = heavy_hour(a) || heavy_hour(b);
        if (!(chance >= 10) && !measurable) continue;
        int top = measurable ? 275 : 289, ink = heavy ? INK_RED : INK_WHITE;
        value(text, sizeof(text), chance, "%", 0);
        canvas_text(cv, x, top, text, &font_b14, ink, ALIGN_CENTER);
        value(text, sizeof(text), inches, "\"", 2);
        if (measurable) canvas_text(cv, x, top + 16, text, heavy ? &font_b14 : &font_r13, ink, ALIGN_CENTER);
    }
}

// The strip under the mountains: warnings on red, or a quiet line on black.
static void band(canvas_t *cv, const weather_t *w, const alerts_t *home, const dashboard_info_t *info)
{
    enum { ITEMS = 4, ITEM = 96 };
    char item[ITEMS][ITEM], days[64], text[ITEMS * (ITEM + 5)] = "";
    int count = 0;
    bool red = true;
    if (alert_text(item[count], ITEM, w, home, info)) count++;
    else if (info->location->alert_points[0] && !home->checked) snprintf(item[count++], ITEM, "ALERTS UNAVAILABLE");
    snow_t snow = snow_days(w, days, sizeof(days));
    if (snow == SNOW_FORECAST) snprintf(item[count++], ITEM, "SNOW %s", days);
    for (int i = 0; i < WEATHER_DAYS; i++) {
        if (!heavy_day(w, i)) continue;
        struct tm t = local(w, w->day_time[i]);
        strftime(days, sizeof(days), "%A", &t);
        snprintf(item[count++], ITEM, "HEAVY RAIN %s, %.1f INCHES", i ? days : "TODAY", (double)w->day_precipitation[i]);
        capitals(item[count - 1]);
        break;
    }
    bool known = false;
    int wet = -1;
    for (int i = 0; i < w->hours; i++) {
        if (!isnan(w->hour_probability[i]) || !isnan(w->hour_precipitation[i])) known = true;
        if (wet < 0 && (w->hour_probability[i] >= 10 || w->hour_precipitation[i] >= 0.005f)) wet = i;
    }
    const char *kind = snow_weather(w) ? "rain or snow" : "rain";
    if (!count && wet >= 0) {
        struct tm t = local(w, w->hour_time[wet]);
        hour_text(days, sizeof(days), &t);
        snprintf(item[count++], ITEM, "%s POSSIBLE FROM %sm", kind, days);
        capitals(item[count - 1]);
    }
    if (!count) red = false;
    if (snow == SNOW_POSSIBLE) {
        snow_days(w, days, sizeof(days));
        snprintf(item[count++], ITEM, "CHANCE OF SNOW %s", days);
    }
    if (!count) {
        if (known) snprintf(item[count++], ITEM, "No %s expected in the next 24 hours", kind);
        else snprintf(item[count++], ITEM, "Rain and snow forecast unavailable");
    }
    static const font_t *const sizes[] = {&font_b21, &font_b18, &font_b16, &font_b14};
    const font_t *font = sizes[0];
    for (int fits = 0; !fits && count; count -= !fits) {  // Leaves out the last item if even the smallest is too wide.
        *text = 0;
        for (int i = 0; i < count; i++) {
            strcat(text, i ? "  " BULLET "  " : "");
            strcat(text, item[i]);
        }
        for (unsigned i = 0; i < sizeof(sizes) / sizeof(sizes[0]) && !fits; i++)
            fits = canvas_text_width(font = sizes[i], text) <= RIGHT - LEFT;
    }
    canvas_fill(cv, 0, GROUND, CANVAS_WIDTH - 1, BAND, red ? INK_RED : INK_BLACK);
    if (!red) {
        canvas_fill(cv, LEFT, GROUND, RIGHT, GROUND, INK_WHITE);
        if (snow == SNOW_NONE) font = &font_b16;
    }
    canvas_text(cv, 480, (GROUND + BAND) / 2 - font->ascent * 5 / 8, text, font, INK_WHITE, ALIGN_CENTER);
}

static void next_6_days(canvas_t *cv, const weather_t *w, const dashboard_info_t *info)
{
    enum { TOP = 371, COLUMN = 160 };
    char text[48], a[16], b[16];
    for (int i = 1; i < WEATHER_DAYS; i++) {
        int cx = (i - 1) * COLUMN + COLUMN / 2;
        if (i > 1) canvas_line(cv, cx - COLUMN / 2, TOP + 3, cx - COLUMN / 2, TOP + 66, 1, INK_BLACK);
        struct tm t = local(w, w->day_time[i]);
        strftime(text, sizeof(text), "%a %d", &t);
        snow_t level = snow_on(w, i);
        int shift = level ? 10 : 0;
        if (level) snowflake(cv, cx + shift - canvas_text_width(&font_b16, text) / 2 - 15, TOP + 10, 9, 2,
                             level == SNOW_FORECAST ? INK_RED : INK_BLACK);
        canvas_text(cv, cx + shift, TOP, text, &font_b16, INK_BLACK, ALIGN_CENTER);
        value(a, sizeof(a), w->day_high[i], DEG, 0);
        value(b, sizeof(b), w->day_low[i], DEG, 0);
        snprintf(text, sizeof(text), "%s / %s", a, b);
        const font_t *font = canvas_text_width(&font_b23, text) <= COLUMN - 10 ? &font_b23 : &font_b18;
        canvas_text(cv, cx, TOP + 20, text, font, hot(w->day_high[i], info) ? INK_RED : INK_BLACK, ALIGN_CENTER);
        value(a, sizeof(a), w->day_probability[i], "%", 0);
        bool red = day_amount(b, sizeof(b), w, i, info);
        snprintf(text, sizeof(text), "%s   %s", a, b);
        font = red ? &font_b15 : &font_r15;
        if (canvas_text_width(font, text) > COLUMN - 12) font = &font_b13;
        canvas_text(cv, cx, TOP + 49, text, font, red ? INK_RED : INK_BLACK, ALIGN_CENTER);
    }
    canvas_fill(cv, LEFT, 446, RIGHT, 447, INK_BLACK);
}

// A small rain cloud, or a thundercloud. The shared icons blur at this size.
static void rain(canvas_t *cv, int cx, int cy, bool thunder)
{
    icon(cv, cx, cy, 28, 3, 1);
    if (thunder) {
        canvas_line(cv, cx + 3, cy + 8, cx - 3, cy + 14, 2, INK_RED);
        canvas_line(cv, cx - 3, cy + 14, cx + 3, cy + 14, 2, INK_RED);
        canvas_line(cv, cx + 3, cy + 14, cx - 3, cy + 20, 2, INK_RED);
    } else
        for (int i = -1; i <= 1; i++) canvas_line(cv, cx + i * 7 + 2, cy + 11, cx + i * 7 - 1, cy + 17, 2, INK_BLACK);
}

static void nearby(canvas_t *cv, const weather_t *w, const alerts_t *alerts, const dashboard_info_t *info)
{
    enum { TOP = 453, ROW = 33, HILO = 304, WET = 398, GUSTS = 556 };
    char text[48], a[16], b[16];
    canvas_text(cv, LEFT, TOP, "NEARBY TODAY", &font_b14, INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, HILO, TOP + 3, "HIGH / LOW", &font_r11, INK_BLACK, ALIGN_CENTER);
    canvas_text(cv, GUSTS, TOP + 3, "GUSTS", &font_r11, INK_BLACK, ALIGN_CENTER);
    for (int i = 0; i < WEATHER_REGIONS; i++) {
        const region_t *r = &w->region[i];
        int y = TOP + 17 + i * ROW;
        canvas_text(cv, LEFT, y, info->location->region_names[i], &font_b17, INK_BLACK, ALIGN_LEFT);
        if (alerts[i].count) {
            char names[160];
            const font_t *font = alert_names(names, sizeof(names), &alerts[i], 210);
            canvas_text(cv, LEFT, y + (font == &font_b13 ? 18 : 19), names, font, INK_RED, ALIGN_LEFT);
        } else {
            canvas_text(cv, LEFT, y + 19, info->location->region_details[i], &font_r11, INK_BLACK, ALIGN_LEFT);
        }
        value(a, sizeof(a), r->high, DEG, 0);
        value(b, sizeof(b), r->low, DEG, 0);
        snprintf(text, sizeof(text), "%s / %s", a, b);
        canvas_text(cv, HILO, y + 4, text, &font_b17, hot(r->high, info) ? INK_RED : INK_BLACK, ALIGN_CENTER);
        // The picture says what may fall: snow, a thunderstorm, or rain.
        bool snow = r->snow >= 0.1f, cold = r->low <= 36 && r->probability >= 30;  // False for NAN.
        if (snow || cold) snowflake(cv, WET, y + 14, 11, 2, snow ? INK_RED : INK_BLACK);
        else rain(cv, WET, y + 9, r->code >= 95);
        value(text, sizeof(text), r->probability, "%", 0);
        if (snow) snprintf(text + strlen(text), sizeof(text) - strlen(text), "  %.1f\"", (double)r->snow);
        canvas_text(cv, WET + 24, y + 5, text, snow ? &font_b15 : &font_r15, snow ? INK_RED : INK_BLACK, ALIGN_LEFT);
        value(text, sizeof(text), r->gusts, " mph", 0);
        bool windy = gusty(r->gusts, info);
        canvas_text(cv, GUSTS, y + 5, text, windy ? &font_b15 : &font_r15, windy ? INK_RED : INK_BLACK, ALIGN_CENTER);
    }
    canvas_line(cv, 616, TOP + 2, 616, 568, 1, INK_BLACK);
}

// One moon date: the next new moon, or during a new moon the next full one. Then the next meteor shower.
static void moon_and_meteors(canvas_t *cv, const weather_t *w, time_t now)
{
    enum { X = 632, TOP = 453, METEORS = 508 };
    char text[48];
    moon_t moon;
    moon_compute(now, &moon);
    moon_event_t wanted = strcmp(moon.name, moon_event_name(MOON_NEW)) ? MOON_NEW : MOON_FULL;
    canvas_text(cv, X, TOP, "MOON", &font_b14, INK_BLACK, ALIGN_LEFT);
    for (int i = 0; i < 4; i++) {
        if (moon.next_event[i] != wanted) continue;
        struct tm t = local(w, moon.next_time[i]);
        strftime(text, sizeof(text), "%a %b %d", &t);
        canvas_text(cv, X, TOP + 21, moon_event_name(wanted), &font_r15, INK_BLACK, ALIGN_LEFT);
        canvas_text(cv, RIGHT, TOP + 21, text, &font_b15, INK_BLACK, ALIGN_RIGHT);
        break;
    }
    canvas_fill(cv, X, METEORS - 9, RIGHT, METEORS - 9, INK_BLACK);
    meteor_shower_t shower;
    meteors_next(now, w->utc_offset, &shower);
    struct tm evening = local(w, shower.evening), today = local(w, now);
    bool tonight = evening.tm_year == today.tm_year && evening.tm_yday == today.tm_yday;
    int ink = tonight ? INK_RED : INK_BLACK;
    canvas_text(cv, X, METEORS, "METEOR SHOWER", &font_b14, INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, X, METEORS + 21, shower.name, &font_r15, ink, ALIGN_LEFT);
    if (tonight) strcpy(text, "Tonight");
    else strftime(text, sizeof(text), "%a %b %d", &evening);
    canvas_text(cv, RIGHT, METEORS + 21, text, &font_b15, ink, ALIGN_RIGHT);
    snprintf(text, sizeof(text), "Up to %d an hour  " BULLET "  moon %d%% lit", shower.rate, (int)lround(shower.moon_lit * 100));
    canvas_text(cv, X, METEORS + 42, text, &font_r12, INK_BLACK, ALIGN_LEFT);
}

// At places by the sea, instead of the moon and meteors: the next four high and low tides.
static void tides(canvas_t *cv, const weather_t *w, time_t now, const dashboard_info_t *info)
{
    enum { X = 632, TOP = 453, ROW = 23, TIME = 846 };
    char text[48], clock[16];
    canvas_text(cv, X, TOP, "TIDES", &font_b14, INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, RIGHT, TOP + 2, info->location->tide_name, &font_r12, INK_BLACK, ALIGN_RIGHT);
    if (!w->tide[0].at) {
        canvas_text(cv, X, TOP + 26, "Tide times unavailable", &font_r15, INK_BLACK, ALIGN_LEFT);
        return;
    }
    struct tm today = local(w, now);
    for (int i = 0; i < TIDES; i++) {
        const tide_t *tide = &w->tide[i];
        int y = TOP + 23 + i * ROW;
        const font_t *font = tide->high ? &font_b17 : &font_r17;
        for (int k = 0; k < 7; k++)  // Up for high, down for low.
            canvas_fill(cv, X + 7 - k, y + (tide->high ? 6 + k : 12 - k), X + 7 + k, y + (tide->high ? 6 + k : 12 - k), INK_BLACK);
        canvas_text(cv, X + 24, y, tide->high ? "High" : "Low", font, INK_BLACK, ALIGN_LEFT);
        struct tm t = local(w, tide->at);
        clock_text(clock, sizeof(clock), &t);
        *text = 0;
        if (t.tm_yday != today.tm_yday) strftime(text, sizeof(text), "%a ", &t);
        strcat(text, clock);
        canvas_text(cv, TIME, y, text, font, INK_BLACK, ALIGN_RIGHT);
        value(text, sizeof(text), tide->feet, " ft", 1);
        canvas_text(cv, RIGHT, y, text, font, INK_BLACK, ALIGN_RIGHT);
    }
}

// Two peaks, 40 wide and 26 high, standing on y. With snow, the tops are white.
static void mountains(canvas_t *cv, int x, int y, bool snow, int ink)
{
    static const struct { int middle, height; } peaks[] = {{27, 18}, {14, 26}};
    for (int p = 0; p < 2; p++)
        for (int row = 0; row < peaks[p].height; row++) {
            int half = row * 14 / 26, top = y - peaks[p].height + row, middle = x + peaks[p].middle;
            canvas_fill(cv, middle - half - 1, top, middle + half, top, ink);
            static const int edge[] = {0, 1, 2, 1, 0, 1, 2, 1};  // The snow line zigzags.
            for (int i = -half + 1; snow && i < half - 1; i++)
                if (row < peaks[p].height * 4 / 10 + edge[(i + 32) & 7]) canvas_pixel(cv, middle + i, top, INK_WHITE);
        }
}

// The front of a train, 22 wide and 28 high, standing on y.
static void train(canvas_t *cv, int x, int y, int ink)
{
    canvas_fill(cv, x + 3, y - 28, x + 18, y - 28, ink);
    canvas_fill(cv, x + 1, y - 27, x + 20, y - 26, ink);
    canvas_fill(cv, x, y - 25, x + 21, y - 7, ink);
    canvas_fill(cv, x + 2, y - 6, x + 19, y - 6, ink);
    canvas_fill(cv, x + 7, y - 25, x + 14, y - 24, INK_WHITE);
    canvas_fill(cv, x + 3, y - 21, x + 18, y - 14, INK_WHITE);
    canvas_disc(cv, x + 5, y - 10, 1, INK_WHITE);
    canvas_disc(cv, x + 16, y - 10, 1, INK_WHITE);
    canvas_line(cv, x + 6, y - 5, x + 2, y - 1, 2, ink);
    canvas_line(cv, x + 15, y - 5, x + 19, y - 1, 2, ink);
}

// Whether any place on this screen is high enough for its road to cross mountains.
static bool mountainous(const location_t *loc)
{
    for (const char *s = loc->elevations; s; s = strchr(s, ',') ? strchr(s, ',') + 1 : NULL)
        if (atof(s) >= 900) return true;
    return false;
}

// Black when nothing is reported or only minor advisories; red for anything else.
static void status_box(canvas_t *cv, const status_t *status, const weather_t *w, time_t now, const dashboard_info_t *info)
{
    enum { TOP = 574, BOTTOM = 641 };
    const location_t *loc = info->location;
    char text[220], clock[16];
    int ink = status->level == STATUS_CLEAR || status->level == STATUS_MINOR ? INK_BLACK : INK_RED, x = LEFT + 14;
    outline(cv, LEFT, TOP, RIGHT, BOTTOM, status->level == STATUS_SEVERE ? 5 : 2, ink);
    if (loc->source->kind == SOURCE_TRAIN) {
        train(cv, x, TOP + 47, ink);
        x += 34;
    } else if (mountainous(loc)) {
        bool snow = strstr(status->headline, "SNOW") || strstr(status->headline, "CHAIN") || snow_on(w, 0) == SNOW_FORECAST;
        for (int i = 0; i < WEATHER_REGIONS; i++) snow |= w->region[i].snow >= 0.1f;
        mountains(cv, x - 2, TOP + 46, snow, ink);
        x += 50;
    }
    snprintf(text, sizeof(text), "%s: %s", loc->status_label, status->headline);
    int room = RIGHT - 12 - x;
    const font_t *font = canvas_text_width(&font_b18, text) <= room ? &font_b18 : &font_b14;
    bool details = status->level == STATUS_UNKNOWN || status->text[0];
    int shift = details ? 0 : 8;
    canvas_text(cv, x, TOP + 6 + shift, text, font, ink, ALIGN_LEFT);
    if (status->level == STATUS_UNKNOWN)
        snprintf(text, sizeof(text), "%s could not be checked. Call %s for current conditions.",
                 loc->source->service, loc->status_phone);
    if (details)
        wrapped(cv, x, TOP + 28, room, 18, 1, status->level == STATUS_UNKNOWN ? text : status->text, &font_r14, ink);
    struct tm t = local(w, now);
    clock_text(clock, sizeof(clock), &t);
    if (status->as_of[0])
        snprintf(text, sizeof(text), "%s report as of %s  " BULLET "  checked %s  " BULLET "  conditions change; call %s",
                 loc->source->agency, status->as_of, clock, loc->status_phone);
    else
        snprintf(text, sizeof(text), "Checked %s  " BULLET "  %s  " BULLET "  %s", clock, loc->source->note, loc->status_phone);
    canvas_text(cv, x, TOP + 47 - shift, text, &font_r12, ink, ALIGN_LEFT);
}

static void draw(canvas_t *cv, const weather_t *w, const status_t *status, const alerts_t *alerts, time_t now,
                 const dashboard_info_t *info)
{
    header(cv, w, now, info);
    today(cv, w, info);
    sky(cv, w, now, info);
    ridge(cv, w, info);
    band(cv, w, alerts, info);
    next_6_days(cv, w, info);
    nearby(cv, w, alerts + 1, info);
    if (info->location->tide_station) tides(cv, w, now, info);
    else moon_and_meteors(cv, w, now);
    status_box(cv, status, w, now, info);
    footer(cv, info);
}

const layout_t layout_ridge = {.draw = draw, .air = true, .tides = true};
