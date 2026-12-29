// The next new (or full) moon and the next major meteor shower, calculated on the badge.
#include "extra.h"
#include "meteors.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

// One moon date: the next new moon, or during a new moon the next full one. Then the next meteor shower.
static void draw(canvas_t *cv, int x, int y, int right, const weather_t *w, const option_t *options, time_t now)
{
    int meteors = y + 55;
    char text[48];
    moon_t moon;
    moon_compute(now, &moon);
    moon_event_t wanted = strcmp(moon.name, moon_event_name(MOON_NEW)) ? MOON_NEW : MOON_FULL;
    canvas_text(cv, x, y, "MOON", &font_b14, INK_BLACK, ALIGN_LEFT);
    for (int i = 0; i < 4; i++) {
        if (moon.next_event[i] != wanted) continue;
        struct tm t = local(w, moon.next_time[i]);
        strftime(text, sizeof(text), "%a %b %d", &t);
        canvas_text(cv, x, y + 21, moon_event_name(wanted), &font_r15, INK_BLACK, ALIGN_LEFT);
        canvas_text(cv, right, y + 21, text, &font_b15, INK_BLACK, ALIGN_RIGHT);
        break;
    }
    canvas_fill(cv, x, meteors - 9, right, meteors - 9, INK_BLACK);
    meteor_shower_t shower;
    meteors_next(now, w->utc_offset, &shower);
    struct tm evening = local(w, shower.evening), today = local(w, now);
    bool tonight = evening.tm_year == today.tm_year && evening.tm_yday == today.tm_yday;
    int ink = tonight ? INK_RED : INK_BLACK;
    canvas_text(cv, x, meteors, "METEOR SHOWER", &font_b14, INK_BLACK, ALIGN_LEFT);
    canvas_text(cv, x, meteors + 21, shower.name, &font_r15, ink, ALIGN_LEFT);
    if (tonight) strcpy(text, "Tonight");
    else strftime(text, sizeof(text), "%a %b %d", &evening);
    canvas_text(cv, right, meteors + 21, text, &font_b15, ink, ALIGN_RIGHT);
    snprintf(text, sizeof(text), "Up to %d an hour  " BULLET "  moon %d%% lit", shower.rate, (int)lround(shower.moon_lit * 100));
    canvas_text(cv, x, meteors + 42, text, &font_r12, INK_BLACK, ALIGN_LEFT);
}

const extra_t extra_moon = {.draw = draw};
