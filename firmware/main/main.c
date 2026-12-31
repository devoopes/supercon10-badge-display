// Standalone weather dashboard: the badge fetches the forecast, road or train status and NWS
// alerts itself, draws the dashboard, refreshes the panel and deep-sleeps until the next local
// midnight. A badge can show several locations. Every update fetches them all, so the B / Menu+
// buttons flip between them without Wi-Fi.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "esp_netif_sntp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_sleep.h"
#include "esp_heap_caps.h"
#include "nvs_flash.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "driver/rmt_tx.h"
#include "esp_system.h"
#include "soc/rtc_cntl_struct.h"
#include "panel.h"
#include "badge_config.h"  // Written by badge-config: this badge's places and Wi-Fi.
#include "battery_log.h"
#include "schedule.h"
#include "store.h"
#include "update.h"
#include "render.h"
#include "extra.h"
#include "nvs.h"

// Fetch once at boot, then every night just after local midnight; retry after failures.
#define MIDNIGHT_DELAY_SECONDS 120
#define RETRY_SECONDS 900
#define RESPONSE_LIMIT 262144  // Some status pages are long, and so is NWS alert text during big storms.
#define OTHERS_LIMIT_SECONDS 150  // Awake this long, start no more places: the rest keep their older data.
#define MAGIC 0x57454155u  // Change this when `saved` changes.
static const char *TAG = "weather";
static RTC_DATA_ATTR struct {
    uint32_t magic;
    uint32_t boots;
    int utc_offset;      // Where the badge lives. Only used if config.yaml has no timezone for it.
    bool shown;          // A dashboard or message has been drawn since power-up.
    time_t due;          // When the next daily update should happen; 0 while retrying a failed one.
    time_t wake_at;      // When the next timer wake is planned, by the badge's own clock.
    int screen;          // Which location is chosen.
    int drawn;           // Which location is on the panel; -1 if none.
    long day;            // The local date of the last wake, in days since 1970; 0 if not known.
    int retries;         // Failed fetches in a row, for backing off.
    // The sleep timer runs off an on-chip RC oscillator that can be several percent off
    // (an hour a day). Each timer wake compares the real time slept, from NTP, with what
    // was asked for, and corrects the next request.
    time_t slept_at;     // Real (NTP) time the last sleep started; 0 if the clock wasn't set.
    uint32_t asked;      // Seconds asked of the sleep timer.
    float clock_factor;  // Real seconds per timer second; 0 until measured.
} saved;
static bool clock_synced;

// Every update fetches all the badge's places and saves them in flash (store.h), so a button can show
// another place at once, with no Wi-Fi. The chosen place is saved in NVS.
#define MAX_SCREENS STORE_SLOTS
typedef struct {
    bool valid;
    time_t fetched;
    weather_t weather;
    status_t status;
    alerts_t alerts[1 + WEATHER_REGIONS];
} screen_data_t;
_Static_assert(sizeof(screen_data_t) <= STORE_SLOT_BYTES, "A place's data must fit in its slot");
static const location_t *const sites[] = BADGE_PLACES;
#define SCREENS ((int)(sizeof(sites) / sizeof(sites[0])))
_Static_assert(SCREENS >= 1 && SCREENS <= MAX_SCREENS, "BADGE_PLACES: 1 to MAX_SCREENS locations");
static screen_data_t *screens;  // One for each place, in PSRAM.
static EventGroupHandle_t wifi_events;
static bool wifi_initialized, wifi_started;
static unsigned reconnects;
static esp_event_handler_instance_t wifi_handler, ip_handler;
static const gpio_num_t held_rtc[] = {1, 3, 10, 11, 13, 21};
static const int held_levels[] = {1, 1, 0, 0, 1, 0};

typedef struct {
    const char *ssid, *password;
} network_t;
static const network_t networks[] = WIFI_NETWORKS;
#define NETWORK_COUNT (sizeof(networks) / sizeof(networks[0]))
static volatile bool attempting;  // Only retry disconnects during a join attempt.

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *event = data;
        ESP_LOGW(TAG, "Wi-Fi disconnect reason %d", event->reason);
        if (!attempting) return;
        if (reconnects++ < 2) esp_wifi_connect();
        else xEventGroupSetBits(wifi_events, 2);
    }
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = data;
        ESP_LOGI(TAG, "IP " IPSTR, IP2STR(&event->ip_info.ip));
        xEventGroupSetBits(wifi_events, 1);
    }
}

// One join attempt. WPA2 and WPA3 Personal (SAE, both PWE methods) are accepted.
static bool join(const network_t *network)
{
    size_t ssid_length = strlen(network->ssid), password_length = strlen(network->password);
    wifi_config_t config = {0};
    if (ssid_length > sizeof(config.sta.ssid) || password_length >= sizeof(config.sta.password)) {
        ESP_LOGE(TAG, "Wi-Fi \"%s\": name or password too long", network->ssid);
        return false;
    }
    memcpy(config.sta.ssid, network->ssid, ssid_length);
    memcpy(config.sta.password, network->password, password_length);
    config.sta.threshold.authmode = password_length ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    config.sta.pmf_cfg.capable = true;
    config.sta.pmf_cfg.required = false;
    config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    if (esp_wifi_set_config(WIFI_IF_STA, &config) != ESP_OK) return false;
    // Lengths only, never the password: confirms spaces and punctuation survived.
    ESP_LOGI(TAG, "Joining \"%s\" (password %u characters)", network->ssid, (unsigned)password_length);
    reconnects = 0;
    xEventGroupClearBits(wifi_events, 3);
    attempting = true;
    esp_wifi_connect();
    EventBits_t bits = xEventGroupWaitBits(wifi_events, 3, pdFALSE, pdFALSE, pdMS_TO_TICKS(20000));
    if (bits & 1) return true;
    attempting = false;
    esp_wifi_disconnect();
    vTaskDelay(pdMS_TO_TICKS(200));
    return false;
}

