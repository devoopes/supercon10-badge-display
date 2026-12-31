#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

// Full-screen refresh with the panel's built-in (OTP) waveform, ~31 s on driver B.
// Planes are 960x672, row-major, MSB = leftmost, 1 = pigment; never both set.
esp_err_t panel_show(const uint8_t *black, const uint8_t *red);

// Settings that differ between badges, for panel_show_with (bench diagnostics).
typedef struct {
    int power;     // GPIO48: -1 leave as an input, 0 drive low, 1 drive high.
    bool booster;  // Send the B1 booster setting (0x70) after reset.
    int timeout_ms;
    uint8_t bank;  // Waveform temperature bank, 0x50 + 2 * degrees C; 0 = 0x82 (25 C).
    // Change-only update (driver B, black and white only, under a second of drawing): the black
    // plane now on the panel. Only pixels that differ from it are driven, so nothing flashes and
    // red that doesn't change stays. Leaves light ghosting; follow with a full refresh.
    const uint8_t *shown_black;
} panel_options_t;
esp_err_t panel_show_with(const uint8_t *black, const uint8_t *red, const panel_options_t *options);

// Quick message (driver B only): clears the left half of the top NOTE_ROWS rows and draws them from `black`, in
// about 3 seconds. The rest of the picture stays. drive_ms is how long the ink is driven: 230 gives black, 150 dark
// gray and 80 gray. It leaves ghosts, so follow it with a full refresh.
#define NOTE_ROWS 64
esp_err_t panel_note(const uint8_t *black, int drive_ms);
