#include "update.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "update";
#define TRIAL_LIMIT_SECONDS 480  // A slow wake with every panel grace used is about 4 minutes.

bool update_on_trial(void)
{
    esp_ota_img_states_t state;
    return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
           state == ESP_OTA_IMG_PENDING_VERIFY;
}

static void trial_expired(void *arg)
{
    (void)arg;
    esp_restart();  // Still unproven, so the bootloader picks the old version.
}

void update_trial_watchdog(void)
{
    if (!update_on_trial()) return;
    ESP_LOGI(TAG, "New version on trial");
    esp_timer_handle_t timer;
    esp_timer_create_args_t args = {.callback = trial_expired, .name = "trial"};
    if (esp_timer_create(&args, &timer) == ESP_OK) esp_timer_start_once(timer, TRIAL_LIMIT_SECONDS * 1000000ULL);
}

#ifndef BADGE_IDENTITY

bool update_check(int supply_mv, bool may_install)
{
    (void)supply_mv;
    (void)may_install;
    return true;  // No relay to reach, so this can't fail a trial.
}

void update_trial_end(bool passed)
{
    if (!update_on_trial()) return;
    if (passed) esp_ota_mark_app_valid_cancel_rollback();
    else esp_ota_mark_app_invalid_rollback_and_reboot();
}

#else

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_http_client.h"
#include "esp_wifi.h"
#include "lwip/sockets.h"
#include "mbedtls/gcm.h"
#include "nvs.h"
#include "badge_identity.h"  // Written by ./push-update: BADGE_ID, BADGE_KEY, BADGE_TOKEN, RELAY_ADDRESS.

#define RELAY_PORT 3139
#define MAX_TRIES 3             // Failed trials of one version before giving up on it.
#define MIN_SUPPLY_MV 3600      // Don't start an update on a nearly flat battery.
#define DOWNLOAD_SECONDS 180

// Package made by ./push-update: this header, the encrypted app, then a 16-byte tag.
// AES-256-GCM with this badge's own key: the tag covers the header too, so nobody without
// the key (the relay included) can read the Wi-Fi passwords inside, change it, or make one.
typedef struct __attribute__((packed)) {
    char magic[4];      // "BWU1"
    char id[16];        // Padded with zeros, as is version.
    char version[32];
    uint32_t size;      // Little endian.
    uint8_t iv[12];
} package_header_t;
#define GCM_TAG_BYTES 16
_Static_assert(sizeof(package_header_t) == 68, "package header layout");
_Static_assert(sizeof(BADGE_ID) <= 16, "badge names are 15 characters at most");

static const uint8_t key[32] = BADGE_KEY;
static char relay[32];  // "192.0.2.1:3139"

// How many times a version has been tried, so a bad one isn't reinstalled every night.
static int load_tries(char *version, size_t capacity)
{
    nvs_handle_t handle;
    uint8_t tries = 0;
    version[0] = 0;
    if (nvs_open("update", NVS_READONLY, &handle) != ESP_OK) return 0;
    if (nvs_get_str(handle, "version", version, &capacity) != ESP_OK) version[0] = 0;
    else nvs_get_u8(handle, "tries", &tries);
    nvs_close(handle);
    return tries;
}

static esp_err_t store_tries(const char *version, int tries)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open("update", NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = nvs_set_str(handle, "version", version);
    if (err == ESP_OK) err = nvs_set_u8(handle, "tries", (uint8_t)tries);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

// Asks the local network where the relay is, so the same build works in either house.
// A fake relay gains nothing: packages it can't encrypt with this badge's key are refused.
static bool find_relay(void)
{
    static const char question[] = "badge-relay?", answer[] = "badge-relay!";
    int sock = socket(AF_INET, SOCK_DGRAM, 0), yes = 1;
    if (sock < 0) return false;
    struct timeval wait = {.tv_usec = 700000};
    setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait));
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(RELAY_PORT),
                             .sin_addr.s_addr = htonl(INADDR_BROADCAST)};
    bool found = false;
    for (int i = 0; i < 3 && !found; i++) {
        sendto(sock, question, sizeof(question) - 1, 0, (struct sockaddr *)&to, sizeof(to));
        char reply[32];
        struct sockaddr_in from;
        socklen_t length = sizeof(from);
        int count = recvfrom(sock, reply, sizeof(reply), 0, (struct sockaddr *)&from, &length);
        if (count == sizeof(answer) - 1 && !memcmp(reply, answer, count)) {
            char address[16];
            inet_ntoa_r(from.sin_addr, address, sizeof(address));
            snprintf(relay, sizeof(relay), "%s:%d", address, RELAY_PORT);
            found = true;
        }
    }
    close(sock);
    return found;
}

