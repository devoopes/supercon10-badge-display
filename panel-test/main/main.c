// How fast can the Billboard badge's 9.7" e-paper screen change, and how does it look when it's rushed?
// See README.md. For driver B panels (E2969JS0B1); on any other it stops without drawing.
//
// The panel is two controllers, each driving a 480 x 672 half, on one SPI bus with a chip select each.
// The command sequences come from Hackaday's epd.py, ported from Pervasive Displays: see ../../THIRD_PARTY.md.
//
// A "pull" is one run of a waveform: the panel's own slow one from its memory (OTP), or a short one sent to it.

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"


#define MENU "==== Ready. Button A: looks (E1 to E5). Button B: timing (T1 to T5). Menu+: fastest (F1 to F7). ====\n"
static const char *TAG = "panel-test";

#define PIN_SCK 21
#define PIN_MOSI 47
#define PIN_CS1 13 // left half
#define PIN_CS2 3  // right half
#define PIN_BUSY1 12
#define PIN_BUSY2 8
#define PIN_DC 10
#define PIN_RST 11
#define PIN_PWR_EN 48 // low = on
#define PIN_BTN_A 39
#define PIN_BTN_B 16
#define PIN_BTN_MENU 15 // Menu+
#define PIN_LED 1 // active low

#define WIDTH 960
#define HEIGHT 672
#define HALF_W (WIDTH / 2)
#define ROW_BYTES (HALF_W / 8)            // 60
#define HALF_BYTES (ROW_BYTES * HEIGHT)   // 40320
#define SPI_CHUNK 4092

enum { LEFT = 1, RIGHT = 2, BOTH = 3 };

// Pixel selectors: table index = (red << 1) | bw.
enum { SEL_WHITE = 0, SEL_BLACK = 1, SEL_RED = 2, SEL_HOLD = 3 };

static spi_device_handle_t s_spi;
static uint8_t *s_bw[2];  // [LEFT-1], [RIGHT-1]
static uint8_t *s_red[2];
static char s_button = 'A';  // Which button started the tests

static inline int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static inline void sleep_ms(int ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }

// --- Short waveforms ----------------------------------------------------------

// A waveform is 5 tables of 10 groups of 8 bytes: one table for each kind of pixel (the SEL_ values above), then one
// for the common electrode, which stays at 0. A group is: the voltage in each of four phases (2 bits each, first phase
// highest), frames in phases 1 and 2, repeats, frames in phases 3 and 4, repeats, repeats of the group. A
// frame count of 0 hangs the controller.
enum { REST = 0x00, TO_BLACK = 0x55, TO_WHITE = 0xAA, TO_RED = 0xFF };  // The same voltage in all four phases
enum { GROUPS = 10, SHAKE_FRAMES = 10, DRIVE_FRAMES = 23, REPEATS = 1 };
static uint8_t s_short[400], s_strong[400], s_no_red[400];

static void set_group(uint8_t *waveform, int table, int group, uint8_t level, uint8_t frames) {
  const uint8_t bytes[8] = {level, frames, frames, 1, frames, frames, 1, REPEATS};
  memcpy(waveform + (table * GROUPS + group) * 8, bytes, 8);
}

// First a shake back and forth, which frees the particles. Then black and white are driven for `drive` groups, and
// rest for the others. `red` drives red pixels to the end, because red is the slowest.
static void make_waveform(uint8_t *waveform, int drive, uint8_t red) {
  static const uint8_t shake[4] = {[SEL_WHITE] = 0x66, [SEL_BLACK] = 0x99, [SEL_RED] = 0xEE, [SEL_HOLD] = REST};
  const uint8_t target[4] = {[SEL_WHITE] = TO_WHITE, [SEL_BLACK] = TO_BLACK, [SEL_RED] = red, [SEL_HOLD] = REST};
  for (int table = 0; table < 4; table++) {
    set_group(waveform, table, 0, red == TO_BLACK && table == SEL_RED ? shake[SEL_BLACK] : shake[table], SHAKE_FRAMES);
    for (int g = 1; g < GROUPS; g++)
      set_group(waveform, table, g, table == SEL_RED || g <= drive ? target[table] : REST, DRIVE_FRAMES);
  }
  for (int g = 0; g < GROUPS; g++) set_group(waveform, 4, g, REST, 1);
}

