// Waveshare ESP32-S3-Touch-LCD-1.85B display output for Halo.
// QSPI ST77916, physical 360x360. Halo and the editor keep a 466x466 logical canvas: each damaged band is
// nearest-neighbour scaled here. Transfers are synchronous to keep the board port small and robust; the panel
// memory still receives only the damaged bands. No full framebuffer is kept in RAM.
#include <sdkconfig.h>
#if CONFIG_IDF_TARGET_ESP32S3 && !defined(HALO_BOARD_WT32SC01P)
#include "halo_s3.h"

#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_vendor.h>
#include "esp_lcd_st77916.h"
#include <esp_timer.h>
#include "st77916_init.h"

#define PHYS_W 360
#define PHYS_H 360
#define MAX_BUFS 2
#define MAX_PX (HALO_ROWS * HALO_W)
#define LCD_OPCODE_CMD (0x02u << 24)
#define LCD_OPCODE_COLOR (0x32u << 24)
#define LCD_CMD(c) (LCD_OPCODE_CMD | ((uint32_t)(c) << 8))
#define LCD_COLOR(c) (LCD_OPCODE_COLOR | ((uint32_t)(c) << 8))

static esp_lcd_panel_io_handle_t io;
static esp_lcd_panel_handle_t panel;
static SemaphoreHandle_t color_done;
static uint16_t *bufs[MAX_BUFS] = {nullptr, nullptr};
static uint16_t *scaled_buf;
static int next_buf;
static uint8_t bl_level = 180;
static volatile bool display_ready;

static bool IRAM_ATTR on_color_done(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *) {
  BaseType_t woken = pdFALSE;
  if (color_done) xSemaphoreGiveFromISR(color_done, &woken);
  return woken == pdTRUE;
}

static esp_lcd_panel_io_handle_t make_io(uint32_t hz) {
  esp_lcd_panel_io_spi_config_t c = {};
  c.cs_gpio_num = HALO_PIN_CS;
  c.dc_gpio_num = -1;
  c.spi_mode = 0;
  c.pclk_hz = hz;
  c.trans_queue_depth = 4;
  c.on_color_trans_done = on_color_done;
  c.lcd_cmd_bits = 32;
  c.lcd_param_bits = 8;
  c.flags.quad_mode = true;
  esp_lcd_panel_io_handle_t h = nullptr;
  if (esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &c, &h) != ESP_OK) return nullptr;
  return h;
}

uint16_t *hd_buffer() {
  return bufs[next_buf];
}

void hd_buffer2(uint16_t **a, uint16_t **b) {
  *a = bufs[next_buf];
  *b = bufs[(next_buf + 1) % MAX_BUFS];
}

void hd_send(int x0, int y, int w, int rows) {
  if (!display_ready || !scaled_buf || w <= 0 || rows <= 0) return;
  // Destination rectangle in 360x360. Bounds tile exactly between adjacent bands/spans.
  const int dx0 = (x0 * PHYS_W) / HALO_W;
  const int dx1 = ((x0 + w) * PHYS_W) / HALO_W;
  const int dy0 = (y * PHYS_H) / HALO_H;
  const int dy1 = ((y + rows) * PHYS_H) / HALO_H;
  const int dw = dx1 - dx0, dh = dy1 - dy0;
  if (dw <= 0 || dh <= 0) {
    next_buf = (next_buf + 1) % MAX_BUFS;
    return;
  }
  const uint16_t *src = bufs[next_buf];
  // Wait for the previous (synchronous) transfer before reusing the shared DMA buffer.
  xSemaphoreTake(color_done, 0);
  for (int py = 0; py < dh; py++) {
    int sy = ((dy0 + py) * HALO_H) / PHYS_H - y;
    sy = sy < 0 ? 0 : (sy >= rows ? rows - 1 : sy);
    const uint16_t *srow = src + sy * w;
    uint16_t *drow = scaled_buf + py * dw;
    for (int px = 0; px < dw; px++) {
      int sx = ((dx0 + px) * HALO_W) / PHYS_W - x0;
      sx = sx < 0 ? 0 : (sx >= w ? w - 1 : sx);
      drow[px] = srow[sx];  // Halo already byte-swapped pixels for RGB565 big-endian panels
    }
  }
  // esp_lcd_st77916 keeps the current window; draw_bitmap sends CASET/PASET/RAMWR then pixels.
  // Wait until DMA has really finished before the shared scaling buffer can be reused: a timeout here would let the
  // next band overwrite memory still being read by DMA, so the wait is deliberately unbounded on the happy path.
  const esp_err_t err = esp_lcd_panel_draw_bitmap(panel, dx0, dy0, dx1, dy1, scaled_buf);
  if (err == ESP_OK) {
    if (xSemaphoreTake(color_done, portMAX_DELAY) != pdTRUE) LOG("display: color completion wait failed\n");
  } else {
    LOG("display: draw_bitmap rejected band: %d\n", (int)err);
  }
  next_buf = (next_buf + 1) % MAX_BUFS;
}

void hd_wait_idle() {
  // Every hd_send above waits for its transfer-complete callback.
}

// The official 1.85B layout has no documented TE pin. A free-running 60 Hz clock gives Halo the same cadence.
#define TE_PERIOD_US 16667
static inline uint32_t te_now() { return (uint32_t)esp_timer_get_time(); }
static inline uint32_t te_cnt() { return te_now() / TE_PERIOD_US; }

