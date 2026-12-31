#pragma once
#include <stdbool.h>
#include <time.h>

// When a badge updates, by the clock where it lives: midnight, and with usb also 6 am, noon and 6 pm.
// The zone is a POSIX TZ string, such as "PST8PDT,M3.2.0,M11.1.0", so daylight saving needs no download.
// "" means config.yaml doesn't say, and then the fallback offset (seconds from UTC) is used.
void schedule_init(const char *zone);
int schedule_offset(time_t when, int fallback);
unsigned schedule_next(time_t now, int fallback, bool usb);  // Seconds until the next one, at least 1.