static esp_http_client_handle_t relay_client(const char *what, esp_http_client_method_t method)
{
    char url[96];
    snprintf(url, sizeof(url), "http://%s/v1/badge/%s/%s", relay, BADGE_ID, what);
    esp_http_client_config_t config = {.url = url, .method = method, .timeout_ms = 5000, .buffer_size = 2048};
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client) esp_http_client_set_header(client, "Authorization", "Bearer " BADGE_TOKEN);
    return client;
}

// Reports in. On success, `offered` is the waiting version, or empty.
static bool check_in(int supply_mv, char *offered, size_t capacity)
{
    const esp_app_desc_t *app = esp_app_get_description();
    wifi_ap_record_t ap = {0};
    esp_wifi_sta_get_ap_info(&ap);
    char tried[32], body[256], reply[256];
    int tries = load_tries(tried, sizeof(tried));
    bool failed = tries && strcmp(tried, app->version);
    int length = snprintf(body, sizeof(body),
                          "{\"version\":\"%s\",\"trial\":%s,\"battery_mv\":%d,\"rssi\":%d,\"failed\":\"%s\",\"tries\":%d}",
                          app->version, update_on_trial() ? "true" : "false", supply_mv, ap.rssi, failed ? tried : "",
                          failed ? tries : 0);
    offered[0] = 0;
    esp_http_client_handle_t client = relay_client("checkin", HTTP_METHOD_POST);
    if (!client) return false;
    esp_http_client_set_header(client, "Content-Type", "application/json");
    bool ok = false;
    if (esp_http_client_open(client, length) == ESP_OK && esp_http_client_write(client, body, length) == length &&
        esp_http_client_fetch_headers(client) >= 0) {
        int count = esp_http_client_read_response(client, reply, sizeof(reply) - 1);
        int status = esp_http_client_get_status_code(client);
        reply[count > 0 ? count : 0] = 0;
        cJSON *root = status == 200 ? cJSON_Parse(reply) : NULL;
        ok = cJSON_IsObject(root);
        const char *version = cJSON_GetStringValue(cJSON_GetObjectItem(root, "version"));
        if (version && strlen(version) < capacity) strcpy(offered, version);
        cJSON_Delete(root);
        if (!ok) ESP_LOGW(TAG, "Relay %s answered %d", relay, status);
    }
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return ok;
}

// Reads exactly `size` bytes.
static bool read_all(esp_http_client_handle_t client, void *buffer, int size, int64_t deadline)
{
    for (int used = 0; used < size;) {
        int count = esp_http_client_read(client, (char *)buffer + used, size - used);
        if (count <= 0 || esp_timer_get_time() > deadline) return false;
        used += count;
    }
    return true;
}

