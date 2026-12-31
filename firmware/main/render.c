#include "layout.h"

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

void outline(canvas_t *cv, int x0, int y0, int x1, int y1, int width, int ink)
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

void value(char *out, size_t size, float number, const char *suffix, int places)
{
    if (isnan(number)) snprintf(out, size, "--");
    else snprintf(out, size, "%.*f%s", places, (double)number, suffix);
}

struct tm local(const weather_t *w, time_t t)
{
    time_t shifted = t + (w ? w->utc_offset : 0);
    struct tm result;
    gmtime_r(&shifted, &result);
    return result;
}

// "9:05am" style; hour without a leading zero.
void clock_text(char *out, size_t size, const struct tm *t)
{
    int hour = t->tm_hour % 12;
    snprintf(out, size, "%d:%02d%s", hour ? hour : 12, t->tm_min, t->tm_hour < 12 ? "am" : "pm");
}

// "9a" / "12p" style hour labels.
void hour_text(char *out, size_t size, const struct tm *t)
{
    int hour = t->tm_hour % 12;
    snprintf(out, size, "%d%c", hour ? hour : 12, t->tm_hour < 12 ? 'a' : 'p');
}

void rule(canvas_t *cv, int y)
{
    canvas_line(cv, 20, y, 940, y, 2, INK_BLACK);
}

// ---- Battery (same approximate LiPo curve as the server's battery.py) --------

static const int curve[][2] = {{3300, 0}, {3500, 5}, {3650, 10}, {3730, 20}, {3770, 30}, {3790, 40},
                               {3820, 50}, {3870, 60}, {3920, 70}, {3980, 80}, {4080, 90}, {4200, 100}};

// Small, on the "Updated" line, ending at `right`.
void battery(canvas_t *cv, int right, int supply_mv)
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
    char label[16];
    if (percent >= 0) snprintf(label, sizeof(label), low ? "~%d%% LOW" : "~%d%%", percent);
    else snprintf(label, sizeof(label), usb ? "USB" : DASH);
    enum { ICON = 24 };
    int x = right - canvas_text_width(&font_r14, label) - ICON - 6;
    outline(cv, x, 41, x + ICON - 3, 52, 1, ink);
    canvas_fill(cv, x + ICON - 2, 44, x + ICON - 1, 49, ink);
    int width = percent > 0 ? (int)lroundf(18.0f * percent / 100) : 0;
    if (width) canvas_fill(cv, x + 2, 43, x + 1 + width, 50, ink);
    canvas_text(cv, right, 38, label, &font_r14, ink, ALIGN_RIGHT);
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

void icon(canvas_t *cv, int cx, int cy, int size, int code, int is_day)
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

// ---- What deserves attention ------------------------------------------------

bool hot(float temperature, const dashboard_info_t *info)
{
    return !isnan(temperature) && temperature >= info->location->heat_f;
}

bool gusty(float gusts, const dashboard_info_t *info)
{
    return info->location->gust_mph > 0 && !isnan(gusts) && gusts >= info->location->gust_mph;
}

// Rain that deserves red: inches in a day, and in one hour.
#define HEAVY_DAY 2.0f
#define HEAVY_HOUR 0.3f

bool heavy_hour(float inches) { return !isnan(inches) && inches >= HEAVY_HOUR; }

bool heavy_day(const weather_t *w, int day)
{
    if (!isnan(w->day_precipitation[day]) && w->day_precipitation[day] >= HEAVY_DAY) return true;
    for (int i = 0; day == 0 && i < w->hours; i++)
        if (w->hour_time[i] < w->day_time[1] && heavy_hour(w->hour_precipitation[i])) return true;
    return false;
}

// The forecast's snow total often misses a dusting, so a day that is cold and wet enough counts as possible.
#define SNOW_POSSIBLE_LOW 36
#define SNOW_POSSIBLE_CHANCE 30

bool snow_weather(const weather_t *w)
{
    float coldest = NAN;
    for (int i = 0; i < w->hours; i++) coldest = fminf(coldest, w->hour_temperature[i]);  // Ignores NAN.
    return !(coldest > 36);
}

