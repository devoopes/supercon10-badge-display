// E-paper refresh for the Billboard badge's 9.7" dual-controller panel.
// Ported from badge-epd-test, which was verified on hardware (test T1: full
// OTP update in ~31 s). That sequence follows the stock badge's epd.py and adds
// the B1 booster setting (iTC97 errata 9); the server firmware's driver lacked it
// and timed out waiting for BUSY.
#include "panel.h"

#include <string.h>
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_rom_sys.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// On some panels the right half's BUSY never returns high although the panel works (badge 6;
// also reported in Hackaday PR #37). Hackaday's stock firmware goes ahead as soon as either
// half is ready (commit e351eae, 2026-11-06). Here: prefer both, but go ahead once one half
// has been ready on its own for a grace period. The halves draw in step, so the period after
// the waveform only needs to cover a small difference.
#define GRACE_COMMAND_MS 1000   // Before the waveform and after shutdown
#define GRACE_WAVEFORM_MS 5000  // After the waveform
#define GRACE_084_MS 60000      // Driver 8 hasn't shown the problem; only a last resort there
static bool is_084;             // Set before each refresh
#define GRACE_FAST_MS 100       // Change-only updates: the halves finish together
static bool fast;               // Set before each refresh

#define PIN_SCK 21
#define PIN_MOSI 47
#define PIN_CS1 13  // Left half
#define PIN_CS2 3   // Right half
#define PIN_BUSY1 12
#define PIN_BUSY2 8
#define PIN_DC 10
#define PIN_RST 11
#define PIN_POWER 48  // VCC_EN: low powers the panel

#define WIDTH 960
#define HEIGHT 672
#define ROW_BYTES (WIDTH / 16)           // 60 bytes per half row
#define HALF_BYTES (ROW_BYTES * HEIGHT)  // 40320
#define CHUNK 4092

enum { LEFT = 1, RIGHT = 2, BOTH = 3 };
static const char *TAG = "panel";
static spi_device_handle_t spi;
static uint8_t *bounce;  // Internal DMA buffer; the image planes live in PSRAM.
static void pin_out(int pin, int level);

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static void sleep_ms(int ms) { vTaskDelay(pdMS_TO_TICKS(ms) ? pdMS_TO_TICKS(ms) : 1); }

static esp_err_t spi_write(const uint8_t *data, size_t length)
{
    while (length) {
        size_t n = length > CHUNK ? CHUNK : length;
        memcpy(bounce, data, n);
        spi_transaction_t t = {.length = n * 8, .tx_buffer = bounce};
        esp_err_t err = spi_device_polling_transmit(spi, &t);
        if (err != ESP_OK) return err;
        data += n;
        length -= n;
    }
    return ESP_OK;
}

static void cs(int mask, bool active)
{
    if (mask & LEFT) gpio_set_level(PIN_CS1, !active);
    if (mask & RIGHT) gpio_set_level(PIN_CS2, !active);
}

static void send(int mask, uint8_t index, const uint8_t *data, size_t length)
{
    gpio_set_level(PIN_DC, 0);
    cs(mask, true);
    spi_write(&index, 1);
    cs(BOTH, false);
    gpio_set_level(PIN_DC, 1);
    cs(mask, true);
    spi_write(data, length);
    cs(BOTH, false);
}

#define SEND(mask, index, ...)                 \
    do {                                       \
        static const uint8_t d_[] = {__VA_ARGS__}; \
        send((mask), (index), d_, sizeof(d_)); \
    } while (0)

// BUSY is low while a controller is working.
static bool both_ready(void) { return gpio_get_level(PIN_BUSY1) && gpio_get_level(PIN_BUSY2); }

static bool wait_ready(int timeout_ms, int grace_ms)
{
    if (is_084) grace_ms = GRACE_084_MS;
    else if (fast) grace_ms = GRACE_FAST_MS;
    int64_t start = now_ms(), report = start + 5000, one_ready = 0;
    while (!both_ready()) {
        if (!gpio_get_level(PIN_BUSY1) && !gpio_get_level(PIN_BUSY2)) one_ready = 0;
        else if (!one_ready) one_ready = now_ms();
        else if (now_ms() - one_ready > grace_ms) {
            ESP_LOGW(TAG, "Only one half ready (busy1=%d busy2=%d) for %d ms; going ahead", gpio_get_level(PIN_BUSY1),
                     gpio_get_level(PIN_BUSY2), grace_ms);
            return true;
        }
        if (now_ms() >= report) {
            ESP_LOGI(TAG, "  waiting %lld s: busy1=%d busy2=%d", (long long)((now_ms() - start) / 1000),
                     gpio_get_level(PIN_BUSY1), gpio_get_level(PIN_BUSY2));
            report += 5000;
        }
        if (now_ms() - start > timeout_ms) {
            ESP_LOGE(TAG, "BUSY timeout after %d ms (busy1=%d busy2=%d)", timeout_ms,
                     gpio_get_level(PIN_BUSY1), gpio_get_level(PIN_BUSY2));
            return false;
        }
        sleep_ms(1);
    }
    return true;
}

