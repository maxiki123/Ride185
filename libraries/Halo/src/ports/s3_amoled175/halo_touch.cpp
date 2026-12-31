// CST816S capacitive touch + BQ27220 fuel gauge for Waveshare ESP32-S3-Touch-LCD-1.85B.
// Polling is deliberate: CST816S report registers auto-clear and polling avoids relying on undocumented INT timing.
// Physical coordinates 0..359 are mapped back into Halo's 466x466 logical canvas.
#include <sdkconfig.h>
#if CONFIG_IDF_TARGET_ESP32S3 && !defined(HALO_BOARD_WT32SC01P)
#include "halo_s3.h"

#include <driver/gpio.h>
#include <driver/i2c_master.h>

static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t dev, gauge;
static SemaphoreHandle_t bus_mx;
static TaskHandle_t task;
static volatile uint8_t pwr_ev;
static HaloBattery batt;
static portMUX_TYPE batt_mux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t batt_at;

#define HIST 8
static HaloTouchSample hist[HIST];
static int hist_n, hist_head;
static portMUX_TYPE hist_mux = portMUX_INITIALIZER_UNLOCKED;

void ht_bus_lock() { if (bus_mx) xSemaphoreTake(bus_mx, portMAX_DELAY); }
void ht_bus_unlock() { if (bus_mx) xSemaphoreGive(bus_mx); }

int halo_touch_samples(HaloTouchSample *out, int max) {
  portENTER_CRITICAL(&hist_mux);
  const int n = min(max, hist_n);
  for (int i = 0; i < n; i++) out[i] = hist[(hist_head - i + HIST) % HIST];
  portEXIT_CRITICAL(&hist_mux);
  return n;
}

uint8_t halo_pwr_event() { return __atomic_exchange_n(&pwr_ev, 0, __ATOMIC_RELAXED); }

HaloBattery halo_battery() {
  portENTER_CRITICAL(&batt_mux);
  const HaloBattery b = batt;
  portEXIT_CRITICAL(&batt_mux);
  return b;
}

// BQ27220: standard command protocol, 16-bit little-endian readings.
static bool gauge_word(uint8_t cmd, uint16_t *out) {
  uint8_t b[2] = {0, 0};
  if (!gauge || i2c_master_transmit_receive(gauge, &cmd, 1, b, 2, 30) != ESP_OK) return false;
  *out = (uint16_t)(b[0] | (b[1] << 8));
  return true;
}

static void battery_poll() {
  static bool retrySoon=false;
  if (!gauge || (batt_at && millis() - batt_at < (retrySoon?350u:2000u))) return;
  batt_at = millis();
  uint16_t mv = 0, soc = 0, cur = 0;
  bool okv=gauge_word(0x08,&mv);
  if(!okv||mv<2500||mv>4500) okv=gauge_word(0x08,&mv);
  bool okc=gauge_word(0x0C,&cur);
  if(!okc||cur==0x8000||cur==0xffff)okc=gauge_word(0x0C,&cur);
  const bool oks=gauge_word(0x2C,&soc);
  HaloBattery b = {};
  b.ok = okv;
  b.present = okv && mv >= 2500 && mv <= 4500;
  b.mv = b.present ? mv : 0;
  b.percent = b.present && oks && soc<=100 ? (int8_t)soc : -1;
  const int16_t ma = (int16_t)cur;
  b.sampleMs=batt_at;
  b.currentValid=b.present && okc && ma!=-32768 && ma>=-3000 && ma<=3000;
  // One short retry, without holding the touch bus during the wait.
  if(!b.currentValid && !retrySoon){retrySoon=true;return;}
  retrySoon=false;
  b.currentMa=ma;
  auto capacity=[&](uint8_t cmd)->uint16_t{
    uint16_t v=0;
    return b.present && gauge_word(cmd,&v) ? v : 0xffff;
  };
  b.remainingMah=capacity(0x10);
  b.fullMah=capacity(0x12);
  b.designMah=capacity(0x3C);
  if(b.designMah!=500 || b.fullMah<1 || b.fullMah>600) b.percent=-1;
  b.charging = b.currentValid && ma > 10;
  b.usb = b.charging;
  b.vbus_mv = 0;
  b.vsys_mv = b.mv;
  b.temp10 = 250;
  portENTER_CRITICAL(&batt_mux);
  batt = b;
  portEXIT_CRITICAL(&batt_mux);
}

static void release(const char *why) {
  (void)why;
  portENTER_CRITICAL(&hist_mux);
  hist_n = 0;
  portEXIT_CRITICAL(&hist_mux);
}