snow_t snow_on(const weather_t *w, int day)
{
    if (!isnan(w->day_snow[day]) && w->day_snow[day] >= 0.1f) return SNOW_FORECAST;
    return w->day_low[day] <= SNOW_POSSIBLE_LOW && w->day_probability[day] >= SNOW_POSSIBLE_CHANCE  // False for NAN.
        ? SNOW_POSSIBLE : SNOW_NONE;
}

void snowflake(canvas_t *cv, int cx, int cy, int size, int width, int ink)
{
    const float PI = 3.14159265f;
    for (int arm = 0; arm < 6; arm++) {
        float angle = PI * arm / 3 + PI / 2, c = cosf(angle), s = sinf(angle);
        canvas_line(cv, cx, cy, (int)lroundf(cx + size * c), (int)lroundf(cy + size * s), width, ink);
        for (int side = -1; side <= 1; side += 2) {
            float branch = angle + side * PI / 4, x = cx + 0.55f * size * c, y = cy + 0.55f * size * s;
            canvas_line(cv, (int)lroundf(x), (int)lroundf(y), (int)lroundf(x + 0.38f * size * cosf(branch)),
                        (int)lroundf(y + 0.38f * size * sinf(branch)), width, ink);
        }
    }
}

// Which days have snow, or could: "TUESDAY", "TUE, SAT", or "TUE TO SUN" for three or more in a row.
snow_t snow_days(const weather_t *w, char *out, size_t size)
{
    snow_t level = SNOW_NONE;
    for (int i = 0; i < WEATHER_DAYS; i++)
        if (snow_on(w, i) > level) level = snow_on(w, i);
    *out = 0;
    if (level == SNOW_NONE) return level;
    int count = 0, first = -1, last = 0;
    for (int i = 0; i < WEATHER_DAYS; i++)
        if (snow_on(w, i) == level) { count++; last = i; if (first < 0) first = i; }
    bool range = count > 2 && last - first + 1 == count;
    for (int i = first, shown = 0; i <= last && shown < 3; i++) {
        if (snow_on(w, i) != level || (range && i != first && i != last)) continue;
        char day[16];
        struct tm t = local(w, w->day_time[i]);
        strftime(day, sizeof(day), count == 1 ? "%A" : "%a", &t);
        for (char *c = day; *c; c++) *c = (char)toupper((unsigned char)*c);
        size_t used = strlen(out);
        snprintf(out + used, size - used, "%s%s%s", !shown ? "" : range ? " TO " : ", ", i ? day : "TODAY",
                 shown == 2 && count > 3 ? "..." : "");
        shown++;
    }
    return level;
}

// The most serious alert, in capitals, with "+2" when there are more. False when there are none.
bool alert_text(char *out, size_t size, const weather_t *w, const alerts_t *home, const dashboard_info_t *info)
{
    float hottest = -INFINITY, windiest = -INFINITY;
    for (int i = 0; i < w->hours; i++) {
        if (!isnan(w->hour_temperature[i])) hottest = fmaxf(hottest, w->hour_temperature[i]);
        if (!isnan(w->hour_gusts[i])) windiest = fmaxf(windiest, w->hour_gusts[i]);
    }
    char item[64] = "";
    int count = home->count, best = -1;
    for (int i = 0; i < home->count; i++) {
        int rank = strstr(home->event[i], "Warning") ? 3 : strstr(home->event[i], "Watch") ? 2 : 1;
        if (rank <= best) continue;
        best = rank;
        snprintf(item, sizeof(item), "%s", home->event[i]);
    }
    for (char *c = item; *c; c++) *c = (char)toupper((unsigned char)*c);
    if (hot(hottest, info) && ++count == 1) snprintf(item, sizeof(item), "HEAT TO %.0f" DEG "F", (double)hottest);
    if (gusty(windiest, info) && ++count == 1) snprintf(item, sizeof(item), "GUSTS TO %.0f MPH", (double)windiest);
    if (count > 1) snprintf(out, size, "%s  +%d", item, count - 1);
    else snprintf(out, size, "%s", item);
    return count > 0;
}

