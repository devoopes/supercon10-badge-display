#pragma once
#include <stdint.h>
#include <time.h>
#include "fonts.h"
#include "weather.h"
#include "moon.h"
#include "alerts.h"
#include "location.h"
#include "status.h"

#define CANVAS_WIDTH 960
#define CANVAS_HEIGHT 672
#define CANVAS_PLANE_BYTES (CANVAS_WIDTH * CANVAS_HEIGHT / 8)

enum { INK_WHITE, INK_BLACK, INK_RED };
enum { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT };

// Two planes, row-major, MSB first, 1 = pigment. A pixel is never in both planes.
typedef struct {
    uint8_t *black, *red;
} canvas_t;

typedef struct layout layout_t;  // See layouts/layout.h

typedef struct {
    const location_t *location;
    int supply_mv;          // Regulator input; -1 when unknown.
    int screen, screens;    // Which screen this is, for the footer (1-based), and how many.
    const layout_t *layout;
} dashboard_info_t;

void canvas_clear(canvas_t *);
void canvas_pixel(canvas_t *, int x, int y, int ink);
void canvas_fill(canvas_t *, int x0, int y0, int x1, int y1, int ink);
void canvas_line(canvas_t *, int x0, int y0, int x1, int y1, int width, int ink);
void canvas_disc(canvas_t *, int cx, int cy, int r, int ink);
int canvas_text_width(const font_t *, const char *);
void canvas_text(canvas_t *, int x, int y, const char *, const font_t *, int ink, int align);

// Full dashboard. now is when the data was fetched (shown as "Updated").
// alerts: NWS alerts for home, then each region (1 + WEATHER_REGIONS entries).
void render_dashboard(canvas_t *, const weather_t *, const status_t *, const alerts_t *alerts, time_t now,
                      const dashboard_info_t *);
// Plain message screen for when no forecast has been shown yet.
// The quick note at the top left while the next place loads.
void render_loading(canvas_t *, const location_t *);
void render_message(canvas_t *, const char *title, const char *line1, const char *line2, const dashboard_info_t *);