static void panel_reset_pins(void)
{
    sleep_ms(200);
    gpio_set_level(PIN_RST, 1);
    sleep_ms(20);
    gpio_set_level(PIN_RST, 0);
    sleep_ms(200);
    gpio_set_level(PIN_RST, 1);
    sleep_ms(200);
    cs(BOTH, false);
    sleep_ms(5);
}

static void panel_reset(bool booster)
{
    sleep_ms(200);
    gpio_set_level(PIN_RST, 1);
    sleep_ms(20);
    gpio_set_level(PIN_RST, 0);
    sleep_ms(200);
    gpio_set_level(PIN_RST, 1);
    sleep_ms(200);
    cs(BOTH, false);
    sleep_ms(5);
    if (booster) SEND(BOTH, 0x70, 0x71, 0x36);  // B1 booster config (iTC97 errata 9)
}

static void send_images(uint8_t *const halves[2][2])
{
    SEND(BOTH, 0x13, 0x00, 0x3B, 0x00, 0x00, 0x9F, 0x02);  // DUW
    SEND(BOTH, 0x90, 0x00, 0x3B, 0x00, 0xA9);              // DRFW
    for (int h = 0; h < 2; h++) {
        int mask = h == 0 ? LEFT : RIGHT;
        SEND(mask, 0x12, 0x3B, 0x00, 0x14);  // RAM_RW
        send(mask, 0x10, halves[h][0], HALF_BYTES);
        SEND(mask, 0x12, 0x3B, 0x00, 0x14);
        send(mask, 0x11, halves[h][1], HALF_BYTES);
    }
}

// Waveform table for change-only updates, register 0xB0. Method from badge os (yigitabi5444) and
// Hackaday's lib/epd_partial.py; the code here is our own.
// A pixel's table is (old << 1) | new, then one for VCOM: 5 tables x 10 groups x 8 bytes. Byte 0
// is the level, 2 bits per phase (0 ground, 1 toward black, 2 toward white); the rest are frame
// and repeat counts. A frame count of 0 hangs the controller. Only the two changing tables drive,
// for 10 frames, equal and opposite, so drawing and then erasing nets to zero on the film.
static void load_fast_waveform(void)
{
    static uint8_t table[400];
    static const uint8_t group[8] = {0x00, 1, 1, 0, 1, 1, 1, 1};
    for (int i = 0; i < 50; i++) memcpy(table + i * 8, group, 8);
    for (int g = 0; g < 5; g++) {
        table[(10 + g) * 8] = 0x05;  // White to black, both active phases
        table[(20 + g) * 8] = 0x0A;  // Black to white
    }
    send(BOTH, 0xB0, table, sizeof(table));
}

static void cog_initial(uint8_t bank)
{
    SEND(BOTH, 0x05, 0x7D);
    sleep_ms(200);
    SEND(BOTH, 0x05, 0x00);
    sleep_ms(10);
    SEND(BOTH, 0xD8, 0x80);  // MS_SYNC
    SEND(BOTH, 0xD6, 0x00);  // BVSS
    SEND(BOTH, 0xA7, 0x10);
    sleep_ms(100);
    SEND(BOTH, 0xA7, 0x00);
    sleep_ms(100);
    SEND(BOTH, 0x03, 0x00, 0x11);  // OSC
    for (int h = 0; h < 2; h++) {
        int mask = h == 0 ? LEFT : RIGHT;
        SEND(mask, 0x44, 0x00);
        SEND(mask, 0x45, 0x80);
        SEND(mask, 0xA7, 0x10);
        sleep_ms(100);
        SEND(mask, 0xA7, 0x00);
        sleep_ms(100);
        SEND(mask, 0x44, 0x06);
        send(mask, 0x45, &bank, 1);  // Temperature: 0x82 = 25 C
        SEND(mask, 0xA7, 0x10);
        sleep_ms(100);
        SEND(mask, 0xA7, 0x00);
        sleep_ms(100);
    }
    SEND(BOTH, 0x60, 0x25);  // TCON
    SEND(LEFT, 0x61, 0x01);  // STV_DIR, left half only
    SEND(BOTH, 0x02, 0x00);  // VCOM
}