// Joins the first configured network that's in range, in the configured order; then
// tries the others too, which covers networks that don't broadcast their name.
static esp_err_t nvs_ready(void)
{
    static esp_err_t err = ESP_ERR_INVALID_STATE;
    if (err == ESP_OK) return err;
    err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    return err;
}

// The chosen screen, saved in NVS so RESET and power loss keep it. It's saved by the place's
// name, so changing the order of the screens in config.yaml doesn't change what a badge shows.
static void store_screen(int screen)
{
    nvs_handle_t handle;
    if (nvs_ready() == ESP_OK && nvs_open("weather", NVS_READWRITE, &handle) == ESP_OK) {
        nvs_set_str(handle, "place", sites[screen]->id);
        nvs_commit(handle);
        nvs_close(handle);
    }
}

static int load_screen(void)
{
    nvs_handle_t handle;
    char place[32] = "";
    size_t size = sizeof(place);
    int32_t number = -1;
    if (nvs_ready() == ESP_OK && nvs_open("weather", NVS_READONLY, &handle) == ESP_OK) {
        if (nvs_get_str(handle, "place", place, &size) != ESP_OK) place[0] = 0;
        nvs_get_i32(handle, "screen", &number);  // How versions before 2026-12-24 saved it.
        nvs_close(handle);
    }
    for (int i = 0; i < SCREENS; i++)
        if (!strcmp(place, sites[i]->id)) return i;
    if (!place[0] && number >= 0 && number < SCREENS) {
        store_screen((int)number);
        return (int)number;
    }
    // Never chosen, or that place is gone from this badge.
    return DEFAULT_SCREEN - 1;
}

static esp_err_t connect_wifi(void)
{
    esp_err_t err = nvs_ready();
    if (err != ESP_OK) return err;
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *netif = esp_netif_create_default_wifi_sta();
    if (!netif) return ESP_ERR_NO_MEM;
    esp_netif_set_hostname(netif, "billboard-weather");
    wifi_events = xEventGroupCreate();
    if (!wifi_events) return ESP_ERR_NO_MEM;
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if ((err = esp_wifi_init(&init)) != ESP_OK) return err;
    wifi_initialized = true;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL, &wifi_handler));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL, &ip_handler));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    if ((err = esp_wifi_start()) != ESP_OK) return err;
    wifi_started = true;
    esp_wifi_set_ps(WIFI_PS_NONE);

    bool visible[NETWORK_COUNT] = {0};
    uint16_t found = 20;
    wifi_ap_record_t *records = calloc(found, sizeof(wifi_ap_record_t));
    if (records && esp_wifi_scan_start(NULL, true) == ESP_OK && esp_wifi_scan_get_ap_records(&found, records) == ESP_OK)
        for (unsigned i = 0; i < NETWORK_COUNT; i++)
            for (unsigned j = 0; j < found; j++)
                if (!strcmp((const char *)records[j].ssid, networks[i].ssid)) {
                    visible[i] = true;
                    ESP_LOGI(TAG, "Found \"%s\", signal %d dBm, security %d", networks[i].ssid, records[j].rssi,
                             records[j].authmode);
                    break;
                }
    free(records);
    bool joined = false;
    for (int pass = 0; pass < 2 && !joined; pass++)
        for (unsigned i = 0; i < NETWORK_COUNT && !joined; i++)
            if (visible[i] == (pass == 0)) joined = join(&networks[i]);
    if (!joined) return ESP_ERR_WIFI_NOT_CONNECT;

    // Sync every wake: TLS needs the date, and the RTC drifts over a day of deep sleep.
    esp_sntp_config_t time_config = ESP_NETIF_SNTP_DEFAULT_CONFIG(NTP_SERVER);
    err = esp_netif_sntp_init(&time_config);
    if (err != ESP_OK) return err;
    err = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(10000));
    esp_netif_sntp_deinit();
    if (err != ESP_OK || time(NULL) < 1767225600) return ESP_ERR_TIMEOUT;
    clock_synced = true;
    return ESP_OK;
}

// After a long timer sleep, learn how fast the sleep timer runs (see saved.clock_factor).
static void calibrate_sleep_clock(void)
{
    if (!saved.slept_at || saved.asked < 3600) return;
    double slept = (double)(time(NULL) - saved.slept_at) - esp_timer_get_time() / 1e6;
    double ratio = slept / saved.asked;
    if (ratio < 0.8 || ratio > 1.25) {
        ESP_LOGW(TAG, "Sleep clock: ignoring odd measurement %.4f", ratio);
        return;
    }
    saved.clock_factor = saved.clock_factor > 0 ? (float)(0.5 * saved.clock_factor + 0.5 * ratio) : (float)ratio;
    ESP_LOGI(TAG, "Sleep clock: asked %lu s, slept %.0f s (x%.4f); factor now %.4f", (unsigned long)saved.asked, slept,
             ratio, saved.clock_factor);
}

static void stop_wifi(void)
{
    if (wifi_initialized) {
        esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_handler);
        esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, ip_handler);
        if (wifi_started) esp_wifi_stop();
        esp_wifi_deinit();
        wifi_initialized = wifi_started = false;
    }
}

