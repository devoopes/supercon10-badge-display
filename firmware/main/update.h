#pragma once
#include <stdbool.h>

// Firmware updates over Wi-Fi, from a relay (../relay) on the same network.
//
// The badge sleeps with its radio off, so nothing can push to it directly. The relay holds
// an update until the badge's next wake. The badge checks in after fetching the weather,
// writes any new version to the spare app slot and restarts into it "on trial". The trial
// passes only if the new version joins Wi-Fi, gets the forecast, reaches the relay and
// refreshes the panel; otherwise the bootloader goes back to the old version.
//
// Only builds made by ./push-update have an identity and key. In others, these do nothing.

// True while running a new version that hasn't proved itself yet.
bool update_on_trial(void);
// On trial only: restarts (and so goes back to the old version) if the trial hangs.
void update_trial_watchdog(void);
// Checks in with the relay; Wi-Fi must be up. Returns true if the relay answered.
// With may_install, installs a waiting update and restarts, so it may not return.
bool update_check(int supply_mv, bool may_install);
// Ends a trial: keeps this version, or goes back to the old one (doesn't return).
void update_trial_end(bool passed);