static void dcdc_soft_start(void)
{
    uint8_t d[2];
    SEND(BOTH, 0x51, 0x50, 0x01);
    for (int v = 1; v < 5; v++) {
        SEND(BOTH, 0x09, 0x1F);
        d[0] = 0x50; d[1] = v; send(BOTH, 0x51, d, 2);
        SEND(BOTH, 0x09, 0x9F);
        sleep_ms(2);
    }
    for (int v = 1; v < 11; v++) {
        SEND(BOTH, 0x09, 0x1F);
        d[0] = 0x0A; d[1] = v; send(BOTH, 0x51, d, 2);
        SEND(BOTH, 0x09, 0x9F);
        sleep_ms(2);
    }
    for (int v = 3; v < 11; v++) {
        SEND(BOTH, 0x09, 0x7F);
        d[0] = 0x0A; d[1] = v; send(BOTH, 0x51, d, 2);
        SEND(BOTH, 0x09, 0xFF);
        sleep_ms(2);
    }
    for (int v = 9; v > 1; v--) {
        SEND(BOTH, 0x09, 0x7F);
        d[0] = v; d[1] = 0x0A; send(BOTH, 0x51, d, 2);
        SEND(BOTH, 0x09, 0xFF);
        sleep_ms(2);
    }
    SEND(BOTH, 0x09, 0xFF);
    sleep_ms(10);
}

static bool dcdc_soft_shutdown(void)
{
    // pull() has already waited out the waveform, with its longer grace period.
    bool ok = wait_ready(240000, GRACE_FAST_MS);
    SEND(BOTH, 0x09, 0x7F);
    SEND(BOTH, 0x05, 0x7D);
    SEND(BOTH, 0x09, 0x00);
    sleep_ms(200);
    ok = wait_ready(is_084 ? 90000 : 15000, GRACE_COMMAND_MS) && ok;
    gpio_set_level(PIN_DC, 0);
    gpio_set_level(PIN_CS1, 0);
    gpio_set_level(PIN_RST, 0);
    gpio_set_level(PIN_CS1, 1);
    return ok;
}

// Trigger the waveform, see BUSY assert, wait for it to clear.
static int64_t pull(int timeout_ms)
{
    if (!wait_ready(timeout_ms, GRACE_COMMAND_MS)) return -1;
    int64_t t0 = now_ms();
    SEND(BOTH, 0x15, 0x3C);
    bool b1 = false, b2 = false;
    while (!(b1 && b2)) {
        b1 |= !gpio_get_level(PIN_BUSY1);
        b2 |= !gpio_get_level(PIN_BUSY2);
        if (now_ms() - t0 > 100) {
            ESP_LOGW(TAG, "BUSY never asserted (left=%d right=%d)", b1, b2);
            break;
        }
    }
    if (!wait_ready(timeout_ms, GRACE_WAVEFORM_MS)) return -1;
    return now_ms() - t0;
}

// ---- Panel type -------------------------------------------------------------
// The badges shipped with two panels: E2969JS0B1 (driver B) and E2969JS084 (driver 8).
// They take the same commands here, but driver B wants the leftmost pixel in each
// byte's least significant bit and driver 8 in the most significant bit; the wrong
// order mirrors every 8-pixel group. Identified from the panel's OTP memory the way
// Hackaday's drag-and-drop firmware does it, once per power-up.
typedef enum { PANEL_UNKNOWN, PANEL_B1, PANEL_084 } panel_type_t;
static RTC_DATA_ATTR uint8_t detected_type;  // Survives deep sleep; RESET re-detects.

#define OTP_LENGTH 88

static void bit_byte(uint8_t v)
{
    for (int i = 0; i < 8; i++, v <<= 1) {
        gpio_set_level(PIN_MOSI, v & 0x80);
        gpio_set_level(PIN_SCK, 1);
        gpio_set_level(PIN_SCK, 0);
    }
}