// The amount worth showing for a day: snow, heavy rain, strong gusts, or else total inches. True if it deserves red.
bool day_amount(char *out, size_t size, const weather_t *w, int day, const dashboard_info_t *info)
{
    if (snow_on(w, day) == SNOW_FORECAST) value(out, size, w->day_snow[day], "\" snow", 1);
    else if (heavy_day(w, day)) value(out, size, w->day_precipitation[day], "\" rain", 1);
    else if (gusty(w->day_gusts[day], info)) snprintf(out, size, "gust %.0f", (double)w->day_gusts[day]);
    else {
        value(out, size, w->day_precipitation[day], "\"", 2);
        return false;
    }
    return true;
}

// Every alert's name, in a smaller font if needed, then trimmed with "..." to fit. Returns the font.
const font_t *alert_names(char *out, size_t size, const alerts_t *alerts, int room)
{
    *out = 0;
    for (int i = 0; i < alerts->count; i++)
        snprintf(out + strlen(out), size - strlen(out), "%s%s", i ? ", " : "", alerts->event[i]);
    const font_t *font = canvas_text_width(&font_b13, out) <= room ? &font_b13 : &font_r11;
    size_t length = strlen(out);
    while (length && canvas_text_width(font, out) > room) {
        out[--length] = 0;
        if (length > 3) memcpy(out + length - 3, "...", 3);
    }
    return font;
}

// Greedy word wrap into at most max_lines lines; the last line ends in "..." if cut.
void wrapped(canvas_t *cv, int x, int y, int width, int line_height, int max_lines, const char *s,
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

// Lit part white, dark part black, as seen from the northern hemisphere.
void moon_disc(canvas_t *cv, int cx, int cy, int r, double phase)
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

void footer(canvas_t *cv, const dashboard_info_t *info)
{
    char text[96];
    rule(cv, 647);
    canvas_text(cv, 20, 653, info->location->credits, &font_r11, INK_BLACK, ALIGN_LEFT);
    if (info->screens > 1)
        snprintf(text, sizeof(text), "Screen %d of %d  " BULLET "  B next, Menu+ back", info->screen,
                 info->screens);
    else
        snprintf(text, sizeof(text), info->supply_mv > 4350 ? "Updates every 6 hours" : "Updates daily at midnight");
    canvas_text(cv, 940, 653, text, &font_r11, INK_BLACK, ALIGN_RIGHT);
}

// ---- Whole screens ----------------------------------------------------------

void render_dashboard(canvas_t *cv, const weather_t *w, const status_t *status, const alerts_t *alerts, time_t now,
                      const dashboard_info_t *info)
{
    canvas_clear(cv);
    info->layout->draw(cv, w, status, alerts, now, info);
}

void render_loading(canvas_t *cv, const location_t *location)
{
    char text[96];
    snprintf(text, sizeof(text), "Loading %s...", location->name);
    canvas_clear(cv);
    canvas_text(cv, 24, 14, text, canvas_text_width(&font_b24, text) > 450 ? &font_b18 : &font_b24, INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, 24, 42, "This takes about a minute.", &font_r12, INK_BLACK, ALIGN_LEFT);
}

void render_message(canvas_t *cv, const char *title, const char *line1, const char *line2,
                    const dashboard_info_t *info)
{
    canvas_clear(cv);
    canvas_text(cv, 20, 12, info->location->name, &font_b24, INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, 20, 42, info->location->detail, &font_r12, INK_BLACK, ALIGN_LEFT);
    battery(cv, 940, info->supply_mv);
    rule(cv, 63);
    canvas_text(cv, 480, 260, title, &font_b24, INK_RED, ALIGN_CENTER);
    if (line1) canvas_text(cv, 480, 310, line1, &font_r18, INK_BLACK, ALIGN_CENTER);
    if (line2) canvas_text(cv, 480, 340, line2, &font_r18, INK_BLACK, ALIGN_CENTER);
    footer(cv, info);
}
