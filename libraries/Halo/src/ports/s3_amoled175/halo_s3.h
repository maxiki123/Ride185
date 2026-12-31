// The S3 board's own declarations: its pins and what its files give each other. Other boards never see this file.
#pragma once

#include "halo_internal.h"
#include "../esp32_common/halo_esp32.h"

// Waveshare ESP32-S3-Touch-LCD-1.85B (ESP32-S3R8, ST77916 QSPI, CST816S)
#define HALO_PIN_SD0 46
#define HALO_PIN_SD1 45
#define HALO_PIN_SD2 42
#define HALO_PIN_SD3 41
#define HALO_PIN_SCLK 40
#define HALO_PIN_CS 21
#define HALO_PIN_RST 3
#define HALO_PIN_TE 18  // internal panel TE (Waveshare example); not listed on external header
#define HALO_PIN_BL 5
// microSD on SDMMC 4-bit (distinct from the QSPI display pins named HALO_PIN_SD* above).
#define HALO_PIN_SD_CLK 15
#define HALO_PIN_SD_CMD 14
#define HALO_PIN_SD_D0 16
#define HALO_PIN_SD_D1 17
#define HALO_PIN_SD_D2 12
#define HALO_PIN_SD_D3 13
#define HALO_PIN_SDA 11
#define HALO_PIN_SCL 10
#define HALO_PIN_TP_INT 4
#define HALO_PIN_TP_RST 1
#define HALO_PIN_BOOT 0
// QMI8658 INT1 is not brought out on the 1.85B header. -1 means no GPIO wake; halo_power.cpp guards every use.
// QMI8658 I2C data (accelerometer/gyroscope/pedometer polling) remains available on the shared bus.
#define HALO_PIN_IMU_INT1 (-1)
#define HALO_HAS_IMU_WAKE 0
#define HALO_PIN_MCLK 2
#define HALO_PIN_BCLK 48
#define HALO_PIN_LRCK 38
#define HALO_PIN_DOUT 47
#define HALO_PIN_DIN 39
#define HALO_PIN_PA 9

// ---------- Дисплей (halo_display.cpp) ----------
bool hd_begin(uint32_t hz, int buffers, uint8_t brightness);
uint16_t *hd_buffer();                       // свободный DMA-буфер (ждёт, если все в очереди)
void hd_buffer2(uint16_t **a, uint16_t **b);  // два сразу — следующий и за ним (уходят двумя hd_send по порядку)
void hd_send(int x0, int y, int w, int rows);  // буфер, выданный hd_buffer, — в очередь (не ждёт)
void hd_wait_idle();                         // всё ушло на дисплей
bool hd_wait_te(uint32_t count, uint32_t timeout_ms);  // ждать, пока счётчик TE дойдёт до count (дошёл — сразу)
void hd_te_snapshot(uint32_t *count, uint32_t *rise);   // номер последнего TE и его время — согласованной парой
uint32_t hd_te_count();
uint32_t hd_te_period();
uint32_t hd_te_rise();
uint32_t hd_te_blank();                    // пауза TE: с её концом начинается проход по строкам
void hd_set_brightness(uint8_t level);       // между кадрами (зовёт движок)
void hd_set_power(bool on);                  // панель видна / погашена — тоже между кадрами
int hd_buffers();
void hd_state(int *fly, int *queued, int *free_bufs);  // очередь вывода — для sys (кто чего ждёт)
void hd_regs(char *out, int n);  // регистры канала DMA и SPI2 — для sys (разбор зависаний)

// Шина I2C тача (halo_touch.cpp): ещё одно устройство на ней (400 кГц), nullptr — не ответило или шины нет
struct i2c_master_dev_t;
i2c_master_dev_t *ht_i2c_device(uint8_t addr);
// Шина занята: задача тача держит её на время своих обменов, сон — на время сна (не уснуть посреди обмена)
void ht_bus_lock();
void ht_bus_unlock();
void ht_kick();  // прочитать отчёт тача сейчас (его прерывание могло быть выключено — сон)

// ---------- Сон и кнопки (halo_power.cpp, halo_frame.cpp) ----------
void hp_frame_end();  // движок, когда кадр уже на экране: уснуть, если просили; «притворяясь» — ждать пробуждения
void hf_swallow_boot();   // нажатие BOOT, которое разбудило: не нажатие (halo_frame.cpp)

// ---------- Тач (halo_touch.cpp) ----------
bool ht_begin();