// The fastest kind: it only drives pixels that change, and doesn't shake them. The planes hold the old picture (red)
// and the new one (bw), so the table index says what each pixel does: 0 stays white, 1 turns black, 2 turns white,
// 3 stays black. A group is one or two frames, so a run is 10 or 20. The last frame must be REST.
// Skipping phases this way was found by badge os (github.com/yigitabi5444/supercon26-badge-os).
static uint8_t s_change20[400], s_change10[400], s_change_long[3][400];

// `times` repeats every frame: with fewer rows a frame is shorter, so black needs more of them.
static void make_change_waveform(uint8_t *waveform, bool two, int drive, int times) {
  const uint8_t bytes[8] = {REST, 1, 1, 0, 1, two, 1, times};
  for (int g = 0; g < 5 * GROUPS; g++) memcpy(waveform + g * 8, bytes, 8);
  for (int f = 0; f < drive; f++) {
    int group = two ? f / 2 : f, shift = two && f % 2 ? 0 : 2;  // The third phase, then the fourth
    waveform[(1 * GROUPS + group) * 8] |= 1 << shift;           // Toward black
    waveform[(2 * GROUPS + group) * 8] |= 2 << shift;           // Toward white
  }
}

// --- SPI ---------------------------------------------------------------------

static void spi_write(const uint8_t *data, size_t len) {
  while (len) {
    size_t n = len > SPI_CHUNK ? SPI_CHUNK : len;
    spi_transaction_t t = {.length = n * 8, .tx_buffer = data};
    ESP_ERROR_CHECK(spi_device_polling_transmit(s_spi, &t));
    data += n;
    len -= n;
  }
}

static void cs(int mask, bool active) {
  if (mask & LEFT) gpio_set_level(PIN_CS1, !active);
  if (mask & RIGHT) gpio_set_level(PIN_CS2, !active);
}

static void send(int mask, uint8_t index, const uint8_t *data, size_t len) {
  gpio_set_level(PIN_DC, 0);
  cs(mask, true);
  spi_write(&index, 1);
  cs(BOTH, false);
  gpio_set_level(PIN_DC, 1);
  cs(mask, true);
  spi_write(data, len);
  cs(BOTH, false);
}

#define SEND(mask, index, ...)                                  \
  do {                                                          \
    static const uint8_t d_[] = {__VA_ARGS__};                  \
    send((mask), (index), d_, sizeof(d_));                      \
  } while (0)

// --- BUSY --------------------------------------------------------------------
// BUSY is low while a controller is working.

static bool both_ready(void) {
  return gpio_get_level(PIN_BUSY1) && gpio_get_level(PIN_BUSY2);
}

static bool wait_ready(int timeout_ms) {
  int64_t start = now_ms();
  while (!both_ready()) {
    if (now_ms() - start > timeout_ms) {
      ESP_LOGE(TAG, "BUSY timeout after %d ms (busy1=%d busy2=%d)", timeout_ms,
               gpio_get_level(PIN_BUSY1), gpio_get_level(PIN_BUSY2));
      return false;
    }
    sleep_ms(1);
  }
  return true;
}

// --- Panel sequences ----------------------------------------------------------

