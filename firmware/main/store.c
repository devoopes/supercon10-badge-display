#include "store.h"

#include <string.h>
#include "esp_app_desc.h"
#include "esp_flash.h"
#include "esp_log.h"
#include "esp_rom_crc.h"

#define SECTOR 4096
#define STORE_START 0x610000  // Just after ota_1 in partitions.csv. The flash is 8 MB, so the rest is unused.
_Static_assert(STORE_SLOT_BYTES + 64 <= SECTOR, "A copy and its header must fit in one sector");

static const char *TAG = "store";
typedef struct {
    uint32_t size, crc;
    uint8_t build[32];  // Which build saved it.
} header_t;

static header_t header_for(const void *data, size_t size)
{
    header_t header = {.size = size, .crc = esp_rom_crc32_le(0, data, size)};
    memcpy(header.build, esp_app_get_description()->app_elf_sha256, sizeof(header.build));
    return header;
}

bool store_load(int slot, void *data, size_t size)
{
    uint32_t address = STORE_START + slot * SECTOR;
    header_t found;
    if (slot < 0 || slot >= STORE_SLOTS || size > STORE_SLOT_BYTES) return false;
    if (esp_flash_read(NULL, &found, address, sizeof(found)) != ESP_OK || found.size != size) return false;
    if (esp_flash_read(NULL, data, address + sizeof(found), size) != ESP_OK) return false;
    header_t expected = header_for(data, size);
    return !memcmp(&found, &expected, sizeof(found));
}

bool store_save(int slot, const void *data, size_t size)
{
    uint32_t address = STORE_START + slot * SECTOR;
    if (slot < 0 || slot >= STORE_SLOTS || size > STORE_SLOT_BYTES) return false;
    header_t header = header_for(data, size);
    // The header goes last, so a copy cut short by a power loss is never read back.
    esp_err_t err = esp_flash_erase_region(NULL, address, SECTOR);
    if (err == ESP_OK) err = esp_flash_write(NULL, data, address + sizeof(header), size);
    if (err == ESP_OK) err = esp_flash_write(NULL, &header, address, sizeof(header));
    if (err != ESP_OK) ESP_LOGW(TAG, "Could not save place %d: %s", slot + 1, esp_err_to_name(err));
    return err == ESP_OK;
}