static bool read_touch(int *x, int *y) {
  if (!dev) return false;
  uint8_t reg = 0x02, fingers = 0;
  ht_bus_lock();
  const bool ok = i2c_master_transmit_receive(dev, &reg, 1, &fingers, 1, 20) == ESP_OK;
  ht_bus_unlock();
  if (!ok || fingers == 0 || fingers > 5) return false;
  uint8_t b[4] = {0, 0, 0, 0};
  reg = 0x03;
  ht_bus_lock();
  const bool ok2 = i2c_master_transmit_receive(dev, &reg, 1, b, 4, 20) == ESP_OK;
  ht_bus_unlock();
  if (!ok2) return false;
  const int px = ((b[0] & 0x0F) << 8) | b[1];
  const int py = ((b[2] & 0x0F) << 8) | b[3];
  *x = constrain(px * HALO_W / 360, 0, HALO_W - 1);
  *y = constrain(py * HALO_H / 360, 0, HALO_H - 1);
  return true;
}

static void touch_task(void *) {
  uint32_t last_report = 0;
  for (;;) {
    int x = 0, y = 0;
    const bool down = read_touch(&x, &y);
    if (down) {
      const uint32_t t = (uint32_t)esp_timer_get_time();
      const HaloTouchSample s = {(int16_t)x, (int16_t)y, t};
      portENTER_CRITICAL(&hist_mux);
      hist_head = (hist_head + 1) % HIST;
      hist[hist_head] = s;
      if (hist_n < HIST) hist_n++;
      portEXIT_CRITICAL(&hist_mux);
      last_report = millis();
    } else if (hist_n && millis() - last_report > 60) {
      release("lift");
    }
    ht_bus_lock();
    battery_poll();
    ht_bus_unlock();
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

void ht_kick() { if (task) xTaskNotifyGive(task); }

i2c_master_dev_t *ht_i2c_device(uint8_t addr) {
  if (!bus || i2c_master_probe(bus, addr, 50) != ESP_OK) return nullptr;
  i2c_device_config_t dc = {};
  dc.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  dc.device_address = addr;
  dc.scl_speed_hz = 400000;
  i2c_master_dev_handle_t h = nullptr;
  return i2c_master_bus_add_device(bus, &dc, &h) == ESP_OK ? h : nullptr;
}

HaloI2c halo_i2c(uint8_t addr) { return ht_i2c_device(addr); }

bool halo_i2c_write(HaloI2c d, uint8_t reg, uint8_t val) {
  const uint8_t w[2] = {reg, val};
  if (!d) return false;
  ht_bus_lock();
  const bool ok = i2c_master_transmit(d, w, 2, 20) == ESP_OK;
  ht_bus_unlock();
  return ok;
}

bool halo_i2c_read(HaloI2c d, uint8_t reg, uint8_t *buf, int n) {
  if (!d) return false;
  ht_bus_lock();
  const bool ok = i2c_master_transmit_receive(d, &reg, 1, buf, n, 20) == ESP_OK;
  ht_bus_unlock();
  return ok;
}

bool ht_begin() {
  bus_mx = xSemaphoreCreateMutex();
  i2c_master_bus_config_t bc = {};
  bc.i2c_port = I2C_NUM_0;
  bc.sda_io_num = (gpio_num_t)HALO_PIN_SDA;
  bc.scl_io_num = (gpio_num_t)HALO_PIN_SCL;
  bc.clk_source = I2C_CLK_SRC_DEFAULT;
  bc.glitch_ignore_cnt = 7;
  bc.flags.enable_internal_pullup = 1;
  if (i2c_new_master_bus(&bc, &bus) != ESP_OK) return false;

  gpio_set_direction((gpio_num_t)HALO_PIN_TP_RST, GPIO_MODE_OUTPUT);
  gpio_set_level((gpio_num_t)HALO_PIN_TP_RST, 0);
  delay(10);
  gpio_set_level((gpio_num_t)HALO_PIN_TP_RST, 1);
  delay(50);

  i2c_device_config_t dc = {};
  dc.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  dc.device_address = 0x15;  // CST816S
  dc.scl_speed_hz = 400000;
  const bool found = i2c_master_probe(bus, 0x15, 50) == ESP_OK;
  if (found && i2c_master_bus_add_device(bus, &dc, &dev) != ESP_OK) dev = nullptr;

  dc.device_address = 0x55;  // BQ27220
  if (i2c_master_probe(bus, 0x55, 50) == ESP_OK) i2c_master_bus_add_device(bus, &dc, &gauge);

  halo_command("battery", [](const char *) {
    const HaloBattery b = halo_battery();
    if(!b.currentValid)LOG("battery: current unavailable, %u mV\n",unsigned(b.mv));
    else LOG("battery: %u mV, %+d mA, %+d mW\n",unsigned(b.mv),int(b.currentMa),int(b.mv)*int(b.currentMa)/1000);
  });
  halo_command("pwr", [](const char *a) {
    __atomic_fetch_or(&pwr_ev, strstr(a, "long") ? HALO_PWR_LONG : HALO_PWR_CLICK, __ATOMIC_RELAXED);
  });

  xTaskCreatePinnedToCore(touch_task, "halo_touch", 4096, nullptr, 12, &task, 0);
  LOG("touch: CST816S %s, BQ27220 %s\n", found ? "ok" : "NOT FOUND", gauge ? "ok" : "NOT FOUND");
  return found;
}
#endif