// Decrypts the package into the spare slot. The slot is only made bootable once the tag
// (all of it is genuine) and the app's own checksum both pass.
static esp_err_t install(const char *offered)
{
    enum { CHUNK = 4096 };
    const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
    if (!slot) return ESP_ERR_NOT_FOUND;  // Old single-slot layout: needs one USB flash.
    int64_t start = esp_timer_get_time(), deadline = start + DOWNLOAD_SECONDS * 1000000LL;
    esp_http_client_handle_t client = relay_client("firmware", HTTP_METHOD_GET);
    uint8_t *cipher = malloc(CHUNK), *plain = malloc(CHUNK);
    esp_ota_handle_t ota = 0;
    mbedtls_gcm_context gcm;
    mbedtls_gcm_init(&gcm);
    esp_err_t err = ESP_ERR_INVALID_RESPONSE;
    package_header_t header;
    if (!client || !cipher || !plain) { err = ESP_ERR_NO_MEM; goto done; }
    if (esp_http_client_open(client, 0) != ESP_OK || esp_http_client_fetch_headers(client) < 0 ||
        esp_http_client_get_status_code(client) != 200 || !read_all(client, &header, sizeof(header), deadline)) goto done;
    if (memcmp(header.magic, "BWU1", 4) || strncmp(header.id, BADGE_ID, sizeof(header.id)) ||
        strncmp(header.version, offered, sizeof(header.version)) || !header.size || header.size > slot->size) goto done;
    if (mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 256) ||
        mbedtls_gcm_starts(&gcm, MBEDTLS_GCM_DECRYPT, header.iv, sizeof(header.iv)) ||
        mbedtls_gcm_update_ad(&gcm, (const uint8_t *)&header, sizeof(header))) { err = ESP_FAIL; goto done; }
    if ((err = esp_ota_begin(slot, OTA_WITH_SEQUENTIAL_WRITES, &ota)) != ESP_OK) goto done;
    for (uint32_t left = header.size; left;) {
        int size = left < CHUNK ? (int)left : CHUNK;
        size_t made = 0;
        if (!read_all(client, cipher, size, deadline)) { err = ESP_ERR_TIMEOUT; goto done; }
        if (mbedtls_gcm_update(&gcm, cipher, size, plain, CHUNK, &made) || made != (size_t)size) { err = ESP_FAIL; goto done; }
        if ((err = esp_ota_write(ota, plain, size)) != ESP_OK) goto done;
        left -= size;
    }
    uint8_t sent[GCM_TAG_BYTES], actual[GCM_TAG_BYTES], difference = 0;
    size_t extra = 0;
    err = ESP_ERR_INVALID_CRC;
    if (!read_all(client, sent, sizeof(sent), deadline) ||
        mbedtls_gcm_finish(&gcm, NULL, 0, &extra, actual, sizeof(actual))) goto done;
    for (int i = 0; i < GCM_TAG_BYTES; i++) difference |= sent[i] ^ actual[i];
    if (difference) goto done;
    err = esp_ota_end(ota);
    ota = 0;
    if (err == ESP_OK) ESP_LOGI(TAG, "Downloaded %lu bytes in %lld ms", (unsigned long)header.size,
                                (long long)((esp_timer_get_time() - start) / 1000));
done:
    if (ota) esp_ota_abort(ota);
    mbedtls_gcm_free(&gcm);
    free(cipher);
    free(plain);
    if (client) {
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
    }
    if (err != ESP_OK) return err;
    char tried[32];
    int tries = load_tries(tried, sizeof(tried));
    // Counted before restarting, so even a version that crashes at once is counted. If it
    // can't be counted, don't install: a bad version could then loop forever.
    if ((err = store_tries(offered, strcmp(tried, offered) ? 1 : tries + 1)) != ESP_OK) return err;
    return esp_ota_set_boot_partition(slot);
}

bool update_check(int supply_mv, bool may_install)
{
    char offered[32], tried[32];
    bool reached = false;
    if (RELAY_ADDRESS[0]) {
        snprintf(relay, sizeof(relay), "%s", RELAY_ADDRESS);
        reached = check_in(supply_mv, offered, sizeof(offered));
    }
    if (!reached && find_relay()) reached = check_in(supply_mv, offered, sizeof(offered));
    const char *running = esp_app_get_description()->version;
    if (!reached) {
        ESP_LOGW(TAG, "No relay answered; staying on %s", running);
        return false;
    }
    ESP_LOGI(TAG, "Relay %s: running %s, offered %s", relay, running, offered[0] ? offered : "nothing");
    if (!offered[0] || !strcmp(offered, running) || !may_install || update_on_trial()) return true;
    if (load_tries(tried, sizeof(tried)) >= MAX_TRIES && !strcmp(tried, offered)) {
        ESP_LOGW(TAG, "%s failed %d times; not trying it again", offered, MAX_TRIES);
        return true;
    }
    if (supply_mv > 0 && supply_mv < MIN_SUPPLY_MV) {
        ESP_LOGW(TAG, "Battery too low to update (%d mV)", supply_mv);
        return true;
    }
    esp_err_t err = install(offered);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Restarting into %s", offered);
        fflush(stdout);
        esp_restart();
    }
    ESP_LOGE(TAG, "Update to %s not installed: %s", offered, esp_err_to_name(err));
    return true;
}

void update_trial_end(bool passed)
{
    if (!update_on_trial()) return;
    ESP_LOGI(TAG, "Trial %s", passed ? "passed; keeping this version" : "FAILED; going back to the old version");
    fflush(stdout);
    if (passed) {
        esp_ota_mark_app_valid_cancel_rollback();
        store_tries("", 0);
    } else {
        esp_ota_mark_app_invalid_rollback_and_reboot();
    }
}

#endif