// The OTP read wants a ~50 kHz clock.
static void bit_out_slow(uint8_t v)
{
    for (int i = 0; i < 8; i++, v <<= 1) {
        gpio_set_level(PIN_MOSI, v & 0x80);
        esp_rom_delay_us(10);
        gpio_set_level(PIN_SCK, 1);
        esp_rom_delay_us(10);
        gpio_set_level(PIN_SCK, 0);
        esp_rom_delay_us(10);
    }
}

static uint8_t bit_in_slow(void)
{
    uint8_t v = 0;
    for (int i = 0; i < 8; i++) {
        gpio_set_level(PIN_SCK, 1);
        esp_rom_delay_us(10);
        v = (uint8_t)((v << 1) | (gpio_get_level(PIN_MOSI) ? 1 : 0));
        gpio_set_level(PIN_SCK, 0);
        esp_rom_delay_us(10);
    }
    return v;
}

static void bit_send(int mask, uint8_t index, const uint8_t *data, int length)
{
    gpio_set_level(PIN_DC, 0);
    cs(mask, true);
    bit_byte(index);
    cs(BOTH, false);
    gpio_set_level(PIN_DC, 1);
    cs(mask, true);
    while (length--) bit_byte(*data++);
    cs(BOTH, false);
}

// One OTP read from the master (left) controller, as driver B (0xB9) or driver 8 (0xA8).
static void otp_read(bool driver_b, uint8_t *otp)
{
    panel_reset_pins();
    if (driver_b) {
        static const uint8_t booster[] = {0x71, 0x36};
        bit_send(BOTH, 0x70, booster, 2);
    } else {
        static const uint8_t a1[] = {0x00}, a7[] = {0x80}, a3[] = {0x00, 0x40};
        bit_send(LEFT, 0xA1, a1, 1);
        bit_send(LEFT, 0xA7, a7, 1);
        bit_send(LEFT, 0xA3, a3, 2);
    }
    gpio_set_level(PIN_DC, 0);
    cs(LEFT, true);
    bit_out_slow(driver_b ? 0xB9 : 0xA8);
    sleep_ms(1);
    gpio_set_level(PIN_DC, 1);
    gpio_set_direction(PIN_MOSI, GPIO_MODE_INPUT);
    gpio_set_pull_mode(PIN_MOSI, GPIO_PULLDOWN_ONLY);
    (void)bit_in_slow();
    for (int i = 0; i < OTP_LENGTH; i++) otp[i] = bit_in_slow();
    cs(BOTH, false);
    gpio_set_direction(PIN_MOSI, GPIO_MODE_OUTPUT);
    gpio_set_pull_mode(PIN_MOSI, GPIO_FLOATING);
    gpio_set_level(PIN_MOSI, 0);
}

static panel_type_t detect_panel(void)
{
    if (detected_type != PANEL_UNKNOWN) return (panel_type_t)detected_type;
    uint8_t otp[OTP_LENGTH];
    pin_out(PIN_SCK, 0);
    pin_out(PIN_MOSI, 0);
    otp_read(true, otp);
    if (otp[0x16] == 0x3B && otp[0x0D] == 0x3B && (otp[0x28] & 0x80)) {
        ESP_LOGI(TAG, "Panel E2969JS0B1 (driver B) detected");
        detected_type = PANEL_B1;
        return PANEL_B1;
    }
    otp_read(false, otp);
    if (otp[0] == 0xA5 && otp[0x17] == 0x3B && otp[0x0D] == 0x3B) {
        ESP_LOGI(TAG, "Panel E2969JS084 (driver 8) detected");
        detected_type = PANEL_084;
        return PANEL_084;
    }
    ESP_LOGW(TAG, "Panel type not identified (OTP header 0x%02X); assuming driver B", otp[0]);
    return PANEL_B1;  // Not cached: try again next time.
}

static uint8_t reverse(uint8_t v)
{
    v = (uint8_t)((v >> 4) | (v << 4));
    v = (uint8_t)(((v & 0xCC) >> 2) | ((v & 0x33) << 2));
    return (uint8_t)(((v & 0xAA) >> 1) | ((v & 0x55) << 1));
}

static void pin_out(int pin, int level)
{
    gpio_hold_dis(pin);
    gpio_config_t c = {.pin_bit_mask = 1ULL << pin, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&c);
    gpio_set_level(pin, level);
}

esp_err_t panel_show(const uint8_t *black, const uint8_t *red)
{
    // As Hackaday's stock firmware does since 2026-11-06: switch the panel supply (GPIO48, low =
    // on) on for the refresh, and send driver-B panels their booster command. The supply is
    // switched off afterwards and latched off through deep sleep (main.c).
    // 240 s: one badge takes ~97 s at room temperature, and refreshes slow in the cold.
    static const panel_options_t defaults = {.power = 0, .booster = true, .timeout_ms = 240000};
    return panel_show_with(black, red, &defaults);
}

