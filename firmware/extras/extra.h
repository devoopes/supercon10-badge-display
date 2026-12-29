#pragma once
// Extras: what a place shows in the corner of its screen, such as the moon or the tides. One .c file per
// extra in this folder, chosen by "extra" in config.yaml. CONTRIBUTING.md explains how to add one.
#include "layout.h"

struct extra {
    // Writes the address of a download: part 0, then 1, and so on. False when there are no more. NULL if it needs none.
    bool (*url)(int part, char *out, size_t size, const option_t *options, time_t now);
    // Reads the reply to one part into data, which holds EXTRA_BYTES and starts as zeros. False if it isn't what you
    // expect. A download that failed is never read, so with several parts, note in data which ones worked.
    bool (*read)(int part, const char *reply, time_t now, void *data);
    // Draws in the box from x, y to right, 115 high. w->extra has the data if w->extra_known, which means at least
    // one part was read. Say so if something is unavailable.
    void (*draw)(canvas_t *, int x, int y, int right, const weather_t *w, const option_t *options, time_t now);
};
