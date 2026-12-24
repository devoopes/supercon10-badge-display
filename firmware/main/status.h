#pragma once
#include <stdbool.h>
#include <time.h>

// The status box at the bottom of a screen, from a road or train source (see sources/).
typedef enum {
    STATUS_UNKNOWN,   // Couldn't be read: red, with the phone number
    STATUS_CLEAR,     // Nothing reported: black
    STATUS_MINOR,     // Minor advisories only: black
    STATUS_ALERT,     // Restrictions or disruptions: red
    STATUS_SEVERE,    // Closed, chains, snow, or no service: red, heavy border
} status_level_t;

typedef struct {
    status_level_t level;
    char headline[64];   // e.g. "NO RESTRICTIONS REPORTED"
    char as_of[80];      // Source's own timestamp text, if any
    char text[600];      // Details, joined with " / "
} status_t;
