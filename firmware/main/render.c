#include "render.h"
#include "meteors.h"

#include <math.h>
#include <stdio.h>
#include <ctype.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// ---- Drawing primitives -----------------------------------------------------

void canvas_clear(canvas_t *cv)
{
    memset(cv->black, 0, CANVAS_PLANE_BYTES);
    memset(cv->red, 0, CANVAS_PLANE_BYTES);
}

void canvas_pixel(canvas_t *cv, int x, int y, int ink)
{
    if (x < 0 || y < 0 || x >= CANVAS_WIDTH || y >= CANVAS_HEIGHT) return;
    unsigned index = (unsigned)y * CANVAS_WIDTH + (unsigned)x;
    uint8_t bit = 0x80 >> (index & 7);
    index >>= 3;
    cv->black[index] = ink == INK_BLACK ? cv->black[index] | bit : cv->black[index] & ~bit;
    cv->red[index] = ink == INK_RED ? cv->red[index] | bit : cv->red[index] & ~bit;
}

void canvas_fill(canvas_t *cv, int x0, int y0, int x1, int y1, int ink)
{
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) canvas_pixel(cv, x, y, ink);
}

static void outline(canvas_t *cv, int x0, int y0, int x1, int y1, int width, int ink)
{
    canvas_fill(cv, x0, y0, x1, y0 + width - 1, ink);
    canvas_fill(cv, x0, y1 - width + 1, x1, y1, ink);
    canvas_fill(cv, x0, y0, x0 + width - 1, y1, ink);
    canvas_fill(cv, x1 - width + 1, y0, x1, y1, ink);
}

void canvas_line(canvas_t *cv, int x0, int y0, int x1, int y1, int width, int ink)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int error = dx + dy, before = (width - 1) / 2, after = width / 2;
    for (;;) {
        canvas_fill(cv, x0 - before, y0 - before, x0 + after, y0 + after, ink);
        if (x0 == x1 && y0 == y1) break;
        int twice = 2 * error;
        if (twice >= dy) { error += dy; x0 += sx; }
        if (twice <= dx) { error += dx; y0 += sy; }
    }
}

void canvas_disc(canvas_t *cv, int cx, int cy, int r, int ink)
{
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++)
            if (x * x + y * y <= r * r + r) canvas_pixel(cv, cx + x, cy + y, ink);
}

static const glyph_t *glyph(const font_t *font, unsigned char c)
{
    if (c < FONT_FIRST || c > FONT_LAST) c = '?';
    return &font->glyphs[c - FONT_FIRST];
}

int canvas_text_width(const font_t *font, const char *s)
{
    int advance64 = 0;
    for (; *s; s++) advance64 += glyph(font, (unsigned char)*s)->advance64;
    return (advance64 + 32) / 64;
}

// y is the top of the ascender, like Pillow's "a" anchors used by the server.
void canvas_text(canvas_t *cv, int x, int y, const char *s, const font_t *font, int ink, int align)
{
    if (align == ALIGN_CENTER) x -= canvas_text_width(font, s) / 2;
    else if (align == ALIGN_RIGHT) x -= canvas_text_width(font, s);
    int pen64 = x * 64;
    for (; *s; s++) {
        const glyph_t *g = glyph(font, (unsigned char)*s);
        int left = (pen64 + 32) / 64 + g->left, top = y + g->top, row_bytes = (g->width + 7) / 8;
        const uint8_t *bits = font->bits + g->offset;
        for (int gy = 0; gy < g->height; gy++)
            for (int gx = 0; gx < g->width; gx++)
                if (bits[gy * row_bytes + (gx >> 3)] & (0x80 >> (gx & 7)))
                    canvas_pixel(cv, left + gx, top + gy, ink);
        pen64 += g->advance64;
    }
}

// ---- Formatting helpers -----------------------------------------------------

static void value(char *out, size_t size, float number, const char *suffix, int places)
{
    if (isnan(number)) snprintf(out, size, "--");
    else snprintf(out, size, "%.*f%s", places, (double)number, suffix);
}

static struct tm local(const weather_t *w, time_t t)
{
    time_t shifted = t + (w ? w->utc_offset : 0);
    struct tm result;
    gmtime_r(&shifted, &result);
    return result;
}

