// PCF85063 real-time clock (I2C 0x51 on the 1.85B) for offline time keeping.
#pragma once
#include <time.h>

static HaloI2c rtc_dev;
static bool rtc_ready;

static uint8_t rtc_bcd(int v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }
static int rtc_unbcd(uint8_t v) { return (v >> 4) * 10 + (v & 15); }

static int64_t rtc_days_from_civil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097LL + (int64_t)doe - 719468LL;
}

bool rtc_begin() {
  rtc_dev = halo_i2c(0x51);
  rtc_ready = rtc_dev != nullptr;
  if (rtc_ready) {
    // Preserve oscillator-stop until a trusted time is written.
    halo_i2c_write(rtc_dev, 0x00, 0x00);
  }
  return rtc_ready;
}

bool rtc_set_epoch(int64_t epoch) {
  if (!rtc_ready || epoch < 1735689600LL) return false;
  time_t t = (time_t)epoch;
  struct tm g;
  gmtime_r(&t, &g);
  bool ok = true;
  ok &= halo_i2c_write(rtc_dev, 0x00, 0x00);
  ok &= halo_i2c_write(rtc_dev, 0x04, rtc_bcd(g.tm_sec) & 0x7F);
  ok &= halo_i2c_write(rtc_dev, 0x05, rtc_bcd(g.tm_min));
  ok &= halo_i2c_write(rtc_dev, 0x06, rtc_bcd(g.tm_hour));
  ok &= halo_i2c_write(rtc_dev, 0x07, rtc_bcd(g.tm_mday));
  ok &= halo_i2c_write(rtc_dev, 0x08, rtc_bcd(g.tm_wday));  // PCF: 0 = Sunday
  ok &= halo_i2c_write(rtc_dev, 0x09, rtc_bcd(g.tm_mon + 1));
  ok &= halo_i2c_write(rtc_dev, 0x0A, rtc_bcd((g.tm_year + 1900) % 100));
  LOG("rtc: %s UTC %04d-%02d-%02d %02d:%02d:%02d\n", ok ? "set" : "write failed",
      g.tm_year + 1900, g.tm_mon + 1, g.tm_mday, g.tm_hour, g.tm_min, g.tm_sec);
  return ok;
}

bool rtc_get_epoch(int64_t *out) {
  if (!rtc_ready) return false;
  uint8_t r[7] = {};
  if (!halo_i2c_read(rtc_dev, 0x04, r, 8)) return false;
  if (r[0] & 0x80) {
    LOG("rtc: oscillator stop flag set — time invalid\n");
    return false;
  }
  const int sec = rtc_unbcd(r[0] & 0x7F), min = rtc_unbcd(r[1] & 0x7F);
  const int hour = rtc_unbcd(r[2] & 0x3F), day = rtc_unbcd(r[3] & 0x3F);
  const int mon = rtc_unbcd(r[5] & 0x1F), yr = 2000 + rtc_unbcd(r[6]);
  if (mon < 1 || mon > 12 || day < 1 || day > 31 || hour > 23 || min > 59 || sec > 59) return false;
  const int64_t days = rtc_days_from_civil(yr, (unsigned)mon, (unsigned)day);
  if (days < 20000) return false;
  *out = days * 86400LL + hour * 3600LL + min * 60LL + sec;
  return true;
}

void rtc_restore_system_time() {
  int64_t t = 0;
  bool valid=false;
  for(int i=0;i<3 && !valid;i++){
    valid=rtc_get_epoch(&t) && t>1735689600LL;
    if(!valid)delay(25);
  }
  if (valid) {
    const struct timeval tv = {(time_t)t, 0};
    settimeofday(&tv, nullptr);
    LOG("rtc: restored system UTC %lld\n", (long long)t);
  } else {
    LOG("rtc: no valid saved time\n");
  }
}
