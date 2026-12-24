#include "battery_log.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "nvs.h"

#define ENTRIES 180  // About six months of nightly wakes; 1.4 KB

static const char *TAG = "battery";
typedef struct {
    uint32_t when;
    uint16_t mv;
    char cause;
    uint8_t unused;
} entry_t;
static entry_t entries[ENTRIES];

// Returns how many entries were stored, oldest first.
static size_t load(nvs_handle_t handle)
{
    size_t size = sizeof(entries);
    if (nvs_get_blob(handle, "battery", entries, &size) != ESP_OK || size % sizeof(entry_t)) return 0;
    return size / sizeof(entry_t);
}

void battery_log_add(time_t when, int supply_mv, char cause)
{
    nvs_handle_t handle;
    if (supply_mv <= 0 || nvs_open("weather", NVS_READWRITE, &handle) != ESP_OK) return;
    size_t count = load(handle);
    if (count == ENTRIES) memmove(entries, entries + 1, --count * sizeof(entry_t));
    entries[count++] = (entry_t){.when = (uint32_t)when, .mv = (uint16_t)supply_mv, .cause = cause};
    esp_err_t err = nvs_set_blob(handle, "battery", entries, count * sizeof(entry_t));
    if (err == ESP_OK) err = nvs_commit(handle);
    if (err != ESP_OK) ESP_LOGW(TAG, "Could not save the battery log: %s", esp_err_to_name(err));
    nvs_close(handle);
}

void battery_log_print(void)
{
    nvs_handle_t handle;
    if (nvs_open("weather", NVS_READONLY, &handle) != ESP_OK) return;
    size_t count = load(handle);
    nvs_close(handle);
    for (size_t i = 0; i < count; i++)
        printf("BATTLOG %lu %u %c\n", (unsigned long)entries[i].when, entries[i].mv, entries[i].cause);
    printf("BATTLOG END %u\n", (unsigned)count);
    fflush(stdout);
}