// "9:05am" style; hour without a leading zero.
static void clock_text(char *out, size_t size, const struct tm *t)
{
    int hour = t->tm_hour % 12;
    snprintf(out, size, "%d:%02d%s", hour ? hour : 12, t->tm_min, t->tm_hour < 12 ? "am" : "pm");
}

// "9a" / "12p" style hour labels.
static void hour_text(char *out, size_t size, const struct tm *t)
{
    int hour = t->tm_hour % 12;
    snprintf(out, size, "%d%c", hour ? hour : 12, t->tm_hour < 12 ? 'a' : 'p');
}

static void rule(canvas_t *cv, int y)
{
    canvas_line(cv, 20, y, 940, y, 2, INK_BLACK);
}

// ---- Battery (same approximate LiPo curve as the server's battery.py) --------

static const int curve[][2] = {{3300, 0}, {3500, 5}, {3650, 10}, {3730, 20}, {3770, 30}, {3790, 40},
                               {3820, 50}, {3870, 60}, {3920, 70}, {3980, 80}, {4080, 90}, {4200, 100}};

static void battery(canvas_t *cv, int supply_mv)
{
    int percent = -1;
    bool usb = false;
    if (supply_mv > 4350 && supply_mv <= 6000) usb = true;
    else if (supply_mv >= 2500 && supply_mv <= 4250) {
        percent = supply_mv >= 4200 ? 100 : 0;
        for (unsigned i = 0; i + 1 < sizeof(curve) / sizeof(curve[0]); i++)
            if (supply_mv >= curve[i][0] && supply_mv < curve[i + 1][0]) {
                percent = (int)lroundf(curve[i][1] + (float)(supply_mv - curve[i][0]) *
                    (curve[i + 1][1] - curve[i][1]) / (curve[i + 1][0] - curve[i][0]));
                break;
            }
    }
    bool low = percent >= 0 && percent <= 20;
    int ink = low ? INK_RED : INK_BLACK;
    enum { X = 520 };
    outline(cv, X, 22, X + 33, 41, 2, ink);
    canvas_fill(cv, X + 34, 27, X + 37, 36, ink);
    char label[16];
    if (percent >= 0) {
        int width = (int)lroundf(27.0f * percent / 100);
        if (width) canvas_fill(cv, X + 4, 26, X + 3 + width, 37, ink);
        snprintf(label, sizeof(label), "~%d%%", percent);
    } else {
        snprintf(label, sizeof(label), usb ? "USB" : DASH);
    }
    canvas_text(cv, X + 46, 20, label, &font_b18, ink, ALIGN_LEFT);
    if (low) canvas_text(cv, X, 45, "Needs charging", &font_r11, INK_RED, ALIGN_LEFT);
}

// ---- Weather icons ----------------------------------------------------------

typedef enum { ICON_CLEAR, ICON_PARTLY, ICON_CLOUD, ICON_FOG, ICON_RAIN, ICON_SNOW, ICON_STORM } icon_t;

static icon_t icon_for(int code)
{
    if (code <= 1) return ICON_CLEAR;
    if (code == 2) return ICON_PARTLY;
    if (code == 3) return ICON_CLOUD;
    if (code == 45 || code == 48) return ICON_FOG;
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return ICON_SNOW;
    if (code >= 95) return ICON_STORM;
    if (code >= 51) return ICON_RAIN;
    return ICON_CLOUD;
}

static void sun(canvas_t *cv, int cx, int cy, int r)
{
    canvas_disc(cv, cx, cy, r, INK_RED);
    for (int i = 0; i < 8; i++) {
        float angle = (float)i * 3.14159265f / 4;
        canvas_line(cv, cx + (int)lroundf(cosf(angle) * (r + 5)), cy + (int)lroundf(sinf(angle) * (r + 5)),
                    cx + (int)lroundf(cosf(angle) * (r * 1.7f + 4)), cy + (int)lroundf(sinf(angle) * (r * 1.7f + 4)),
                    3, INK_RED);
    }
}

static void moon(canvas_t *cv, int cx, int cy, int r)
{
    canvas_disc(cv, cx, cy, r, INK_BLACK);
    canvas_disc(cv, cx + r * 4 / 10, cy - r * 3 / 10, r * 9 / 10, INK_WHITE);
}

