#pragma once
#include <stdbool.h>
#include <stddef.h>

// Saved copies of each place's data, in the part of the flash after the last partition. They survive deep
// sleep, RESET and a dead battery, so a button works without Wi-Fi. One 4 KB sector for each slot.
// A copy is only read back by the same build that saved it, so its layout always matches.
#define STORE_SLOTS 4
#define STORE_SLOT_BYTES 3072  // The most one copy can hold.
bool store_save(int slot, const void *data, size_t size);
bool store_load(int slot, void *data, size_t size);