static void reset_pins(void) {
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

static void panel_reset(void) {
  reset_pins();
  SEND(BOTH, 0x70, 0x71, 0x36); // B1 booster config (itc97 errata 9)
}

// Sends rows y0 to y1 only, and leaves the window there, so the next pull scans only those rows: 0.8 ms each with 20
// frames. That's from agentmcmillan's pull request 44 in Hackaday's badge repo.
static int64_t send_rows(int y0, int y1) {
  int64_t t0 = now_ms();
  const uint8_t window[] = {0x00, 0x3B, y0 & 0xFF, y0 >> 8, y1 & 0xFF, y1 >> 8};
  const uint8_t start_at[] = {0x3B, y0 & 0xFF, 0x14 | y0 >> 8};
  size_t from = y0 * ROW_BYTES, size = (y1 - y0 + 1) * ROW_BYTES;
  send(BOTH, 0x13, window, sizeof(window));
  for (int h = 0; h < 2; h++) {
    int mask = h == 0 ? LEFT : RIGHT;
    send(mask, 0x12, start_at, sizeof(start_at));
    send(mask, 0x10, s_bw[h] + from, size);
    send(mask, 0x12, start_at, sizeof(start_at));
    send(mask, 0x11, s_red[h] + from, size);
  }
  return now_ms() - t0;
}

static int64_t send_images(void) {
  int64_t t0 = now_ms();
  SEND(BOTH, 0x13, 0x00, 0x3B, 0x00, 0x00, 0x9F, 0x02); // DUW
  SEND(BOTH, 0x90, 0x00, 0x3B, 0x00, 0xA9);             // DRFW
  for (int h = 0; h < 2; h++) {
    int mask = h == 0 ? LEFT : RIGHT;
    SEND(mask, 0x12, 0x3B, 0x00, 0x14); // RAM_RW
    send(mask, 0x10, s_bw[h], HALF_BYTES);
    SEND(mask, 0x12, 0x3B, 0x00, 0x14);
    send(mask, 0x11, s_red[h], HALF_BYTES);
  }
  return now_ms() - t0;
}

static void cog_initial(void) {
  SEND(BOTH, 0x05, 0x7D);
  sleep_ms(200);
  SEND(BOTH, 0x05, 0x00);
  sleep_ms(10);
  SEND(BOTH, 0xD8, 0x80); // MS_SYNC
  SEND(BOTH, 0xD6, 0x00); // BVSS
  SEND(BOTH, 0xA7, 0x10);
  sleep_ms(100);
  SEND(BOTH, 0xA7, 0x00);
  sleep_ms(100);
  SEND(BOTH, 0x03, 0x00, 0x11); // OSC
  for (int h = 0; h < 2; h++) {
    int mask = h == 0 ? LEFT : RIGHT;
    SEND(mask, 0x44, 0x00);
    SEND(mask, 0x45, 0x80);
    SEND(mask, 0xA7, 0x10);
    sleep_ms(100);
    SEND(mask, 0xA7, 0x00);
    sleep_ms(100);
    SEND(mask, 0x44, 0x06);
    SEND(mask, 0x45, 0x82); // temperature 0x82 = 25 C
    SEND(mask, 0xA7, 0x10);
    sleep_ms(100);
    SEND(mask, 0xA7, 0x00);
    sleep_ms(100);
  }
  SEND(BOTH, 0x60, 0x25); // TCON
  SEND(LEFT, 0x61, 0x01); // STV_DIR, left half only
  SEND(BOTH, 0x02, 0x00); // VCOM
}

static void dcdc_soft_start(void) {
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

static void dcdc_soft_shutdown(void) {
  wait_ready(120000);
  SEND(BOTH, 0x09, 0x7F);
  SEND(BOTH, 0x05, 0x7D);
  SEND(BOTH, 0x09, 0x00);
  sleep_ms(200);
  wait_ready(15000);
  gpio_set_level(PIN_DC, 0);
  gpio_set_level(PIN_CS1, 0);
  gpio_set_level(PIN_RST, 0);
  gpio_set_level(PIN_CS1, 1);
}

// One waveform run: trigger, see BUSY assert, wait for it to clear.
// Returns the run time in ms, or -1 on timeout.
static int64_t pull(int timeout_ms) {
  if (!wait_ready(timeout_ms)) return -1;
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
  if (!wait_ready(timeout_ms)) return -1;
  return now_ms() - t0;
}

// Power up with the image already loaded; waveform NULL means the OTP one.
static void start(const uint8_t *waveform) {
  panel_reset();
  send_images();
  cog_initial();
  if (waveform) send(BOTH, 0xB0, waveform, 400);
  dcdc_soft_start();
}

// --- Drawing -----------------------------------------------------------------
// B1 panels take the leftmost pixel in the least significant bit.

static void set_px(int x, int y, int sel) {
  int h = x >= HALF_W;
  int xb = x - h * HALF_W;
  int i = y * ROW_BYTES + xb / 8;
  uint8_t m = 1u << (xb & 7);
  if (sel & 1) s_bw[h][i] |= m; else s_bw[h][i] &= ~m;
  if (sel & 2) s_red[h][i] |= m; else s_red[h][i] &= ~m;
}

static void fill_rect(int x, int y, int w, int hgt, int sel) {
  for (int yy = y; yy < y + hgt; yy++)
    for (int xx = x; xx < x + w; xx++)
      if (xx >= 0 && xx < WIDTH && yy >= 0 && yy < HEIGHT) set_px(xx, yy, sel);
}

static void fill_all(int sel) {
  for (int h = 0; h < 2; h++) {
    memset(s_bw[h], (sel & 1) ? 0xFF : 0x00, HALF_BYTES);
    memset(s_red[h], (sel & 2) ? 0xFF : 0x00, HALF_BYTES);
  }
}

// The button's letter, 5 x 7 squares of 13 px.
static void draw_glyph(int x, int y, const uint8_t *rows) {
  for (int r = 0; r < 7; r++)
    for (int c = 0; c < 5; c++)
      if (rows[r] & (0x10 >> c)) fill_rect(x + c * 13, y + r * 13, 13, 13, SEL_BLACK);
}

static void draw_button(int x, int y) {
  static const uint8_t a[7] = {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
  static const uint8_t b[7] = {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E};
  static const uint8_t f[7] = {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10};
  draw_glyph(x, y, s_button == 'A' ? a : s_button == 'B' ? b : f);
}

// Frame, plus the button's letter and `n` vertical bars top-left, so you can tell which test drew it.
static void draw_label(int n) {
  static const uint8_t digits[7][7] = {
      {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}, {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},
      {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}, {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},
      {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}, {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E},
      {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}};
  fill_rect(0, 0, WIDTH, 8, SEL_BLACK);
  fill_rect(0, HEIGHT - 8, WIDTH, 8, SEL_BLACK);
  fill_rect(0, 0, 8, HEIGHT, SEL_BLACK);
  fill_rect(WIDTH - 8, 0, 8, HEIGHT, SEL_BLACK);
  draw_button(32, 32);
  if (n >= 1 && n <= 7) draw_glyph(115, 32, digits[n - 1]);
}

// A test card: label, fine checkerboard, a gradient of stripe widths, and a
// red block (the red is what makes full updates slow).
static void draw_card(int n, bool with_red) {
  fill_all(SEL_WHITE);
  draw_label(n);
  for (int y = 200; y < 400; y++)
    for (int x = 40; x < 440; x++)
      if (((x / 4) + (y / 4)) & 1) set_px(x, y, SEL_BLACK);
  for (int i = 0, x = 500; i < 8 && x < 920; i++) {
    int w = 2 << (i / 2);
    fill_rect(x, 200, w, 200, SEL_BLACK);
    x += w * 2 + 8;
  }
  fill_rect(40, 440, 400, 180, with_red ? SEL_RED : SEL_BLACK);
  // The two halves meet at x = 480; a bar across it shows any seam.
  fill_rect(400, 460, 160, 24, SEL_BLACK);
}

// --- Tests -------------------------------------------------------------------

static void result(const char *test, const char *what, int64_t ms) {
  printf("RESULT %s %s=%lld ms\n", test, what, (long long)ms);
}

static void t_full(const char *name, int label, const uint8_t *waveform,
                   int timeout_ms) {
  ESP_LOGI(TAG, "%s: full update, %s waveform", name, waveform ? "short" : "OTP");
  draw_card(label, true);
  int64_t t0 = now_ms();
  panel_reset();
  int64_t up = send_images();
  cog_initial();
  if (waveform) send(BOTH, 0xB0, waveform, 400);
  dcdc_soft_start();
  int64_t run = pull(timeout_ms);
  dcdc_soft_shutdown();
  result(name, "upload", up);
  result(name, "waveform", run);
  result(name, "total", now_ms() - t0);
}

// Move a 160 px black square across white, one pull per step, panel powered
// throughout. With `hold`, only pixels that change are driven.
static void t_pulls(const char *name, int label, const uint8_t *waveform,
                    bool hold) {
  ESP_LOGI(TAG, "%s: 6 pulls, %s", name, hold ? "changed pixels only" : "whole frame");
  const int S = 160, Y = 300;
  fill_all(SEL_WHITE);
  draw_label(label);
  int64_t t0 = now_ms();
  start(waveform);
  int64_t first = pull(20000);
  result(name, "first_pull", first);
  int64_t sum_up = 0, sum_run = 0;
  int prev_x = -1;
  for (int i = 0; i < 6; i++) {
    int x = 40 + i * 140;
    if (hold) {
      // Everything holds, except the old square (to white) and new (to black).
      fill_all(SEL_HOLD);
      if (prev_x >= 0) fill_rect(prev_x, Y, S, S, SEL_WHITE);
      fill_rect(x, Y, S, S, SEL_BLACK);
    } else {
      fill_all(SEL_WHITE);
      draw_label(label);
      fill_rect(x, Y, S, S, SEL_BLACK);
    }
    int64_t up = send_images();
    int64_t run = pull(20000);
    printf("  step %d: upload %lld ms, waveform %lld ms\n", i, (long long)up,
           (long long)run);
    sum_up += up;
    sum_run += run;
    prev_x = x;
  }
  dcdc_soft_shutdown();
  result(name, "avg_upload", sum_up / 6);
  result(name, "avg_waveform", sum_run / 6);
  result(name, "total", now_ms() - t0);
}

// --- Looks: darker black, less ghosting ---------------------------------------
// Groups are 8 bytes: a level byte (2 bits per phase) and frame counts. Table
// 2 (red) drives in groups 1-9, tables 0 and 1 (paper, ink) only in 1-4, so the
// run length is set by red. "Strong" repeats the paper/ink drive of group 1 in
// the idle groups 5-9, and gives the hold table (3) the same frame counts at
// ground, so all tables stay in step.

// Clean with `cleans` white pulls, then draw the card; panel stays powered.
static void e_clean_then_card(const char *name, int label,
                              const uint8_t *waveform, int cleans) {
  ESP_LOGI(TAG, "%s: %d white pulls, then card", name, cleans);
  int64_t t0 = now_ms();
  fill_all(SEL_WHITE);
  start(waveform);
  for (int i = 0; i < cleans; i++) pull(20000);
  result(name, "clean", now_ms() - t0);
  draw_card(label, false);
  send_images();
  result(name, "card_pull", pull(20000));
  dcdc_soft_shutdown();
  result(name, "total", now_ms() - t0);
}

// Moving square, changed pixels only, `pulls` pulls per step.
static void e_square(const char *name, int label, const uint8_t *waveform,
                     int pulls) {
  ESP_LOGI(TAG, "%s: square, %d pull(s) per step", name, pulls);
  const int S = 160, Y = 440;
  int64_t t0 = now_ms();
  fill_all(SEL_HOLD);
  fill_rect(0, 0, 400, 140, SEL_WHITE);          // label area
  fill_rect(0, Y - 20, WIDTH, S + 40, SEL_WHITE); // the square's track
  draw_label(label);
  start(waveform);
  pull(20000);
  int prev_x = -1;
  int64_t sum = 0;
  for (int i = 0; i < 5; i++) {
    int x = 60 + i * 180;
    fill_all(SEL_HOLD);
    if (prev_x >= 0) fill_rect(prev_x, Y, S, S, SEL_WHITE);
    fill_rect(x, Y, S, S, SEL_BLACK);
    int64_t s0 = now_ms();
    send_images();
    for (int p = 0; p < pulls; p++) pull(20000);
    sum += now_ms() - s0;
    prev_x = x;
  }
  dcdc_soft_shutdown();
  result(name, "avg_step", sum / 5);
  result(name, "total", now_ms() - t0);
}

// A square moves along in 12 steps, as fast as it can. With `rows_only`, only the square's rows are sent and scanned.
static void f_square(const char *name, int label, const uint8_t *waveform, bool rows_only) {
  ESP_LOGI(TAG, "%s: square, %s", name, rows_only ? "only its rows" : "every row");
  enum { S = 160, Y = 440, STEPS = 12, STEP = 64 };
  // Clear to white twice, then draw the label, with the short waveform.
  fill_all(SEL_WHITE);
  start(s_short);
  pull(20000);
  pull(20000);
  draw_label(label);
  send_images();
  pull(20000);
  dcdc_soft_shutdown();
  // Now the planes are the old and the new picture, and nothing outside the square changes.
  for (int h = 0; h < 2; h++) memcpy(s_red[h], s_bw[h], HALF_BYTES);
  start(waveform);
  int64_t sum_up = 0, sum_run = 0, t0 = now_ms();
  for (int i = 0; i < STEPS; i++) {
    int x = 40 + i * STEP;
    if (i) fill_rect(x - STEP, Y, STEP, S, SEL_RED);  // Table 2: was black, turns white
    if (i) fill_rect(x, Y, S - STEP, S, SEL_HOLD);    // Table 3: stays black
    if (i > 1) fill_rect(x - 2 * STEP, Y, STEP, S, SEL_WHITE);
    if (i) fill_rect(x + S - STEP, Y, STEP, S, SEL_BLACK);
    else fill_rect(x, Y, S, S, SEL_BLACK);
    sum_up += rows_only ? send_rows(Y, Y + S - 1) : send_images();
    int64_t run = pull(60000);
    if (run < 0 || run > 5000) {
      printf("%s stopped: a pull took %lld ms\n", name, (long long)run);
      break;
    }
    sum_run += run;
  }
  result(name, "avg_upload", sum_up / STEPS);
  result(name, "avg_waveform", sum_run / STEPS);
  result(name, "avg_step", (now_ms() - t0) / STEPS);
  dcdc_soft_shutdown();
}

static void run_fastest(void) {
  s_button = 'F';
  gpio_set_level(PIN_LED, 0);
  printf("\n==== Fastest: F1 to F7 ====\n");
  f_square("F1", 1, s_change20, false);
  sleep_ms(4000);
  f_square("F2", 2, s_change20, true);
  sleep_ms(4000);
  f_square("F3", 3, s_change10, false);
  sleep_ms(4000);
  f_square("F4", 4, s_change10, true);
  sleep_ms(4000);
  f_square("F5", 5, s_change_long[0], true);
  sleep_ms(4000);
  f_square("F6", 6, s_change_long[1], true);
  sleep_ms(4000);
  f_square("F7", 7, s_change_long[2], true);
  printf(MENU);
  gpio_set_level(PIN_LED, 1);
}

static void run_looks(void) {
  s_button = 'A';
  gpio_set_level(PIN_LED, 0);
  printf("\n==== Looks: E1 to E5 ====\n");
  // E1: short waveform, clean then card.         Label: 1 bar
  e_clean_then_card("E1", 1, s_short, 6);
  sleep_ms(4000);
  // E2: strong waveform, clean then card.       Label: 2 bars
  e_clean_then_card("E2", 2, s_strong, 6);
  sleep_ms(4000);
  // E3: square, short waveform, 1 pull/step.     Label: 3 bars (bottom row)
  e_square("E3", 3, s_short, 1);
  sleep_ms(3000);
  // E4: square, short waveform, 2 pulls/step.    Label: 4 bars
  e_clean_then_card("E4c", 4, s_short, 6);
  e_square("E4", 4, s_short, 2);
  sleep_ms(3000);
  // E5: square, strong waveform, 1 pull/step.   Label: 5 bars
  e_clean_then_card("E5c", 5, s_strong, 6);
  e_square("E5", 5, s_strong, 1);
  printf(MENU);
  gpio_set_level(PIN_LED, 1);
}

static void run_timing(void) {
  s_button = 'B';
  gpio_set_level(PIN_LED, 0);
  printf("\n==== Timing: T1 to T5 ====\n");
  t_full("T1", 1, NULL, 120000);
  sleep_ms(2000);
  t_full("T2", 2, s_short, 20000);
  sleep_ms(2000);
  t_pulls("T3", 3, s_short, false);
  sleep_ms(2000);
  t_pulls("T4", 4, s_short, true);
  sleep_ms(2000);
  t_pulls("T5", 5, s_no_red, false);
  sleep_ms(2000);
  ESP_LOGI(TAG, "cleanup: OTP update to a plain frame");
  fill_all(SEL_WHITE);
  draw_label(0);
  start(NULL);
  result("cleanup", "waveform", pull(120000));
  dcdc_soft_shutdown();
  printf(MENU);
  gpio_set_level(PIN_LED, 1);
}

// --- Setup -------------------------------------------------------------------

static void out_pin(int pin, int level) {
  gpio_config_t c = {.pin_bit_mask = 1ULL << pin, .mode = GPIO_MODE_OUTPUT};
  ESP_ERROR_CHECK(gpio_config(&c));
  gpio_set_level(pin, level);
}

static void in_pin(int pin, bool pullup) {
  gpio_config_t c = {.pin_bit_mask = 1ULL << pin,
                     .mode = GPIO_MODE_INPUT,
                     .pull_up_en = pullup};
  ESP_ERROR_CHECK(gpio_config(&c));
}

// Reads the left controller's memory, at about 50 kHz, to see which panel this is. A driver 8 panel needs its bits
// in the other order and a different waveform format. The weather firmware's panel.c handles both.
static uint8_t slow_byte(uint8_t out) {
  uint8_t in = 0;
  for (int i = 0; i < 8; i++, out <<= 1) {
    gpio_set_level(PIN_MOSI, out & 0x80);
    esp_rom_delay_us(10);
    gpio_set_level(PIN_SCK, 1);
    esp_rom_delay_us(10);
    in = (uint8_t)((in << 1) | gpio_get_level(PIN_MOSI));
    gpio_set_level(PIN_SCK, 0);
    esp_rom_delay_us(10);
  }
  return in;
}

static bool is_driver_b(void) {
  static const uint8_t booster[] = {0x71, 0x36};
  uint8_t otp[88];
  out_pin(PIN_SCK, 0);
  out_pin(PIN_MOSI, 0);
  reset_pins();
  gpio_set_level(PIN_DC, 0);
  cs(BOTH, true);
  slow_byte(0x70);
  cs(BOTH, false);
  gpio_set_level(PIN_DC, 1);
  cs(BOTH, true);
  for (int i = 0; i < 2; i++) slow_byte(booster[i]);
  cs(BOTH, false);
  gpio_set_level(PIN_DC, 0);
  cs(LEFT, true);
  slow_byte(0xB9);
  sleep_ms(1);
  gpio_set_level(PIN_DC, 1);
  gpio_set_direction(PIN_MOSI, GPIO_MODE_INPUT);
  gpio_set_pull_mode(PIN_MOSI, GPIO_PULLDOWN_ONLY);
  slow_byte(0);
  for (int i = 0; i < (int)sizeof(otp); i++) otp[i] = slow_byte(0);
  cs(BOTH, false);
  gpio_reset_pin(PIN_MOSI);
  return otp[0x16] == 0x3B && otp[0x0D] == 0x3B && (otp[0x28] & 0x80);
}

void app_main(void) {
  out_pin(PIN_PWR_EN, 0);
  out_pin(PIN_DC, 1);
  out_pin(PIN_RST, 1);
  out_pin(PIN_CS1, 1);
  out_pin(PIN_CS2, 1);
  out_pin(PIN_LED, 1);
  in_pin(PIN_BUSY1, false);
  in_pin(PIN_BUSY2, false);
  in_pin(PIN_BTN_A, true);
  in_pin(PIN_BTN_B, true);
  in_pin(PIN_BTN_MENU, true);
  sleep_ms(3000); // time to open the serial monitor
  while (!is_driver_b()) {
    printf("This isn't a driver B panel, so nothing will be drawn. See README.md.\n");
    sleep_ms(10000);
  }

  spi_bus_config_t bus = {
      .mosi_io_num = PIN_MOSI,
      .miso_io_num = -1,
      .sclk_io_num = PIN_SCK,
      .quadwp_io_num = -1,
      .quadhd_io_num = -1,
      .max_transfer_sz = SPI_CHUNK,
  };
  ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
  spi_device_interface_config_t dev = {
      .clock_speed_hz = 20 * 1000 * 1000,
      .mode = 0,
      .spics_io_num = -1,
      .queue_size = 1,
  };
  ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &dev, &s_spi));

  for (int h = 0; h < 2; h++) {
    s_bw[h] = heap_caps_malloc(HALF_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    s_red[h] = heap_caps_malloc(HALF_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    assert(s_bw[h] && s_red[h]);
  }

  ESP_LOGI(TAG, "busy1=%d busy2=%d", gpio_get_level(PIN_BUSY1),
           gpio_get_level(PIN_BUSY2));
  make_waveform(s_short, 4, TO_RED);
  make_waveform(s_strong, 9, TO_RED);
  make_waveform(s_no_red, 4, TO_BLACK);
  make_change_waveform(s_change20, true, 10, 1);
  make_change_waveform(s_change10, false, 9, 1);
  for (int i = 0; i < 3; i++) make_change_waveform(s_change_long[i], false, 9, i + 2);
  printf(MENU);

  for (;;) {
    if (!gpio_get_level(PIN_BTN_A)) {
      sleep_ms(50);
      run_looks();
    } else if (!gpio_get_level(PIN_BTN_B)) {
      sleep_ms(50);
      run_timing();
    } else if (!gpio_get_level(PIN_BTN_MENU)) {
      sleep_ms(50);
      run_fastest();
    }
    sleep_ms(20);
  }
}