// HTTPS GET verified against the public CA bundle. Handles chunked replies.
// start_is_enough: keep the start of a reply that's too long, instead of failing.
static esp_err_t https_get(const char *url, char *buffer, size_t capacity, size_t *used, bool start_is_enough)
{
    int64_t deadline = esp_timer_get_time() + 30000000;
    esp_http_client_config_t config = {.url = url, .timeout_ms = 15000, .buffer_size = 4096,
        .buffer_size_tx = 2048,  // The multi-location forecast URL is ~470 bytes.
        .user_agent = "BillboardWeather/1.0 (personal e-paper display)", .max_redirection_count = 3,
        .crt_bundle_attach = esp_crt_bundle_attach, .transport_type = HTTP_TRANSPORT_OVER_SSL};
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return ESP_ERR_NO_MEM;
    esp_http_client_set_header(client, "Connection", "close");
    *used = 0;
    esp_err_t result = esp_http_client_open(client, 0);
    if (result != ESP_OK) goto done;
    esp_http_client_fetch_headers(client);
    int status = esp_http_client_get_status_code(client);
    if (status != 200) {
        ESP_LOGW(TAG, "HTTP status %d from %.40s", status, url);
        result = ESP_FAIL;
        goto done;
    }
    for (;;) {
        if (esp_timer_get_time() > deadline) { result = ESP_ERR_TIMEOUT; goto done; }
        if (*used + 1 >= capacity) {
            if (!start_is_enough) result = ESP_ERR_INVALID_SIZE;
            buffer[*used] = 0;
            goto done;
        }
        int count = esp_http_client_read(client, buffer + *used, capacity - 1 - *used);
        if (count < 0) { result = ESP_ERR_INVALID_RESPONSE; goto done; }
        if (count == 0) break;
        *used += count;
    }
    if (!esp_http_client_is_complete_data_received(client)) result = ESP_ERR_INVALID_RESPONSE;
    buffer[*used] = 0;
done:
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return result;
}