static void signal_pins(void)
{
    sleep_ms(100);
    pin_out(PIN_DC, 1);
    pin_out(PIN_RST, 1);
    pin_out(PIN_CS1, 1);
    pin_out(PIN_CS2, 1);
    gpio_config_t inputs = {.pin_bit_mask = (1ULL << PIN_BUSY1) | (1ULL << PIN_BUSY2), .mode = GPIO_MODE_INPUT};
    gpio_config(&inputs);
}

static esp_err_t bus_open(bool *bus)
{
    spi_bus_config_t bus_config = {.mosi_io_num = PIN_MOSI, .miso_io_num = -1, .sclk_io_num = PIN_SCK,
        .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = CHUNK};
    esp_err_t result = spi_bus_initialize(SPI2_HOST, &bus_config, SPI_DMA_CH_AUTO);
    if (result != ESP_OK) return result;
    *bus = true;
    spi_device_interface_config_t device = {.clock_speed_hz = 20 * 1000 * 1000, .mode = 0,
        .spics_io_num = -1, .queue_size = 1};
    return spi_bus_add_device(SPI2_HOST, &device, &spi);
}

// Test F6 in panel-test/: only NOTE_ROWS rows are scanned, so a frame takes about 4.7 ms instead of 29, and each is
// repeated until the ink has had drive_ms. A group is one frame, and the last group rests.
static void load_note_waveform(int drive_ms)
{
    static uint8_t table[400];
    float frame_ms = 2.1f + 0.04f * NOTE_ROWS;
    int repeats = (int)(drive_ms / (9 * frame_ms) + 0.999f);
    const uint8_t group[8] = {0x00, 1, 1, 0, 1, 0, 1, (uint8_t)(repeats < 1 ? 1 : repeats)};
    for (int i = 0; i < 50; i++) memcpy(table + i * 8, group, 8);
    for (int g = 0; g < 9; g++) {
        table[(10 + g) * 8] = 0x04;  // White to black
        table[(20 + g) * 8] = 0x08;  // Black to white
    }
    send(BOTH, 0xB0, table, sizeof(table));
}

// The top rows of both halves. Where the planes are equal (all of the right half) nothing is driven.
static void send_note(const uint8_t *now, const uint8_t *old, const uint8_t *none)
{
    SEND(BOTH, 0x13, 0x00, 0x3B, 0x00, 0x00, NOTE_ROWS - 1, 0x00);  // DUW: only these rows
    SEND(BOTH, 0x90, 0x00, 0x3B, 0x00, 0xA9);                       // DRFW: always the whole panel
    for (int h = 0; h < 2; h++) {
        int mask = h == 0 ? LEFT : RIGHT;
        SEND(mask, 0x12, 0x3B, 0x00, 0x14);
        send(mask, 0x10, h == 0 ? now : none, NOTE_ROWS * ROW_BYTES);
        SEND(mask, 0x12, 0x3B, 0x00, 0x14);
        send(mask, 0x11, h == 0 ? old : none, NOTE_ROWS * ROW_BYTES);
    }
}