bool hd_wait_te(uint32_t count, uint32_t timeout_ms) {
  const uint32_t deadline = te_now() + timeout_ms * 1000u;
  while ((int32_t)(te_cnt() - count) < 0 && (int32_t)(te_now() - deadline) < 0) vTaskDelay(pdMS_TO_TICKS(1));
  return (int32_t)(te_cnt() - count) >= 0;
}
void hd_te_snapshot(uint32_t *count, uint32_t *rise) {
  *count = te_cnt();
  *rise = *count * TE_PERIOD_US;
}
uint32_t hd_te_count() { return te_cnt(); }
uint32_t hd_te_period() { return TE_PERIOD_US; }
uint32_t hd_te_rise() { return te_cnt() * TE_PERIOD_US; }
uint32_t hd_te_blank() { return 500; }

static void backlight_write(uint8_t level) {
  ledcWrite(HALO_PIN_BL, level ? max(1, (int)level * level * 1023 / 65025) : 0);
}
void hd_set_brightness(uint8_t level) {
  bl_level = level;
  if (display_ready) backlight_write(level);
}
void hd_set_power(bool on) {
  if (display_ready) backlight_write(on ? bl_level : 0);
}
int hd_buffers() { return MAX_BUFS; }
void hd_state(int *fly, int *queued, int *free_bufs) {
  const bool busy = uxSemaphoreGetCount(color_done) == 0;
  *fly = busy ? 0 : -1;
  *queued = busy ? 1 : 0;
  *free_bufs = busy ? 0 : MAX_BUFS;
}
void hd_regs(char *out, int n) {
  snprintf(out, n, "ST77916 QSPI %dx%d (466 logical), synchronous", PHYS_W, PHYS_H);
}

bool hd_begin(uint32_t hz, int buffers, uint8_t brightness) {
  (void)buffers;
  color_done = xSemaphoreCreateBinary();
  if (!color_done) return false;
  bufs[0] = (uint16_t *)heap_caps_malloc(MAX_PX * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  bufs[1] = (uint16_t *)heap_caps_malloc(MAX_PX * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  scaled_buf = (uint16_t *)heap_caps_malloc(PHYS_W * HALO_ROWS * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!bufs[0] || !bufs[1] || !scaled_buf) {
    LOG("display: out of internal DMA memory\n");
    return false;
  }
  memset(bufs[0], 0, MAX_PX * 2);
  memset(bufs[1], 0, MAX_PX * 2);

  gpio_set_direction((gpio_num_t)HALO_PIN_CS, GPIO_MODE_OUTPUT);
  gpio_set_level((gpio_num_t)HALO_PIN_CS, 1);
  gpio_set_direction((gpio_num_t)HALO_PIN_RST, GPIO_MODE_OUTPUT);
  gpio_set_level((gpio_num_t)HALO_PIN_RST, 1);

  spi_bus_config_t bus = {};
  bus.sclk_io_num = HALO_PIN_SCLK;
  bus.data0_io_num = HALO_PIN_SD0;
  bus.data1_io_num = HALO_PIN_SD1;
  bus.data2_io_num = HALO_PIN_SD2;
  bus.data3_io_num = HALO_PIN_SD3;
  bus.max_transfer_sz = PHYS_W * HALO_ROWS * 2;
  if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) {
    LOG("display: QSPI bus init failed\n");
    return false;
  }
  // Read panel revision at a conservative clock, exactly as Waveshare's example does.
  io = make_io(5 * 1000 * 1000);
  if (!io) return false;
  uint8_t reg[4] = {0, 0, 0, 0};
  esp_lcd_panel_io_rx_param(io, (0x0Bu << 24) | (0x04u << 8), reg, sizeof(reg));
  esp_lcd_panel_io_del(io);
  io = make_io(hz ? hz : 80 * 1000 * 1000);
  if (!io) return false;

  st77916_vendor_config_t vendor = {};
  vendor.flags.use_qspi_interface = 1;
  if (reg[0] == 0x00 && reg[1] == 0x02 && reg[2] == 0x7F && reg[3] == 0x7F) {
    vendor.init_cmds = vendor_specific_init_version_2;
    vendor.init_cmds_size = sizeof(vendor_specific_init_version_2) / sizeof(st77916_lcd_init_cmd_t);
  } else {
    vendor.init_cmds = vendor_specific_init_version_1;
    vendor.init_cmds_size = sizeof(vendor_specific_init_version_1) / sizeof(st77916_lcd_init_cmd_t);
  }
  esp_lcd_panel_dev_config_t pc = {};
  pc.reset_gpio_num = HALO_PIN_RST;
  pc.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
  pc.bits_per_pixel = 16;
  pc.flags.reset_active_high = 0;
  pc.vendor_config = &vendor;
  if (esp_lcd_new_panel_st77916(io, &pc, &panel) != ESP_OK) {
    LOG("display: ST77916 panel create failed\n");
    return false;
  }
  esp_lcd_panel_reset(panel);
  esp_lcd_panel_init(panel);
  esp_lcd_panel_disp_on_off(panel, true);

  ledcAttach(HALO_PIN_BL, 20000, 10);
  display_ready = true;
  hd_set_brightness(brightness ? brightness : 180);
  LOG("display: ST77916 QSPI 360x360 ready (reg %02x %02x %02x %02x)\n", reg[0], reg[1], reg[2], reg[3]);
  return true;
}
#endif