static void cloud_shape(canvas_t *cv, int cx, int cy, int w, int inset, int ink)
{
    canvas_disc(cv, cx - w * 22 / 100, cy + w * 6 / 100, w * 21 / 100 - inset, ink);
    canvas_disc(cv, cx + w * 4 / 100, cy - w * 8 / 100, w * 28 / 100 - inset, ink);
    canvas_disc(cv, cx + w * 28 / 100, cy + w * 9 / 100, w * 18 / 100 - inset, ink);
    canvas_fill(cv, cx - w * 22 / 100, cy + w * 9 / 100, cx + w * 28 / 100, cy + w * 27 / 100 - inset, ink);
}

static void cloud(canvas_t *cv, int cx, int cy, int w)
{
    cloud_shape(cv, cx, cy, w, 0, INK_BLACK);
    cloud_shape(cv, cx, cy, w, w / 16 + 2, INK_WHITE);
}

static void icon(canvas_t *cv, int cx, int cy, int size, int code, int is_day)
{
    icon_t kind = icon_for(code);
    if (kind == ICON_CLEAR) {
        if (is_day) sun(cv, cx, cy, size / 4);
        else moon(cv, cx, cy, size / 3);
        return;
    }
    if (kind == ICON_PARTLY) {
        if (is_day) sun(cv, cx - size / 6, cy - size / 6, size / 6);
        else moon(cv, cx - size / 6, cy - size / 6, size / 5);
        cloud(cv, cx + size / 10, cy + size / 10, size * 8 / 10);
        return;
    }
    if (kind == ICON_FOG) {
        for (int i = 0; i < 4; i++)
            canvas_line(cv, cx - size / 2 + (i & 1) * size / 8, cy - size / 4 + i * size / 6,
                        cx + size / 2 - (~i & 1) * size / 8, cy - size / 4 + i * size / 6, 3, INK_BLACK);
        return;
    }
    int top = kind == ICON_CLOUD ? cy : cy - size / 6;
    cloud(cv, cx, top, size);
    int below = top + size * 27 / 100 + 6;
    for (int i = -1; i <= 1; i++) {
        int x = cx + i * size / 4;
        if (kind == ICON_RAIN)
            canvas_line(cv, x + 4, below, x - 4, below + size / 5, 3, INK_BLACK);
        else if (kind == ICON_SNOW) {
            int c = below + size / 10, a = size / 14 + 2;
            canvas_line(cv, x - a, c, x + a, c, 2, INK_BLACK);
            canvas_line(cv, x - a * 7 / 10, c - a * 7 / 10, x + a * 7 / 10, c + a * 7 / 10, 2, INK_BLACK);
            canvas_line(cv, x - a * 7 / 10, c + a * 7 / 10, x + a * 7 / 10, c - a * 7 / 10, 2, INK_BLACK);
        }
    }
    if (kind == ICON_STORM) {
        int x = cx, y = below - 4, s = size / 5;
        for (int t = 0; t < 4; t++) {
            canvas_line(cv, x + s / 2 - t, y, x - s / 4 - t, y + s, 1, INK_RED);
            canvas_line(cv, x - s / 4 - t, y + s, x + s / 3 - t, y + s, 1, INK_RED);
            canvas_line(cv, x + s / 3 - t, y + s, x - s / 2 - t, y + 2 * s, 1, INK_RED);
        }
    }
}

// ---- Dashboard sections -----------------------------------------------------

static void header(canvas_t *cv, const weather_t *w, time_t now, const dashboard_info_t *info)
{
    char text[128], clock[16], date[16];
    canvas_text(cv, 20, 12, info->location->name, &font_b24, INK_BLACK, ALIGN_LEFT);
    battery(cv, info->supply_mv);
    if (!w) {
        canvas_text(cv, 20, 42, info->location->detail, &font_r12, INK_BLACK, ALIGN_LEFT);
        rule(cv, 63);
        return;
    }
    struct tm rise = local(w, w->sunrise[0]), set = local(w, w->sunset[0]);
    char a[16], b[16];
    clock_text(a, sizeof(a), &rise);
    clock_text(b, sizeof(b), &set);
    snprintf(text, sizeof(text), "%s  " BULLET "  Sunrise %s  " BULLET "  Sunset %s", info->location->detail, a, b);
    canvas_text(cv, 20, 42, text, &font_r12, INK_BLACK, ALIGN_LEFT);
    struct tm t = local(w, now);
    strftime(text, sizeof(text), "%A, %B %d", &t);
    canvas_text(cv, 940, 12, text, &font_b21, INK_BLACK, ALIGN_RIGHT);
    clock_text(clock, sizeof(clock), &t);
    strftime(date, sizeof(date), "%b %d", &t);
    snprintf(text, sizeof(text), "Updated %s %s %s", date, clock, weather_zone(w));
    canvas_text(cv, 940, 38, text, &font_r14, INK_BLACK, ALIGN_RIGHT);
    rule(cv, 63);
}