// GPIO14 is ADC2 on ESP32-S3; sample and release it BEFORE Wi-Fi starts.
static int sample_supply_mv(void)
{
    adc_unit_t unit;
    adc_channel_t channel;
    adc_oneshot_unit_handle_t adc = NULL;
    adc_cali_handle_t calibration = NULL;
    int millivolts = -1;
    if (adc_oneshot_io_to_channel(14, &unit, &channel) != ESP_OK) return -1;
    adc_oneshot_unit_init_cfg_t init = {.unit_id = unit, .ulp_mode = ADC_ULP_MODE_DISABLE};
    if (adc_oneshot_new_unit(&init, &adc) != ESP_OK) return -1;
    adc_oneshot_chan_cfg_t config = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT};
    if (adc_oneshot_config_channel(adc, channel, &config) != ESP_OK) goto done;
    adc_cali_curve_fitting_config_t cal = {.unit_id = unit, .chan = channel,
        .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT};
    if (adc_cali_create_scheme_curve_fitting(&cal, &calibration) != ESP_OK) goto done;
    int values[32], raw;
    // Discard initial samples and allow the high-impedance divider to settle.
    for (int i = 0; i < 4; i++) {
        adc_oneshot_read(adc, channel, &raw);
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    for (int i = 0; i < 32; i++) {
        if (adc_oneshot_read(adc, channel, &raw) != ESP_OK ||
            adc_cali_raw_to_voltage(calibration, raw, &values[i]) != ESP_OK) goto done;
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    // Trim both tails before averaging to reduce ADC outliers.
    for (int i = 1; i < 32; i++) {
        int value = values[i], j = i - 1;
        while (j >= 0 && values[j] > value) { values[j + 1] = values[j]; j--; }
        values[j + 1] = value;
    }
    int sum = 0;
    for (int i = 4; i < 28; i++) sum += values[i];
    millivolts = (sum * 2 + 12) / 24;  // Board's 1:2 divider senses regulator input.
done:
    if (calibration) adc_cali_delete_scheme_curve_fitting(calibration);
    adc_oneshot_del_unit(adc);
    return millivolts;
}

// ---- Status LEDs --------------------------------------------------------------
// The eight WS2812s show progress after RESET or power-up: finished steps blue, the
// current step amber, a failed step red. Nightly timer wakes stay dark.
enum { STEP_START, STEP_WIFI, STEP_FORECAST, STEP_ROAD, STEP_OTHERS, STEP_SCREEN };
#define LED_COUNT 8
#define LED_LEVEL 8  // Of 255: plenty indoors, and very little current.
static rmt_channel_handle_t led_channel;
static rmt_encoder_handle_t led_encoder;
static bool leds_enabled;

static void leds_write(const uint8_t rgb[LED_COUNT][3])
{
    if (!led_channel) return;
    rmt_symbol_word_t symbols[LED_COUNT * 24];
    static const int order[3] = {1, 0, 2};  // WS2812 wants green, red, blue.
    for (int led = 0; led < LED_COUNT; led++)
        for (int c = 0; c < 3; c++)
            for (int bit = 0; bit < 8; bit++) {
                bool one = rgb[led][order[c]] & (0x80 >> bit);
                symbols[(led * 3 + c) * 8 + bit] = (rmt_symbol_word_t){
                    .level0 = 1, .duration0 = one ? 9 : 3, .level1 = 0, .duration1 = one ? 3 : 9};
            }
    rmt_transmit_config_t tx = {.loop_count = 0, .flags.eot_level = 0};
    if (rmt_transmit(led_channel, led_encoder, symbols, sizeof(symbols), &tx) == ESP_OK)
        rmt_tx_wait_all_done(led_channel, 100);
}

static void leds_init(bool enabled)
{
    gpio_set_direction(GPIO_NUM_1, GPIO_MODE_OUTPUT);
    gpio_set_level(GPIO_NUM_1, 1);  // Status LED active low: off.
    rmt_tx_channel_config_t config = {.gpio_num = GPIO_NUM_38, .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10000000, .mem_block_symbols = 64, .trans_queue_depth = 1};
    rmt_copy_encoder_config_t copy_config = {};
    if (rmt_new_tx_channel(&config, &led_channel) != ESP_OK ||
        rmt_new_copy_encoder(&copy_config, &led_encoder) != ESP_OK || rmt_enable(led_channel) != ESP_OK) {
        if (led_encoder) rmt_del_encoder(led_encoder);
        if (led_channel) rmt_del_channel(led_channel);
        led_channel = NULL;
        led_encoder = NULL;
        return;
    }
    leds_enabled = enabled;
    static const uint8_t dark[LED_COUNT][3];
    leds_write(dark);
}

// Steps before `step` blue; `step` amber, or red when failed.
static void leds_step(int step, bool failed)
{
    if (!leds_enabled) return;
    uint8_t rgb[LED_COUNT][3] = {0};
    for (int i = 0; i < step; i++) rgb[i][2] = LED_LEVEL;
    rgb[step][0] = LED_LEVEL;
    rgb[step][1] = failed ? 0 : LED_LEVEL / 2;
    leds_write(rgb);
}

// Green flash on success, or the failed step in red, then everything off.
static void leds_finish(int failed_step)
{
    if (!leds_enabled) return;
    if (failed_step >= 0) {
        leds_step(failed_step, true);
        vTaskDelay(pdMS_TO_TICKS(3000));
    } else {
        uint8_t rgb[LED_COUNT][3] = {0};
        for (int i = 0; i < LED_COUNT; i++) rgb[i][1] = LED_LEVEL;
        leds_write(rgb);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

static void leds_close(void)
{
    static const uint8_t dark[LED_COUNT][3];
    leds_write(dark);
    if (led_channel) {
        rmt_disable(led_channel);
        rmt_del_channel(led_channel);
        led_channel = NULL;
    }
    if (led_encoder) {
        rmt_del_encoder(led_encoder);
        led_encoder = NULL;
    }
    gpio_set_direction(GPIO_NUM_38, GPIO_MODE_OUTPUT);
    gpio_set_level(GPIO_NUM_38, 0);
}

static void release_holds(void)
{
    gpio_deep_sleep_hold_dis();
    gpio_hold_dis(GPIO_NUM_38);
    gpio_hold_dis(GPIO_NUM_47);
    // Keep the panel supply off (high) while the hold lets go, so it never floats.
    gpio_set_level(GPIO_NUM_48, 1);
    gpio_set_direction(GPIO_NUM_48, GPIO_MODE_OUTPUT);
    gpio_hold_dis(GPIO_NUM_48);
    for (unsigned i = 0; i < sizeof(held_rtc) / sizeof(held_rtc[0]); i++) {
        rtc_gpio_hold_dis(held_rtc[i]);
        rtc_gpio_deinit(held_rtc[i]);
    }
    for (int pin = 15; pin <= 16; pin++) {
        rtc_gpio_hold_dis(pin);
        rtc_gpio_deinit(pin);
        gpio_set_direction(pin, GPIO_MODE_INPUT);
        gpio_set_pull_mode(pin, GPIO_PULLUP_ONLY);
    }
}

// Wakes on the timer (midnight, or a retry) and, with more than one screen, on the
// B (GPIO16) or Menu+ (GPIO15) button to switch screens.
static bool on_usb;

static void sleep_now(unsigned seconds)
{
    update_trial_end(false);  // Sleeping without having passed: back to the old version.
    stop_wifi();
    if (on_usb) battery_log_print();  // Again, in case the reader connected after the first.
    leds_close();
    if (SCREENS > 1) {
        // A held button must not trigger an immediate wake loop.
        for (int i = 0; i < 40 && (!gpio_get_level(15) || !gpio_get_level(16)); i++) vTaskDelay(pdMS_TO_TICKS(25));
        uint64_t wake_pins = 0;
        for (int pin = 15; pin <= 16; pin++) {
            if (gpio_get_level(pin)) wake_pins |= 1ULL << pin;
            rtc_gpio_init(pin);
            rtc_gpio_set_direction(pin, RTC_GPIO_MODE_INPUT_ONLY);
            rtc_gpio_pullup_en(pin);
            rtc_gpio_pulldown_dis(pin);
        }
        if (wake_pins) ESP_ERROR_CHECK(esp_sleep_enable_ext1_wakeup(wake_pins, ESP_EXT1_WAKEUP_ANY_LOW));
    }
    double factor = saved.clock_factor > 0 ? saved.clock_factor : 1.0;
    saved.asked = (uint32_t)(seconds / factor);
    if (saved.asked < 1) saved.asked = 1;
    saved.slept_at = clock_synced ? time(NULL) : 0;
    ESP_ERROR_CHECK(esp_sleep_enable_timer_wakeup((uint64_t)saved.asked * 1000000));
    for (unsigned i = 0; i < sizeof(held_rtc) / sizeof(held_rtc[0]); i++) {
        rtc_gpio_init(held_rtc[i]);
        rtc_gpio_set_direction(held_rtc[i], RTC_GPIO_MODE_OUTPUT_ONLY);
        rtc_gpio_set_level(held_rtc[i], held_levels[i]);
        rtc_gpio_hold_en(held_rtc[i]);
    }
    gpio_set_direction(GPIO_NUM_47, GPIO_MODE_OUTPUT);
    gpio_set_level(GPIO_NUM_47, 0);
    gpio_hold_en(GPIO_NUM_47);
    gpio_hold_en(GPIO_NUM_38);
    // The panel supply's P-channel switch has no pull-up; latch it off for the whole sleep.
    gpio_set_direction(GPIO_NUM_48, GPIO_MODE_OUTPUT);
    gpio_set_level(GPIO_NUM_48, 1);
    gpio_hold_en(GPIO_NUM_48);
    gpio_deep_sleep_hold_en();
    ESP_LOGI(TAG, "Deep sleep %u seconds (timer %lu s, clock factor %.4f); awake %lld ms", seconds,
             (unsigned long)saved.asked, factor, (long long)(esp_timer_get_time() / 1000));
    fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_deep_sleep_start();
}

// Seconds from now until the next daily update: just after midnight where the badge lives (schedule.h),
// and on USB also just after 6 am, noon and 6 pm.
static unsigned until_update(time_t now, bool usb)
{
    return schedule_next(now, saved.utc_offset, usb) + MIDNIGHT_DELAY_SECONDS;
}

// The panel's full refresh holds its rails up for ~30 s and dips VDD far enough to
// trip the brownout reset on this board (the upstream drag-and-drop firmware notes
// the same). Hold the detector off for the refresh only, then restore it.
static uint32_t brownout_saved, brownout_interrupts;

static void brownout_hold_off(void)
{
    brownout_saved = RTCCNTL.brown_out.val;
    brownout_interrupts = RTCCNTL.int_ena.val;
    RTCCNTL.brown_out.rst_ena = 0;
    RTCCNTL.brown_out.ana_rst_en = 0;
    RTCCNTL.brown_out.ena = 0;
    RTCCNTL.int_ena.rtc_brown_out = 0;
    RTCCNTL.int_clr.rtc_brown_out = 1;
}

static void brownout_restore(void)
{
    RTCCNTL.int_clr.rtc_brown_out = 1;
    RTCCNTL.brown_out.val = brownout_saved;
    RTCCNTL.int_ena.val = brownout_interrupts;
}

static bool show(canvas_t *cv)
{
    ESP_LOGI(TAG, "Starting full black/red refresh (Wi-Fi off)");
    brownout_hold_off();
    esp_err_t result = panel_show(cv->black, cv->red);
    vTaskDelay(pdMS_TO_TICKS(200));  // Let the supply recover before re-arming the detector.
    brownout_restore();
    ESP_LOGI(TAG, "Panel refresh: %s", esp_err_to_name(result));
    return result == ESP_OK;
}

#ifdef FAST_TEST
// Bench test, no Wi-Fi: a full refresh at the stock 25 C setting, three pairs of change-only
// updates to the footer, then a full refresh at the 31 C setting, which should scan faster.
// Compare the two full screens by eye; timings are in the serial log.
static esp_err_t test_refresh(const char *name, const canvas_t *cv, const panel_options_t *options)
{
    ESP_LOGI(TAG, "=== %s ===", name);
    int64_t start = esp_timer_get_time();
    brownout_hold_off();
    esp_err_t result = panel_show_with(cv->black, cv->red, options);
    vTaskDelay(pdMS_TO_TICKS(200));
    brownout_restore();
    ESP_LOGI(TAG, "=== %s: %s, %lld ms ===", name, esp_err_to_name(result),
             (long long)((esp_timer_get_time() - start) / 1000));
    return result;
}

static void fast_test(canvas_t *cv, const dashboard_info_t *info)
{
    canvas_t loading = {heap_caps_malloc(CANVAS_PLANE_BYTES, MALLOC_CAP_SPIRAM),
                        heap_caps_malloc(CANVAS_PLANE_BYTES, MALLOC_CAP_SPIRAM)};
    panel_options_t full = {.power = 0, .booster = true, .timeout_ms = 240000};
    bool ok = loading.black && loading.red;
    if (ok) {
        render_message(cv, "Refresh test: 25 C setting", "Take a photo of this screen.",
                       "The footer should now change six times without the screen flashing.", info);
        canvas_fill(cv, 240, 400, 470, 560, INK_BLACK);
        canvas_fill(cv, 490, 400, 720, 560, INK_RED);
        ok = test_refresh("Full, 25 C", cv, &full) == ESP_OK;
    }
    if (ok) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        memcpy(loading.black, cv->black, CANVAS_PLANE_BYTES);
        memcpy(loading.red, cv->red, CANVAS_PLANE_BYTES);
        canvas_fill(&loading, 0, 649, 960, 672, INK_WHITE);
        canvas_text(&loading, 480, 651, "Loading next place...", &font_b14, INK_BLACK, ALIGN_CENTER);
        for (int i = 0; ok && i < 6; i++) {
            const canvas_t *from = i % 2 ? &loading : cv, *to = i % 2 ? cv : &loading;
            panel_options_t change = {.power = 0, .booster = true, .timeout_ms = 60000, .bank = 0x84,
                                      .shown_black = from->black};
            ok = test_refresh(i % 2 ? "Fast, footer back" : "Fast, loading", to, &change) == ESP_OK;
            vTaskDelay(pdMS_TO_TICKS(2000));
        }
        vTaskDelay(pdMS_TO_TICKS(15000));  // Time to look for ghosting in the footer.
    }
    if (ok) {
        render_message(cv, "Refresh test: 31 C setting", "Compare the black and red with the first photo.",
                       "Test finished.", info);
        canvas_fill(cv, 240, 400, 470, 560, INK_BLACK);
        canvas_fill(cv, 490, 400, 720, 560, INK_RED);
        full.bank = 0x8E;
        ok = test_refresh("Full, 31 C", cv, &full) == ESP_OK;
    }
    leds_finish(ok ? -1 : STEP_SCREEN);
    ESP_LOGI(TAG, "Fast test %s; sleeping until RESET", ok ? "finished" : "FAILED");
    fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_deep_sleep_start();
}
#endif

#ifdef PANEL_DIAGNOSTIC
// Bench test: try each panel setting in turn, drawing its number, until one works.
static void panel_diagnostic(const dashboard_info_t *info)
{
    static const panel_options_t variants[] = {
        {.power = -1, .booster = false, .timeout_ms = 60000},
        {.power = -1, .booster = true, .timeout_ms = 60000},
        {.power = 0, .booster = false, .timeout_ms = 60000},
        {.power = 0, .booster = true, .timeout_ms = 60000},
    };
    canvas_t cv = {heap_caps_malloc(CANVAS_PLANE_BYTES, MALLOC_CAP_SPIRAM),
                   heap_caps_malloc(CANVAS_PLANE_BYTES, MALLOC_CAP_SPIRAM)};
    for (int v = 0; v < 4; v++) {
        char title[32], line[96];
        snprintf(title, sizeof(title), "PANEL TEST V%d", v + 1);
        snprintf(line, sizeof(line), "GPIO48 %s, booster setting %s", variants[v].power < 0 ? "left alone" : "driven low",
                 variants[v].booster ? "sent" : "not sent");
        render_message(&cv, title, line, "If you can read this, this setting works.", info);
        canvas_fill(&cv, 380, 380, 580, 560, INK_RED);
        canvas_fill(&cv, 400, 400, 560, 540, INK_WHITE);
        canvas_text(&cv, 480, 430, title + 12, &font_b24, INK_BLACK, ALIGN_CENTER);
        uint8_t rgb[LED_COUNT][3] = {0};
        for (int i = 0; i <= v; i++) rgb[i][0] = LED_LEVEL;
        leds_write(rgb);
        ESP_LOGI(TAG, "=== Panel test V%d ===", v + 1);
        brownout_hold_off();
        esp_err_t result = panel_show_with(cv.black, cv.red, &variants[v]);
        vTaskDelay(pdMS_TO_TICKS(200));
        brownout_restore();
        ESP_LOGI(TAG, "=== Panel test V%d: %s ===", v + 1, esp_err_to_name(result));
        if (result == ESP_OK) break;
    }
    leds_close();
    ESP_LOGI(TAG, "Panel tests done; sleeping until RESET");
    fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_deep_sleep_start();
}
#endif

// Fetches the forecast, status box and NWS alerts for one location. The LEDs follow along only for the
// place that's about to be drawn (main).
static esp_err_t fetch_location(int index, screen_data_t *data, char *response, time_t now, bool main, int *failed_step)
{
    const location_t *loc = sites[index];
    if (main) leds_step(STEP_FORECAST, false);
    size_t used = 0;
    char url[768];
    snprintf(url, sizeof(url), "https://api.open-meteo.com" WEATHER_PATH_FORMAT, loc->latitudes, loc->longitudes,
             loc->elevations);
    esp_err_t result = https_get(url, response, RESPONSE_LIMIT, &used, false);
    data->valid = result == ESP_OK && weather_parse(response, &data->weather);
    ESP_LOGI(TAG, "%s forecast: %s, %u bytes, parsed %d", loc->name, esp_err_to_name(result), (unsigned)used, data->valid);
    if (!data->valid && *failed_step < 0) *failed_step = STEP_FORECAST;
    if (data->valid && loc->low_model) correct_lows(&data->weather, loc->low_model);

    // Only for layouts that show it. A failure just shows as "--".
    if (data->valid && BADGE_LAYOUT.air) {
        snprintf(url, sizeof(url), "https://air-quality-api.open-meteo.com" AIR_PATH_FORMAT,
                 (int)strcspn(loc->latitudes, ","), loc->latitudes, (int)strcspn(loc->longitudes, ","), loc->longitudes);
        result = https_get(url, response, RESPONSE_LIMIT, &used, false);
        if (result == ESP_OK) data->weather.air_quality = air_parse(response);
        ESP_LOGI(TAG, "%s air quality: %s, index %.0f", loc->name, esp_err_to_name(result), (double)data->weather.air_quality);
        result = ESP_OK;
    }

    for (int part = 0; data->valid && BADGE_LAYOUT.extra && loc->extra->url
                       && loc->extra->url(part, url, sizeof(url), loc->extra_options, now); part++) {
        esp_err_t got = https_get(url, response, RESPONSE_LIMIT, &used, false);
        bool read = got == ESP_OK && loc->extra->read(part, response, now, data->weather.extra);
        data->weather.extra_known |= read;
        ESP_LOGI(TAG, "%s extra %d: %s, parsed %d", loc->name, part, esp_err_to_name(got), read);
    }

    // The status box is independent: a failure shows as "status unavailable" in red.
    if (main) leds_step(STEP_ROAD, false);
    esp_err_t status_result = https_get(loc->status_url, response, RESPONSE_LIMIT, &used, loc->source->newest_first);
    source_read(loc->source, status_result == ESP_OK ? response : NULL, loc->options, now, &data->status);
    ESP_LOGI(TAG, "%s status: %s, %u bytes, level %d (%s)", loc->name, esp_err_to_name(status_result), (unsigned)used,
             data->status.level, data->status.headline);
    if (data->status.level == STATUS_UNKNOWN && *failed_step < 0) *failed_step = STEP_ROAD;

    // NWS alerts for home and each region, where the location asks for them.
    memset(data->alerts, 0, sizeof(data->alerts));
    for (int i = 0; i < 1 + WEATHER_REGIONS; i++) {
        if (!loc->alert_points[i]) continue;
        char alert_url[160];
        snprintf(alert_url, sizeof(alert_url), ALERTS_HOST ALERTS_PATH_FORMAT, loc->alert_points[i]);
        if (https_get(alert_url, response, RESPONSE_LIMIT, &used, false) == ESP_OK) alerts_parse(response, &data->alerts[i]);
        ESP_LOGI(TAG, "Alerts %s: checked %d, %d active%s%s", loc->alert_points[i], data->alerts[i].checked,
                 data->alerts[i].count, data->alerts[i].count ? ", first: " : "",
                 data->alerts[i].count ? data->alerts[i].event[0] : "");
    }
    return data->valid ? ESP_OK : (result == ESP_OK ? ESP_ERR_INVALID_RESPONSE : result);
}

// Fetches one place and saves it. After a failure its older data stays.
static esp_err_t update_place(int index, char *response, time_t now, bool main, int *failed_step)
{
    screen_data_t *data = heap_caps_calloc(1, sizeof(*data), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!data) return ESP_ERR_NO_MEM;
    esp_err_t result = fetch_location(index, data, response, now, main, failed_step);
    if (result == ESP_OK) {
        data->fetched = now;
        screens[index] = *data;
        bool kept = store_save(index, data, sizeof(*data));
        ESP_LOGI(TAG, "%s: %s", sites[index]->name, kept ? "saved" : "not saved");
    }
    free(data);
    return result;
}

// Whether a place's data is from before the last scheduled update, or a new day has begun there since.
static bool is_old(const screen_data_t *data, time_t now)
{
    int offset = data->weather.utc_offset;
    return now >= data->fetched + (time_t)until_update(data->fetched, on_usb)
        || (now + offset) / 86400 != (data->fetched + offset) / 86400;
}

// Draws one screen from its data. Returns false if there is none.
static bool draw_screen(canvas_t *cv, int index, int supply_mv)
{
    const screen_data_t *data = &screens[index];
    if (!data->valid) return false;
    dashboard_info_t info = {sites[index], supply_mv, index + 1, SCREENS, &BADGE_LAYOUT};
    render_dashboard(cv, &data->weather, &data->status, data->alerts, data->fetched, &info);
    return true;
}

void app_main(void)
{
    esp_log_level_set("wifi", ESP_LOG_WARN);
    esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
    bool woke = cause == ESP_SLEEP_WAKEUP_TIMER || cause == ESP_SLEEP_WAKEUP_EXT1;
    if (saved.magic != MAGIC || !woke) {
        memset(&saved, 0, sizeof(saved));
        saved.magic = MAGIC;
        saved.utc_offset = -8 * 3600;
        saved.drawn = -1;
    }
    schedule_init(BADGE_TIMEZONE);
    saved.screen = load_screen();
    saved.boots++;
    release_holds();
    // Restarted by the firmware itself: into an update, or back from one that failed.
    bool restarted = esp_reset_reason() == ESP_RST_SW;
    update_trial_watchdog();
    // RESET, power-up and buttons light the LEDs. Updates mostly happen at midnight, so not those.
    leds_init(cause != ESP_SLEEP_WAKEUP_TIMER && !restarted);
    leds_step(STEP_START, false);
    int supply_mv = sample_supply_mv();
    ESP_LOGI(TAG, "Boot %lu, wake cause %d, reset reason %d, supply %d mV, screen %d of %d", (unsigned long)saved.boots,
             cause, esp_reset_reason(), supply_mv, saved.screen + 1, SCREENS);
    canvas_t cv = {heap_caps_malloc(CANVAS_PLANE_BYTES, MALLOC_CAP_SPIRAM),
                   heap_caps_malloc(CANVAS_PLANE_BYTES, MALLOC_CAP_SPIRAM)};
    if (!cv.black || !cv.red) {
        ESP_LOGE(TAG, "Out of memory");
        sleep_now(RETRY_SECONDS);
    }
#ifdef FAST_TEST
    dashboard_info_t test_info = {sites[0], supply_mv, 1, SCREENS};
    fast_test(&cv, &test_info);
#endif
#ifdef PANEL_DIAGNOSTIC
    dashboard_info_t diagnostic_info = {sites[0], supply_mv, 1, 1};
    panel_diagnostic(&diagnostic_info);
#endif

    on_usb = supply_mv > 4350;
    screens = heap_caps_calloc(SCREENS, sizeof(screen_data_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!screens) {
        ESP_LOGE(TAG, "Out of memory");
        sleep_now(RETRY_SECONDS);
    }
    for (int i = 0; i < SCREENS; i++)
        if (!store_load(i, &screens[i], sizeof(screens[i]))) memset(&screens[i], 0, sizeof(screens[i]));

    // Button: B (GPIO16) goes to the next location, Menu+ (GPIO15) to the previous one,
    // drawn from its saved data without Wi-Fi. It stays until midnight, when the badge goes back to its
    // start screen. (A and Menu- are on GPIO39/40, which can't wake
    // the chip from deep sleep.)
    if (cause == ESP_SLEEP_WAKEUP_EXT1) {
        uint64_t pins = esp_sleep_get_ext1_wakeup_status();
        bool back = (pins & (1ULL << GPIO_NUM_15)) && !(pins & (1ULL << GPIO_NUM_16));
        saved.screen = (saved.screen + (back ? SCREENS - 1 : 1)) % SCREENS;
        store_screen(saved.screen);
        ESP_LOGI(TAG, "Button: switching to %s", sites[saved.screen]->name);
        // Data that missed an update is fetched again first, unless the last try failed too: then there's
        // probably no Wi-Fi here, and the next try stays when it was.
        const screen_data_t *data = &screens[saved.screen];
        time_t now = time(NULL);
        if (data->valid && (saved.retries || !is_old(data, now))) {
            if (now > 1767225600) battery_log_add(now, supply_mv, 'B');
            leds_step(STEP_SCREEN, false);
            draw_screen(&cv, saved.screen, supply_mv);
            bool shown = show(&cv);
            if (shown) {
                saved.shown = true;
                saved.drawn = saved.screen;
            }
            now = time(NULL);
            unsigned next = until_update(now, on_usb);
            if (saved.retries) next = saved.wake_at > now + 60 ? (unsigned)(saved.wake_at - now) : 60;
            else saved.due = now + next;
            saved.wake_at = now + next;
            leds_finish(shown ? -1 : STEP_SCREEN);
            sleep_now(next);
        }
        if (FAST_DRIVE_MS) {
            render_loading(&cv, sites[saved.screen]);
            brownout_hold_off();
            esp_err_t note = panel_note(cv.black, FAST_DRIVE_MS);
            vTaskDelay(pdMS_TO_TICKS(200));
            brownout_restore();
            ESP_LOGI(TAG, "Loading note: %s", esp_err_to_name(note));
        }
    }

    int failed_step = -1;
    leds_step(STEP_WIFI, false);
    esp_err_t result = connect_wifi();
    if (result != ESP_OK) failed_step = STEP_WIFI;
    if (result == ESP_OK && cause == ESP_SLEEP_WAKEUP_TIMER) calibrate_sleep_clock();
    time_t now = time(NULL);
    // Log the battery once per wake. Without NTP the clock still runs from the last sync;
    // before any sync there's no date to log against.
    if (now > 1767225600 && !restarted)
        battery_log_add(now, supply_mv, cause == ESP_SLEEP_WAKEUP_TIMER ? 'T' : cause == ESP_SLEEP_WAKEUP_EXT1 ? 'B' : 'R');
    if (on_usb) battery_log_print();  // On USB, so someone may be listening (./battery).
    // The RTC can run fast in deep sleep. A wake that lands before the update is due is early, so go back to
    // sleep without fetching.
    if (result == ESP_OK && cause == ESP_SLEEP_WAKEUP_TIMER && now < saved.due - MIDNIGHT_DELAY_SECONDS && !TEST_SLEEP_SECONDS) {
        ESP_LOGI(TAG, "Woke early; sleeping until the update is due");
        saved.wake_at = saved.due;
        sleep_now((unsigned)(saved.due - now));
    }

    // Each new day starts on the badge's own screen. A retry on the same day keeps the one that was chosen.
    if (now > 1767225600) {
        long today = (long)((now + schedule_offset(now, saved.utc_offset)) / 86400);
        if (cause == ESP_SLEEP_WAKEUP_TIMER && saved.day && today != saved.day && saved.screen != DEFAULT_SCREEN - 1) {
            saved.screen = DEFAULT_SCREEN - 1;
            store_screen(saved.screen);
            ESP_LOGI(TAG, "New day: back to %s", sites[saved.screen]->name);
        }
        saved.day = today;
    }

    char *response = heap_caps_malloc(RESPONSE_LIMIT, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!response) {
        ESP_LOGE(TAG, "Out of memory");
        sleep_now(RETRY_SECONDS);
    }
    if (result == ESP_OK) {
        result = update_place(saved.screen, response, now, true, &failed_step);
        // Then the others, for the buttons. One that fails is fetched again when it's chosen.
        if (result == ESP_OK && SCREENS > 1) leds_step(STEP_OTHERS, false);
        for (int i = 1; i < SCREENS && result == ESP_OK; i++) {
            int place = (saved.screen + i) % SCREENS, ignored = -1;
            if (esp_timer_get_time() > OTHERS_LIMIT_SECONDS * 1000000LL) {
                ESP_LOGW(TAG, "%s: no time left; keeping its older data", sites[place]->name);
                continue;
            }
            update_place(place, response, now, false, &ignored);
        }
        ESP_LOGI(TAG, "Fetched all places; awake %lld ms", (long long)(esp_timer_get_time() / 1000));
    }
    // Before drawing, so a night with an update still refreshes the panel only once. After a
    // failed trial, check in but leave the next attempt to the next wake.
    bool relay_reached = wifi_started && result == ESP_OK && update_check(supply_mv, !restarted);
    stop_wifi();
    free(response);
    now = time(NULL);

    // After a failure, retry in 15 min, then 1 h, then every 3 h, never past the next daily update.
    static const unsigned backoff[] = {RETRY_SECONDS, 3600, 3 * 3600};
    unsigned next = backoff[saved.retries < 2 ? saved.retries : 2];
    if (next > until_update(now, on_usb)) next = until_update(now, on_usb);
    saved.retries++;
    saved.due = 0;
    if (result == ESP_OK && draw_screen(&cv, saved.screen, supply_mv)) {
        // With no timezone in config.yaml, the badge lives where its start screen is.
        const screen_data_t *home = &screens[DEFAULT_SCREEN - 1];
        saved.utc_offset = (home->valid ? home : &screens[saved.screen])->weather.utc_offset;
        leds_step(STEP_SCREEN, false);
        if (show(&cv)) {
            saved.shown = true;
            saved.drawn = saved.screen;
            // Reaching the relay is part of the trial: a version that can't would be the last
            // one this badge ever got without a cable.
#ifndef FAIL_TRIAL
            if (relay_reached) update_trial_end(true);
#else
            (void)relay_reached;
#endif
        } else if (failed_step < 0) failed_step = STEP_SCREEN;
        next = until_update(now, on_usb);
        saved.due = now + next;
        saved.retries = 0;
    } else if (saved.drawn != saved.screen && draw_screen(&cv, saved.screen, supply_mv)) {
        // No update, but there's saved data for this place. The screen says when it's from.
        ESP_LOGW(TAG, "Update failed: %s; showing the saved data", esp_err_to_name(result));
        if (show(&cv)) {
            saved.shown = true;
            saved.drawn = saved.screen;
        }
    } else if (!saved.shown || saved.drawn != saved.screen) {
        // Nothing on the panel yet from this power-up: say why, rather than show stale art.
        char reason[128] = "Connected, but could not get the forecast from Open-Meteo.";
        if (result == ESP_ERR_WIFI_NOT_CONNECT) {
            strcpy(reason, "Could not join Wi-Fi:");
            for (unsigned i = 0; i < NETWORK_COUNT; i++)
                snprintf(reason + strlen(reason), sizeof(reason) - strlen(reason), "%s \"%s\"",
                         i ? " or" : "", networks[i].ssid);
        }
        dashboard_info_t info = {sites[saved.screen], supply_mv, saved.screen + 1, SCREENS, &BADGE_LAYOUT};
        render_message(&cv, "No forecast yet", reason, "Retrying in 15 min, then less often. RESET retries now.", &info);
        leds_step(STEP_SCREEN, false);
        if (show(&cv)) {
            saved.shown = true;
            saved.drawn = saved.screen;
        }
    } else {
        ESP_LOGW(TAG, "Update failed: %s; keeping the current screen", esp_err_to_name(result));
    }
    leds_finish(failed_step);
    saved.wake_at = time(NULL) + next;
    sleep_now(TEST_SLEEP_SECONDS ? TEST_SLEEP_SECONDS : next);
}
