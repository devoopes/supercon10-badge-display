#pragma once
#include <stdbool.h>
#include <time.h>

// A small history of the supply voltage, one entry per wake, kept in NVS so it survives
// RESET and power loss (but not flashing the full image, which erases NVS).
// cause: 'T' nightly or retry timer, 'B' button, 'R' reset or power-up.
// NVS must be initialized. Wake voltages are sampled before Wi-Fi, so they're near resting.
void battery_log_add(time_t when, int supply_mv, char cause);
// Prints the history over USB as "BATTLOG <unix time> <mV> <cause>" lines, for ./battery.
void battery_log_print(void);