// Greedy word wrap into at most max_lines lines; the last line ends in "..." if cut.
static void wrapped(canvas_t *cv, int x, int y, int width, int line_height, int max_lines, const char *s,
                    const font_t *font, int ink)
{
    char line[256];
    for (int n = 0; n < max_lines && *s; n++) {
        while (*s == ' ') s++;
        size_t fit = 0, used = 0;
        for (size_t i = 0; s[i] && i < sizeof(line) - 4; i++) {
            memcpy(line, s, i + 1);
            line[i + 1] = 0;
            if (canvas_text_width(font, line) > width) break;
            used = i + 1;
            if (s[i + 1] == ' ' || s[i + 1] == 0) fit = i + 1;
        }
        if (!fit) fit = used;            // A single word wider than the line.
        bool last = n == max_lines - 1 && s[fit];
        memcpy(line, s, fit);
        line[fit] = 0;
        if (last) {
            while (fit && canvas_text_width(font, line) + canvas_text_width(font, "...") > width) line[--fit] = 0;
            strcat(line, "...");
        }
        canvas_text(cv, x, y + n * line_height, line, font, ink, ALIGN_LEFT);
        s += fit;
    }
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

static bool hot(float temperature, const dashboard_info_t *info)
{
    return !isnan(temperature) && temperature >= info->location->heat_f;
}

static bool gusty(float gusts, const dashboard_info_t *info)
{
    return info->location->gust_mph > 0 && !isnan(gusts) && gusts >= info->location->gust_mph;
}

// Red line beside the heading: NWS alerts for home, plus heat and gusts in the forecast.
static void alert_line(canvas_t *cv, int y, const weather_t *w, const alerts_t *home, const dashboard_info_t *info)
{
    char line[200] = "", item[64];
    float hottest = -INFINITY, windiest = -INFINITY;
    for (int i = 0; i < w->hours; i++) {
        if (!isnan(w->hour_temperature[i])) hottest = fmaxf(hottest, w->hour_temperature[i]);
        if (!isnan(w->hour_gusts[i])) windiest = fmaxf(windiest, w->hour_gusts[i]);
    }
    for (int i = 0; i < home->count + 2; i++) {
        if (i < home->count) {
            snprintf(item, sizeof(item), "%s", home->event[i]);
            for (char *c = item; *c; c++) *c = (char)toupper((unsigned char)*c);
        } else if (i == home->count && hot(hottest, info)) {
            snprintf(item, sizeof(item), "HEAT TO %.0f" DEG "F", (double)hottest);
        } else if (i == home->count + 1 && gusty(windiest, info)) {
            snprintf(item, sizeof(item), "GUSTS TO %.0f MPH", (double)windiest);
        } else {
            continue;
        }
        char next[sizeof(line) + sizeof(item) + 8];
        snprintf(next, sizeof(next), "%s%s%s", line, line[0] ? "  " BULLET "  " : "", item);
        if (strlen(next) >= sizeof(line)) break;
        if (canvas_text_width(&font_b15, next) > 680) break;  // Keep clear of the heading.
        strcpy(line, next);
    }
    if (line[0]) canvas_text(cv, 940, y, line, &font_b15, INK_RED, ALIGN_RIGHT);
    else if (info->location->alert_points[0] && !home->checked)
        canvas_text(cv, 940, y + 2, "NWS alerts unavailable", &font_r12, INK_BLACK, ALIGN_RIGHT);
}

static void next_24_hours(canvas_t *cv, const weather_t *w, const alerts_t *home, const dashboard_info_t *info)
{
    enum { TOP = 73 };
    char text[32];
    canvas_text(cv, 20, TOP, "NEXT 24 HOURS", &font_b18, INK_BLACK, ALIGN_LEFT);
    alert_line(cv, TOP + 2, w, home, info);
    snprintf(text, sizeof(text), "Hour %s", weather_zone(w));
    canvas_text(cv, 20, TOP + 29, text, &font_b13, INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, 20, TOP + 78, "Temp " DEG "F", &font_b13, INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, 20, TOP + 121, "Precip %", &font_b13, INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, 20, TOP + 142, "Precip in", &font_b13, INK_BLACK, ALIGN_LEFT);
    canvas_line(cv, 104, TOP + 27, 104, TOP + 159, 1, INK_BLACK);
    float lo = INFINITY, hi = -INFINITY;
    for (int i = 0; i < w->hours; i++)
        if (!isnan(w->hour_temperature[i])) {
            lo = fminf(lo, w->hour_temperature[i]);
            hi = fmaxf(hi, w->hour_temperature[i]);
        }
    if (lo > hi) { lo = 0; hi = 1; }
    float span = fmaxf(hi - lo, 10), column = 828.0f / 24;
    int px = -1, py = 0;
    for (int i = 0; i < w->hours; i++) {
        int x = (int)lroundf(112 + column * (i + 0.5f));
        struct tm t = local(w, w->hour_time[i]);
        hour_text(text, sizeof(text), &t);
        canvas_text(cv, x, TOP + 29, text, &font_b14, INK_BLACK, ALIGN_CENTER);
        float temperature = w->hour_temperature[i];
        if (!isnan(temperature)) {
            int y = (int)lroundf(TOP + 105 - (temperature - lo) / span * 25);
            if (px >= 0) canvas_line(cv, px, py, x, y, 2, INK_BLACK);
            canvas_disc(cv, x, y, 2, INK_BLACK);
            value(text, sizeof(text), temperature, "", 0);
            canvas_text(cv, x, y - 22, text, &font_b15, hot(temperature, info) ? INK_RED : INK_BLACK, ALIGN_CENTER);
            px = x;
            py = y;
        } else {
            px = -1;
            canvas_text(cv, x, TOP + 70, "--", &font_r14, INK_BLACK, ALIGN_CENTER);
        }
        float probability = w->hour_probability[i];
        value(text, sizeof(text), probability, "%", 0);
        canvas_text(cv, x, TOP + 121, text, &font_r12,
                    !isnan(probability) && probability >= 40 ? INK_RED : INK_BLACK, ALIGN_CENTER);
        value(text, sizeof(text), w->hour_precipitation[i], "", 2);
        canvas_text(cv, x, TOP + 142, text, &font_r13, INK_BLACK, ALIGN_CENTER);
    }
    rule(cv, TOP + 166);
}

static void next_7_days(canvas_t *cv, const weather_t *w, const dashboard_info_t *info)
{
    enum { TOP = 247 };
    char text[48], a[16], b[16];
    canvas_text(cv, 20, TOP, "TODAY + NEXT 6 DAYS", &font_b18, INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, 940, TOP + 3, "HIGH / LOW " DEG "F   " BULLET "   MAX HOURLY PRECIP %   " BULLET
                "   TOTAL INCHES   " BULLET "   RED = HEAT, SNOW OR WIND", &font_r12, INK_BLACK, ALIGN_RIGHT);
    for (int i = 0; i < WEATHER_DAYS; i++) {
        int x = (int)lroundf(20 + i * 920.0f / 7), cx = (int)lroundf(20 + i * 920.0f / 7 + 920.0f / 14);
        if (i) canvas_line(cv, x, TOP + 32, x, TOP + 126, 1, INK_BLACK);
        struct tm t = local(w, w->day_time[i]);
        if (i == 0) snprintf(text, sizeof(text), "Today");
        else strftime(text, sizeof(text), "%a %d", &t);
        canvas_text(cv, cx, TOP + 32, text, &font_b17, INK_BLACK, ALIGN_CENTER);
        value(a, sizeof(a), w->day_high[i], DEG, 0);
        value(b, sizeof(b), w->day_low[i], DEG, 0);
        snprintf(text, sizeof(text), "%s / %s", a, b);
        canvas_text(cv, cx, TOP + 59, text, &font_b23, hot(w->day_high[i], info) ? INK_RED : INK_BLACK, ALIGN_CENTER);
        value(a, sizeof(a), w->day_probability[i], "%", 0);
        bool snow = !isnan(w->day_snow[i]) && w->day_snow[i] >= 0.1f, windy = gusty(w->day_gusts[i], info);
        if (snow) value(b, sizeof(b), w->day_snow[i], "\" snow", 1);
        else if (windy) snprintf(b, sizeof(b), "gust %.0f", (double)w->day_gusts[i]);
        else value(b, sizeof(b), w->day_precipitation[i], "\"", 2);
        snprintf(text, sizeof(text), "%s  %s", a, b);
        canvas_text(cv, cx, TOP + 96, text, snow || windy ? &font_r15 : &font_r17, snow || windy ? INK_RED : INK_BLACK,
                    ALIGN_CENTER);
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
            // Every alert name, in a smaller font if needed, then trimmed with "..." to fit.
            enum { ROOM = 148 };
            char names[160] = "";
            for (int j = 0; j < alerts[i].count; j++)
                snprintf(names + strlen(names), sizeof(names) - strlen(names), "%s%s", j ? ", " : "", alerts[i].event[j]);
            const font_t *font = canvas_text_width(&font_b13, names) <= ROOM ? &font_b13 : &font_r11;
            size_t length = strlen(names);
            while (length && canvas_text_width(font, names) > ROOM) {
                names[--length] = 0;
                if (length > 3) memcpy(names + length - 3, "...", 3);
            }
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

// Lit part white, dark part black, as seen from the northern hemisphere.
static void moon_disc(canvas_t *cv, int cx, int cy, int r, double phase)
{
    double c = cos(2 * 3.14159265358979323846 * phase);
    for (int y = -r; y <= r; y++) {
        double half = sqrt((double)r * r - (double)y * y), terminator = half * c;
        for (int x = -r; x <= r; x++) {
            if (x * x + y * y > r * r) continue;
            bool lit = phase < 0.5 ? x > terminator : x < -terminator;
            canvas_pixel(cv, cx + x, cy + y, lit ? INK_WHITE : INK_BLACK);
        }
    }
    for (int i = 0; i < 360; i++) {
        double angle = i * 3.14159265358979323846 / 180;
        canvas_fill(cv, cx + (int)lround(cos(angle) * r) - 1, cy + (int)lround(sin(angle) * r) - 1,
                    cx + (int)lround(cos(angle) * r), cy + (int)lround(sin(angle) * r), INK_BLACK);
    }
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

static void footer(canvas_t *cv, const dashboard_info_t *info)
{
    char text[96];
    rule(cv, 647);
    canvas_text(cv, 20, 653, info->location->credits, &font_r11, INK_BLACK, ALIGN_LEFT);
    if (info->screens > 1)
        snprintf(text, sizeof(text), "Screen %d of %d  " BULLET "  B next, Menu+ back", info->screen,
                 info->screens);
    else
        snprintf(text, sizeof(text), "Updates daily at midnight");
    canvas_text(cv, 940, 653, text, &font_r11, INK_BLACK, ALIGN_RIGHT);
}

void render_dashboard(canvas_t *cv, const weather_t *w, const status_t *status, const alerts_t *alerts, time_t now,
                      const dashboard_info_t *info)
{
    canvas_clear(cv);
    header(cv, w, now, info);
    next_24_hours(cv, w, &alerts[0], info);
    next_7_days(cv, w, info);
    regional(cv, w, alerts + 1, info);
    moon_panel(cv, w, now);
    status_box(cv, status, w, now, info);
    footer(cv, info);
}

void render_message(canvas_t *cv, const char *title, const char *line1, const char *line2,
                    const dashboard_info_t *info)
{
    canvas_clear(cv);
    header(cv, NULL, 0, info);
    canvas_text(cv, 480, 260, title, &font_b24, INK_RED, ALIGN_CENTER);
    if (line1) canvas_text(cv, 480, 310, line1, &font_r18, INK_BLACK, ALIGN_CENTER);
    if (line2) canvas_text(cv, 480, 340, line2, &font_r18, INK_BLACK, ALIGN_CENTER);
    footer(cv, info);
}
