// Waveshare ESP32-S3-Touch-LCD-1.85B port. Logical UI canvas stays 466x466 to match the original Halo/WASM engine;
// halo_display.cpp scales the output to the real 360x360 ST77916 and maps CST816S coordinates back to 466.
#pragma once

#define HALO_W 466
#define HALO_H 466
#define HALO_ROWS 16                                // строк в пачке
#define HALO_BANDS ((HALO_H + HALO_ROWS - 1) / HALO_ROWS)
#define HALO_HOT IRAM_ATTR __attribute__((noinline))  // горячий код рисования — во внутренней памяти
#define HALO_PX(c) __builtin_bswap16(c)            // a pixel in memory: the panel takes the high byte first
#define HALO_CPU_MHZ 240
#define HALO_TLS __thread
#define HALO_ROUND 1  // the screen is a circle: nothing outside it is drawn