esp_err_t panel_note(const uint8_t *black, int drive_ms)
{
    enum { BYTES = NOTE_ROWS * ROW_BYTES };
    esp_err_t result = ESP_ERR_NO_MEM;
    bool bus = false;
    int64_t t0 = now_ms();
    bounce = heap_caps_malloc(CHUNK, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    uint8_t *text = malloc(BYTES), *all = malloc(BYTES), *none = calloc(1, BYTES);
    if (!bounce || !text || !all || !none) goto done;
    pin_out(PIN_POWER, 0);
    sleep_ms(20);
    signal_pins();
    if (detect_panel() != PANEL_B1) {
        result = ESP_ERR_NOT_SUPPORTED;
        goto off;
    }
    is_084 = false;
    fast = true;
    memset(all, 0xFF, BYTES);
    for (int y = 0; y < NOTE_ROWS; y++)
        for (int x = 0; x < ROW_BYTES; x++) text[y * ROW_BYTES + x] = reverse(black[y * (WIDTH / 8) + x]);
    if ((result = bus_open(&bus)) != ESP_OK) goto off;
    panel_reset(true);
    send_note(none, all, none);  // Everything there turns white
    cog_initial(0x82);
    load_note_waveform(drive_ms);
    dcdc_soft_start();
    int64_t clear = pull(60000), draw = -1;
    if (clear >= 0) {
        send_note(text, none, none);  // Then the text turns black
        draw = pull(60000);
    }
    bool shutdown = dcdc_soft_shutdown();
    ESP_LOGI(TAG, "Note: clear %lld ms, draw %lld ms, total %lld ms, shutdown %s", (long long)clear, (long long)draw,
             (long long)(now_ms() - t0), shutdown ? "ok" : "timed out");
    result = draw >= 0 && shutdown ? ESP_OK : ESP_ERR_TIMEOUT;
off:
    gpio_set_level(PIN_POWER, 1);
done:
    if (spi) { spi_bus_remove_device(spi); spi = NULL; }
    if (bus) spi_bus_free(SPI2_HOST);
    free(text);
    free(all);
    free(none);
    free(bounce);
    bounce = NULL;
    return result;
}

esp_err_t panel_show_with(const uint8_t *black, const uint8_t *red, const panel_options_t *options)
{
    uint8_t *halves[2][2] = {{0}};
    esp_err_t result = ESP_ERR_NO_MEM;
    bool bus = false;
    bounce = heap_caps_malloc(CHUNK, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    for (int h = 0; h < 2; h++)
        for (int c = 0; c < 2; c++)
            halves[h][c] = heap_caps_malloc(HALF_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!bounce || !halves[0][0] || !halves[0][1] || !halves[1][0] || !halves[1][1]) goto done;
    if (options->power >= 0) {
        pin_out(PIN_POWER, options->power);
        gpio_hold_dis(PIN_POWER);
        vTaskDelay(pdMS_TO_TICKS(20));  // Let the panel supply settle before talking to it.
    } else {
        gpio_hold_dis(PIN_POWER);
        gpio_config_t floating = {.pin_bit_mask = 1ULL << PIN_POWER, .mode = GPIO_MODE_INPUT};
        gpio_config(&floating);
    }
    signal_pins();
    // Split into halves, in this panel type's bit order.
    panel_type_t type = detect_panel();
    is_084 = type == PANEL_084;
    const uint8_t *shown = options->shown_black;
    fast = shown != NULL;
    if (fast && type != PANEL_B1) {
        result = ESP_ERR_NOT_SUPPORTED;
        goto done;
    }
    bool lsb_first = !is_084;
    for (int h = 0; h < 2; h++)
        for (int y = 0; y < HEIGHT; y++)
            for (int x = 0; x < ROW_BYTES; x++) {
                size_t from = (size_t)y * (WIDTH / 8) + h * ROW_BYTES + x, to = (size_t)y * ROW_BYTES + x;
                uint8_t b = black[from], r;
                if (fast) r = shown[from];  // Second RAM plane: what the panel shows now
                else b &= (uint8_t)~(r = red[from]);
                halves[h][0][to] = lsb_first ? reverse(b) : b;
                halves[h][1][to] = lsb_first ? reverse(r) : r;
            }

    if ((result = bus_open(&bus)) != ESP_OK) goto done;

    ESP_LOGI(TAG, "power %d, booster %d: busy1=%d busy2=%d before reset", options->power, options->booster,
             gpio_get_level(PIN_BUSY1), gpio_get_level(PIN_BUSY2));
    int64_t t0 = now_ms();
    panel_reset(options->booster && !is_084);  // The booster command is for driver-B panels.
    send_images(halves);
    cog_initial(options->bank ? options->bank : 0x82);
    if (fast) load_fast_waveform();
    dcdc_soft_start();
    int64_t run = pull(options->timeout_ms);
    bool shutdown = dcdc_soft_shutdown();
    ESP_LOGI(TAG, "Waveform %lld ms, total %lld ms, shutdown %s", (long long)run, (long long)(now_ms() - t0),
             shutdown ? "ok" : "timed out");
    result = run >= 0 && shutdown ? ESP_OK : ESP_ERR_TIMEOUT;
done:
    if (spi) { spi_bus_remove_device(spi); spi = NULL; }
    if (bus) spi_bus_free(SPI2_HOST);
    if (options->power >= 0) gpio_set_level(PIN_POWER, 1);  // Panel off until the next refresh.
    for (int h = 0; h < 2; h++)
        for (int c = 0; c < 2; c++) free(halves[h][c]);
    free(bounce);
    bounce = NULL;
    return result;
}
