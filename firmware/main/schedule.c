#include "schedule.h"

#include <stdlib.h>

static bool known;

void schedule_init(const char *zone)
{
    known = zone[0];
    if (!known) return;
    setenv("TZ", zone, 1);
    tzset();
}

int schedule_offset(time_t when, int fallback)
{
    if (!known) return fallback;
    struct tm local, utc;
    localtime_r(&when, &local);
    gmtime_r(&when, &utc);
    int days = local.tm_year != utc.tm_year ? local.tm_year - utc.tm_year : local.tm_yday - utc.tm_yday;
    return ((days * 24 + local.tm_hour - utc.tm_hour) * 60 + local.tm_min - utc.tm_min) * 60;
}

unsigned schedule_next(time_t now, int fallback, bool usb)
{
    long period = usb ? 6 * 3600 : 86400;
    int offset = schedule_offset(now, fallback);
    long into = (long)((now + offset) % period);
    if (into < 0) into += period;
    long next = period - into;
    next += offset - schedule_offset(now + next, fallback);  // The clocks change before then.
    return next > 0 ? (unsigned)next : 1;
}
