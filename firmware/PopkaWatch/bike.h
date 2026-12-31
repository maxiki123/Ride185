// Stage-1 cycling computer + offline foundation for PopkaStudio on the 1.85B:
// BLE GATT GPS/time telemetry, PCF85063 time persistence, SD_MMC probe/logging, touch dashboard.
// WiFi is intentionally not started in this build.
#pragma once
#include <esp_random.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <SD_MMC.h>
#include "rtc.h"
#include "bikehud.h"
#include "sd_book.h"
#include "bikehud_draw.h"

#define BIKE_SD_CLK 15
#define BIKE_SD_CMD 14
#define BIKE_SD_D0 16
#define BIKE_SD_D1 17
#define BIKE_SD_D2 12
#define BIKE_SD_D3 13
#define BIKE_BTN_BOOT 0
#define BIKE_H HALO_H
#define BIKE_SVC "6e6f6b65-3138-3542-2d42-494b45000001"
#define BIKE_RX  "6e6f6b65-3138-3542-2d42-494b45000002"
#define BIKE_TX  "6e6f6b65-3138-3542-2d42-494b45000003"

static BLEServer *bike_srv;
static BLECharacteristic *bike_rx, *bike_tx;
static volatile bool bike_ble_on, bike_connected;
static bool net_ble_on = true;
static bool net_ble_peer_old = false, net_ble_peer_bikehud = false;
static portMUX_TYPE bike_mux = portMUX_INITIALIZER_UNLOCKED;
static char bike_ring[768];
static uint16_t bike_head, bike_tail;

static bool bike_sd_ok;
static bool bike_recording, bike_paused = false, bike_have_fix, bike_have_prev, bike_ever_fix;
static uint32_t bike_last_fix_ms, bike_prev_fix_ms, bike_elapsed_ms, bike_moving_ms;
static double bike_lat, bike_lon, bike_prev_lat, bike_prev_lon, bike_dist_m;
static float bike_speed, bike_course, bike_alt, bike_acc, bike_prev_alt;
static float bike_max_speed, bike_ascent, bike_descent;
static char bike_summary[320];
static char bike_line[128];
static uint8_t bike_line_n;
static File bike_log;
static bool bike_active;
static bool bike_home_settings, bike_home_map;
// 1 menu, 2 brightness, 3 Bluetooth, 4 settings, 5 history, 6 shortcuts, 7 order, 8 cards.
static int rideMenu;
static bool controlFromMenu;
static int quickReturnPage=-1,quickReturnParent;
static bool bike_home_shortcut(int dir) {
  return dir == 2 || dir == 1 || dir == -1;
}
static uint32_t bike_stay, bike_started_ms;
enum BikePanel { BIKE_CONTROLS, BIKE_OPTIONS, BIKE_CONFIRM, BIKE_RESULT };
static BikePanel bike_panel = BIKE_CONTROLS;
static bool bike_saved, bike_write_failed;
static uint32_t bike_points_written;
static bool bike_auto_paused;
static uint32_t bike_slow_since;
static float bike_profile[64];
static int bike_profile_n, bike_profile_next;
static double bike_profile_dist;
static int bike_page;

static int bike_return_page = -1;
static bool bike_turn_seen;
static uint32_t bike_turn_clear_ms;
static bool bike_phone_have_prev, bike_phone_alt_valid;
static uint32_t bike_last_nav_seq;

// ---- Offline map (SD .pkt 128x128 RGB565 tiles) + binary route (.pkr) ----
#define BIKE_TILE 128
#define BIKE_GRID 5
#define BIKE_MAP_X (HALO_W / 2.0f)
#define BIKE_MAP_Y 292.0f
#define BIKE_MAX_PTS 256
struct BikePt { float lat, lon, ele, dist; };
static uint16_t *bike_tile_cache;
static int16_t bike_tile_x[BIKE_GRID * BIKE_GRID], bike_tile_y[BIKE_GRID * BIKE_GRID];
static BikePt *bike_pts;
static int bike_pt_n;
static float bike_route_total;
static int bike_map_zoom = 15, bike_map_cz = -1, bike_map_cx = -1, bike_map_cy = -1;
static int bike_center_gx, bike_center_gy;
static float bike_along_m, bike_offroute_m, bike_remain_m, bike_next_m, bike_turn_deg;
static float bike_rc = 1.0f, bike_rs = 0.0f;
static bool bike_route_ok, bike_on_route;
static uint8_t bike_touch_owner;
static uint32_t bike_press_ms;
static bool bike_btn_prev, bike_key_armed;
static inline void bike_redraw() { halo_damage(0, 0, HALO_W - 1, HALO_H - 1); }

static float bike_haversine(double la1, double lo1, double la2, double lo2) {
  const double r = 6371000.0, d2r = 0.017453292519943295;
  const double p1 = la1 * d2r, p2 = la2 * d2r, dp = (la2 - la1) * d2r, dl = (lo2 - lo1) * d2r;
  const double a = sin(dp / 2) * sin(dp / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
  return (float)(r * 2 * atan2(sqrt(a), sqrt(1 - a)));
}

static void bike_world_px(double lat, double lon, double *x, double *y) {
  const double n = (double)(BIKE_TILE * (1 << bike_map_zoom));
  double la = lat * 0.017453292519943295;
  *x = (lon + 180.0) / 360.0 * n;
  *y = (1.0 - log(tan(la) + 1.0 / cos(la)) / 3.14159265358979323846) * 0.5 * n;
}

static void bike_map_load_route() {
  if (!bike_sd_ok || !bike_pts) return;
  File f = SD_MMC.open("/bike/routes/current.pkr", FILE_READ);
  if (!f) { LOG("map: route file missing\n"); return; }
  uint8_t h[8]; if (f.read(h, 8) != 8 || memcmp(h, "PKR1", 4)) { f.close(); LOG("map: bad route header\n"); return; }
  uint32_t n = h[4] | h[5] << 8 | h[6] << 16 | (uint32_t)h[7] << 24;
  if (n > BIKE_MAX_PTS) n = BIKE_MAX_PTS;
  int got = 0;
  while (got < (int)n && f.read((uint8_t *)&bike_pts[got], sizeof(BikePt)) == sizeof(BikePt)) got++;
  f.close();
  bike_pt_n = got;
  bike_route_ok = got >= 2;
  bike_route_total = got ? bike_pts[got - 1].dist : 0;
  LOG("map: route loaded %d pts, %.0f m\n", got, (double)bike_route_total);
}

static void bike_map_load_tiles(bool force) {
  if (!bike_sd_ok || !bike_tile_cache) return;
  double fl = 31.2304, fo = 121.4737;
  if (bike_pt_n) { double a = 1e9, b = -1e9, c = 1e9, d = -1e9; for (int k = 0; k < bike_pt_n; k++) { a = fmin(a, bike_pts[k].lat); b = fmax(b, bike_pts[k].lat); c = fmin(c, bike_pts[k].lon); d = fmax(d, bike_pts[k].lon); } fl = (a + b) * 0.5; fo = (c + d) * 0.5; }
  double lat = bike_have_fix ? bike_lat : fl;
  double lon = bike_have_fix ? bike_lon : fo;
  double gx, gy; bike_world_px(lat, lon, &gx, &gy);
  bike_center_gx = (int)lround(gx); bike_center_gy = (int)lround(gy);
  const int cx = (bike_center_gx / BIKE_TILE) >> bike_map_zoom;  // not used: world already scaled
  (void)cx;
  // World pixel is at zoom z already: tile coordinate = world / 128.
  const int tcx = bike_center_gx / BIKE_TILE, tcy = bike_center_gy / BIKE_TILE;
  if (!force && tcx == bike_map_cx && tcy == bike_map_cy) return;
  bike_map_cx = tcx; bike_map_cy = tcy;
  bool any = false;
  for (int dy = -2; dy <= 2; dy++) for (int dx = -2; dx <= 2; dx++) {
    const int slot = (dy + 2) * BIKE_GRID + (dx + 2), tx = tcx + dx, ty = tcy + dy;
    bike_tile_x[slot] = -1; bike_tile_y[slot] = -1;
    if (tx < 0 || ty < 0) continue;
    char path[64]; snprintf(path, sizeof(path), "/bike/tiles/%d/%d/%d.pkt", bike_map_zoom, tx, ty);
    File f = SD_MMC.open(path, FILE_READ);
    if (!f) continue;
    uint8_t h[14];
    const bool ok = f.read(h, 14) == 14 && !memcmp(h, "PKT1", 4);
    if (ok) {
      uint16_t *dst = bike_tile_cache + slot * BIKE_TILE * BIKE_TILE;
      if (f.read((uint8_t *)dst, BIKE_TILE * BIKE_TILE * 2) == BIKE_TILE * BIKE_TILE * 2) {
        // Stylise source tiles into the same night-racing HUD palette as the bike pages:
        // water -> deep electric blue, parks -> violet, roads -> neon cyan, light labels -> removed.
        auto c565 = [](int r, int g, int b) -> uint16_t {
          return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
        };
        for (int n = 0; n < BIKE_TILE * BIKE_TILE; n++) {
          const uint16_t v = dst[n];
          const int r = (((v >> 11) & 31) << 3) | ((v >> 13) & 7), g = (((v >> 5) & 63) << 2) | ((v >> 9) & 3), b = ((v & 31) << 3) | ((v >> 2) & 7);
          uint16_t o;
          if (r > 125 && g > 155 && b > 165) o = c565(10, 10, 92);             // baked labels -> map bg
          else if (b > g + 20 && b > r + 30) o = c565(4, 7, 52);               // water: deep navy
          else if (g > r + 25 && g > b + 12) o = c565(14, 18, 126);            // blocks: violet-blue
          else if (r > 55 && g > 60 && b > 60) o = c565(24, 96, 255);          // roads: electric blue
          else o = c565(11, 12, 92);                                            // asphalt
          dst[n] = o;
        }
        bike_tile_x[slot] = tx; bike_tile_y[slot] = ty; any = true;
      }
    }
    f.close();
  }
  LOG("map: tiles around %d,%d z%d: %s\n", tcx, tcy, bike_map_zoom, any ? "loaded" : "not found");
}

static void bike_route_progress() {
  bike_along_m = 0; bike_offroute_m = 0; bike_remain_m = bike_route_total; bike_next_m = 0;
  bike_on_route = false; bike_turn_deg = 0;
  if (!bike_route_ok || !bike_have_fix) return;
  const double lat0 = bike_lat * 0.017453292519943295;
  const double mx = 111320.0 * cos(lat0), my = 110540.0;
  float best = 1e12f, best_along = 0; int best_i = 0;
  double best_px = 0, best_py = 0;
  for (int i = 0; i + 1 < bike_pt_n; i++) {
    const double ax = (bike_pts[i].lon - bike_lon) * mx, ay = (bike_pts[i].lat - bike_lat) * my;
    const double bx = (bike_pts[i + 1].lon - bike_lon) * mx, by = (bike_pts[i + 1].lat - bike_lat) * my;
    const double dx = bx - ax, dy = by - ay, den = dx * dx + dy * dy;
    double t = den > 0 ? -(ax * dx + ay * dy) / den : 0;
    if (t < 0) t = 0; else if (t > 1) t = 1;
    const double px = ax + t * dx, py = ay + t * dy, d = sqrt(px * px + py * py);
    if ((float)d < best) {
      best = (float)d; best_along = bike_pts[i].dist + (float)t * (bike_pts[i + 1].dist - bike_pts[i].dist);
      best_i = i; best_px = px; best_py = py;
    }
  }
  bike_offroute_m = best; bike_along_m = best_along;
  bike_remain_m = bike_route_total > best_along ? bike_route_total - best_along : 0;
  bike_on_route = best < 32.0f;
  float target_e = 0, target_n = 0;
  if (bike_on_route) {
    // Look ahead ~35 m along the route: the next meaningful bend (or the destination) becomes the cue.
    int j = best_i + 1;
    while (j < bike_pt_n - 1 && bike_pts[j].dist - best_along < 35.0f) j++;
    const BikePt &q = bike_pts[j];
    const BikePt &p = bike_pts[min(j, bike_pt_n - 2)];
    // bearing of route direction around the look-ahead point vs. current heading
    target_e = (q.lon - bike_lon) * mx; target_n = (q.lat - bike_lat) * my;
    (void)p;
    bike_next_m = fmaxf(0.0f, q.dist - best_along);
  } else {
    // Off route (>32 m): rejoin calculation — steer to the projected nearest point on the route.
    target_e = best_px; target_n = best_py; bike_next_m = best;
  }
  const float bearing = atan2f((float)target_e, (float)target_n) * 57.29578f;
  float td = bearing - bike_course;
  while (td > 180) td -= 360; while (td < -180) td += 360;
  bike_turn_deg = td;
}

static void bike_update_tx() {
  if (!bike_tx) return;
  const uint32_t el = bike_elapsed_ms / 1000, mv = bike_moving_ms / 1000;
  const float avg = mv ? (float)(bike_dist_m / mv * 3.6f) : 0;
  snprintf(bike_summary, sizeof(bike_summary),
           "R,%.0f,%.1f,%.1f,%.1f,%lu,%lu,%.1f,%.1f,%d,%d,%d,%d,%d",
           bike_dist_m, (double)bike_speed, (double)avg, (double)bike_max_speed, (unsigned long)el,
           (unsigned long)mv, bike_have_fix ? (double)bike_alt : 0.0, (double)bike_ascent,
           bike_recording ? 1 : 0, bike_paused ? 1 : 0, bike_have_fix ? 1 : 0, bike_ble_on ? 1 : 0,
           bike_sd_ok ? 1 : 0);
  bike_tx->setValue(String(bike_summary));
  if (bike_connected) bike_tx->notify();
}

struct RideSample { float lat,lon; bool gap; float speed,alt; };
static float rideHigh;
static uint32_t rideStamp;
static RideSample ride_path[512];
static int ride_count;
static bool ride_gap;
static unsigned ride_stride,ride_skip;
static void ride_add(double lat,double lon,float speed,float height) {
  if(isfinite(height))rideHigh=fmaxf(rideHigh,height);
  if (!ride_gap && ride_count>1 && ++ride_skip<ride_stride) {
    ride_path[ride_count-1].lat=lat; ride_path[ride_count-1].lon=lon; ride_path[ride_count-1].speed=speed; ride_path[ride_count-1].alt=height;
    return;
  }
  ride_skip=0;
  if (ride_count==512) {
    if (ride_stride<4096) ride_stride*=2;
    // Keep endpoints and never join across a pause during downsampling.
    for(int i=1;i<=255;i++) {
      bool gap=ride_path[2*i-1].gap || ride_path[2*i].gap;
      ride_path[i]=ride_path[2*i]; ride_path[i].gap=gap;
    }
    ride_path[256]=ride_path[511]; ride_count=257;
  }
  ride_path[ride_count++]={(float)lat,(float)lon,ride_gap,speed,height};
  ride_gap=false;
}
#include "ride_review.h"
static uint32_t trackToken,trackCursor,trackRequestAt,trackSession,recovered;
static bool trackBound,trackPending,trackFailed;
static int trackAttempts;
static void trackSend(uint8_t op){
  uint8_t req[9]={op};
  memcpy(req+1,&trackToken,4);memcpy(req+5,&trackCursor,4);
  bh_notify(req,9);
}
static void bike_reset_ride() {
  if(bikehud_nav_fresh() && (bh.flags&BH_FLAG_SIM))return;
  trackToken=esp_random()|1;trackCursor=gpsFix;trackSession=bh_session;
  trackPending=trackBound=trackFailed=false;trackRequestAt=0;trackAttempts=0;recovered=0;
  bike_last_nav_seq=0;
  if(phoneExt && bh.connected)trackSend(0x90);
  rideStamp=time(nullptr);rideHigh=NAN;reviewMode=0;historyError=false;reconnectHidden=false;
  ride_count=0; ride_gap=true; ride_stride=1; ride_skip=0;
  bike_phone_have_prev = bike_phone_alt_valid = false;
  bike_turn_seen=false;
  bike_return_page=-1;
  bike_turn_clear_ms=0;
  bike_started_ms=millis();
  bike_panel = BIKE_CONTROLS;
  bike_auto_paused = bike_saved = bike_write_failed = false;
  bike_slow_since = bike_points_written = 0;
  bike_profile_n=bike_profile_next=0; bike_profile_dist=0;
  bike_dist_m = 0, bike_elapsed_ms = 0, bike_moving_ms = 0, bike_max_speed = 0, bike_ascent = 0, bike_descent = 0;
  bike_have_prev = false, bike_recording = true, bike_paused = false;
  if (bike_sd_ok) {
    if (bike_log) bike_log.close();
    // Never truncate the previous ride on boot.
    char path[64];
    snprintf(path,sizeof(path),"/bike/rides/%lu-%08lx.csv",(unsigned long)time(nullptr),(unsigned long)esp_random());
    bike_log = SD_MMC.open(path, FILE_APPEND);
    if (bike_log) bike_log.println("ms,lat,lon,alt_m,speed_kmh,course,acc_m");
  }
  LOG("bike: ride reset\n");
  bike_update_tx();
}

static void bike_apply_gps(double lat, double lon, float spd, float course, float alt, float acc) {
  const uint32_t now = millis();
  const bool first = !bike_ever_fix;
  if (first) bike_recording = true, bike_ever_fix = true;
  if (bike_have_prev && bike_recording && !bike_paused) {
    const uint32_t dt = now - bike_prev_fix_ms;
    if (dt > 0 && dt < 15000) {
      const float d = bike_haversine(bike_prev_lat, bike_prev_lon, lat, lon);
      if (d < 500.0f) {
        bike_dist_m += d;
        bike_elapsed_ms += dt;
        if (spd > 0.5f) bike_moving_ms += dt;
        if (spd > bike_max_speed) bike_max_speed = spd;
        if (alt > -1000 && bike_prev_alt > -1000) {
          const float da = alt - bike_prev_alt;
          if (da > 0.4f) bike_ascent += da;
          else if (da < -0.4f) bike_descent -= da;
        }
      }
    }
  }
  bike_lat = lat, bike_lon = lon, bike_speed = spd, bike_course = course, bike_alt = alt, bike_acc = acc;
  bike_last_fix_ms = now, bike_have_fix = true;
  bike_prev_lat = lat, bike_prev_lon = lon, bike_prev_alt = alt, bike_prev_fix_ms = now, bike_have_prev = true;
  if (bike_sd_ok && bike_log && bike_recording && !bike_paused) {
    char row[128];
    snprintf(row, sizeof(row), "%lu,%.7f,%.7f,%.1f,%.1f,%.1f,%.1f", (unsigned long)now, lat, lon,
             (double)alt, (double)spd, (double)course, (double)acc);
    if (bike_log.println(row) < strlen(row) || bike_log.getWriteError()) bike_write_failed=true;
    else if (++bike_points_written % 20 == 0) bike_log.flush();
  }
}

static void bike_process_line(char *s) {
  if (!*s) return;
  if (s[0] == 'T') {
    const long long t = atoll(s + 1);
    if (t > 1735689600LL) {
      const timeval tv = {(time_t)t, 0};
      settimeofday(&tv, nullptr);
      rtc_set_epoch(t);
      LOG("bike: time synced by BLE\n");
    }
  } else if (s[0] == 'G') {
    double lat, lon; float spd, course, alt, acc;
    if (sscanf(s + 1, "%lf,%lf,%f,%f,%f,%f", &lat, &lon, &spd, &course, &alt, &acc) >= 4) {
      bike_apply_gps(lat, lon, spd, course, alt, acc);
    }
  } else if (s[0] == 'S') {
    bike_paused = s[1] == '0';
    if (!bike_paused) bike_recording = true;
    LOG("bike: %s\n", bike_paused ? "paused" : "running");
    bike_update_tx();
  } else if (s[0] == 'X') {
    bike_reset_ride();
  } else if (s[0] == 'Q') {
    bike_update_tx();
  }
}

static void bike_poll_ble() {
  for (;;) {
    char ch = 0;
    portENTER_CRITICAL(&bike_mux);
    if (bike_tail != bike_head) {
      ch = bike_ring[bike_tail];
      bike_tail = (bike_tail + 1) % sizeof(bike_ring);
    }
    portEXIT_CRITICAL(&bike_mux);
    if (!ch) break;
    if (ch == '\r' || ch == '\n') {
      bike_line[bike_line_n] = 0;
      if (bike_line_n) bike_process_line(bike_line);
      bike_line_n = 0;
    } else if (bike_line_n < sizeof(bike_line) - 1) {
      bike_line[bike_line_n++] = ch;
    }
  }
}

class BikeRxCallback : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *c) override {
    String v = c->getValue();
    net_ble_peer_old = true;
    for (size_t i = 0; i < v.length(); i++) {
      portENTER_CRITICAL(&bike_mux);
      const uint16_t nh = (bike_head + 1) % sizeof(bike_ring);
      if (nh != bike_tail) bike_ring[bike_head] = v[i], bike_head = nh;
      portEXIT_CRITICAL(&bike_mux);
    }
  }
};
class BikeHudRxCallback : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *c) override {
    String v = c->getValue();
    net_ble_peer_bikehud = true;
    bikehud_on_write((const uint8_t *)v.c_str(), (uint16_t)v.length());
  }
};
class BikeSrvCallback : public BLEServerCallbacks {
  void onConnect(BLEServer *) override {
    bike_connected = true;
    net_ble_peer_old = net_ble_peer_bikehud = false;
    bikehud_on_link(true);
    LOG("bike: phone connected\n");
  }
  void onDisconnect(BLEServer *) override {
    bike_connected = false;
    net_ble_peer_old = net_ble_peer_bikehud = false;
    bikehud_on_link(false);
    LOG("bike: phone disconnected\n");
    if (bike_srv && bike_ble_on) bike_srv->startAdvertising();
  }
};

static bool bikehud_hw_inited = false;

static void bike_bt_begin() {
  if (bike_ble_on && BLEDevice::getInitialized()) return;
  BLEDevice::init("PopkaWatch");
  BLEDevice::setMTU(247);
  bike_srv = BLEDevice::createServer();
  bike_srv->setCallbacks(new BikeSrvCallback());
  BLEService *svc = bike_srv->createService(BIKE_SVC);
  bike_rx = svc->createCharacteristic(BIKE_RX, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  bike_rx->setCallbacks(new BikeRxCallback());
  bike_tx = svc->createCharacteristic(BIKE_TX, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  bike_tx->addDescriptor(new BLE2902());
  svc->start();
  // BikeHud compatible GATT service (0xFFE0 / 0xFFE1 write / 0xFFE2 notify) for the official BikeHud Android app
  BLEService *bhsvc = bike_srv->createService("0000ffe0-0000-1000-8000-00805f9b34fb");
  BLECharacteristic *bhrx = bhsvc->createCharacteristic("0000ffe1-0000-1000-8000-00805f9b34fb",
                                                        BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  bhrx->setCallbacks(new BikeHudRxCallback());
  BLECharacteristic *bhtx = bhsvc->createCharacteristic("0000ffe2-0000-1000-8000-00805f9b34fb",
                                                        BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  bhtx->addDescriptor(new BLE2902());
  bhsvc->start();
  if (!bikehud_hw_inited) {
    bikehud_begin(bhtx);
    bikehud_draw_begin();
    bikehud_hw_inited = true;
  } else {
    bikehud_set_tx(bhtx);
  }
  BLEAdvertising *adv = BLEDevice::getAdvertising();
  adv->addServiceUUID("FFE0");
  adv->addServiceUUID(BIKE_SVC);
  adv->setScanResponse(true);
  adv->setMinPreferred(0x06);
  BLEDevice::startAdvertising();
  bike_ble_on = true;
  net_ble_on = true;
  LOG("bike: BLE GATT advertising (PopkaWatch + BikeHud FFE0), free internal %u KB\n",
      (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
}

static void bike_bt_stop() {
  bike_ble_on = false;
  bike_connected = false;
  net_ble_peer_old = net_ble_peer_bikehud = false;
  bikehud_set_tx(nullptr);
  if (BLEDevice::getInitialized()) {
    if (bike_srv) {
      auto peers = BLEDevice::getPeerDevices(false);
      for (auto &pr : peers) bike_srv->disconnect(pr.first);
    }
    BLEDevice::deinit(false);
  }
  bike_srv = nullptr;
  bike_rx = nullptr;
  bike_tx = nullptr;
  LOG("bike: BLE stopped, free internal %u KB largest %u KB\n",
      (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
      (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
}

// ---- connectivity manager: Bluetooth (PopkaWatch + BikeHud services) on/off switch ----
static void net_set_ble(bool on) {
  if (on == net_ble_on && on == bike_ble_on) return;
  if (on) {
    if (!bike_ble_on) bike_bt_begin();
    net_ble_on = true;
  } else {
    net_ble_on = false;
    bike_bt_stop();
  }
  LOG("net: ble %s\n", on ? "on" : "off");
  bike_redraw();
}

static void bike_sd_begin() {
  bool ok = false;
  // Try 4-bit, then 1-bit, and conservatively lower clocks if high-speed signalling fails.
  const int freqs[] = {20000, 4000, 400};
  for (int i = 0; i < 3 && !ok; i++) {
    const bool one = i > 0;
    if (i) SD_MMC.end();
    if (one) SD_MMC.setPins(BIKE_SD_CLK, BIKE_SD_CMD, BIKE_SD_D0);
    else SD_MMC.setPins(BIKE_SD_CLK, BIKE_SD_CMD, BIKE_SD_D0, BIKE_SD_D1, BIKE_SD_D2, BIKE_SD_D3);
    ok = SD_MMC.begin("/sdcard", one, false, freqs[i]);
    LOG("bike: SD try %s %d kHz: %s\n", one ? "1-bit" : "4-bit", freqs[i], ok ? "ok" : "failed");
  }
  if (!ok) SD_MMC.end();
  bike_sd_ok = ok;
  if (!ok) return;
  const uint8_t type = SD_MMC.cardType();
  const uint64_t mb = SD_MMC.cardSize() / (1024ULL * 1024ULL);
  LOG("bike: SD mounted type=%u size=%llu MB total=%llu MB used=%llu MB\n", (unsigned)type,
      (unsigned long long)mb, (unsigned long long)(SD_MMC.totalBytes() / (1024ULL * 1024ULL)),
      (unsigned long long)(SD_MMC.usedBytes() / (1024ULL * 1024ULL)));
  SD_MMC.mkdir("/bike"); SD_MMC.mkdir("/bike/rides"); SD_MMC.mkdir("/bike/routes"); SD_MMC.mkdir("/bike/tiles");
  File t = SD_MMC.open("/bike/sdtest.txt", FILE_WRITE);
  if (t) { t.println("PopkaWatch 1.85B SD OK"); t.close(); }
  File r = SD_MMC.open("/bike/sdtest.txt", FILE_READ);
  if (r) {
    String line = r.readString();
    r.close();
    LOG("bike: SD readback '%s'\n", line.c_str());
  }
  bike_recording = false;
}

static void bike_begin() {
  bike_btn_prev = gpio_get_level((gpio_num_t)BIKE_BTN_BOOT) == 0;
  rtc_begin();
  rtc_restore_system_time();
  bike_sd_begin();
  bike_tile_cache = (uint16_t *)heap_caps_malloc(BIKE_GRID * BIKE_GRID * BIKE_TILE * BIKE_TILE * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  bike_pts = (BikePt *)heap_caps_malloc(BIKE_MAX_PTS * sizeof(BikePt), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  memset(bike_tile_x, 0xFF, sizeof(bike_tile_x)); memset(bike_tile_y, 0xFF, sizeof(bike_tile_y));
  LOG("map: buffers tiles=%d route=%d\n", bike_tile_cache != nullptr, bike_pts != nullptr);
  // Navigation waits for phone vectors. SD is reserved for ride records.
  bike_update_tx();
  bike_bt_begin();
  halo_command("bike", [](const char *a) {
    if (!strcmp(a, "on")) { bike_active = true; bike_redraw(); }
    else if (!strcmp(a, "off")) { bike_active = false; bike_redraw(); }
    else if (!strcmp(a, "reset")) bike_reset_ride();
    else if (!strcmp(a, "pause")) { bike_paused = !bike_paused; LOG("bike: %s\n", bike_paused ? "paused" : "running"); }
    else if (!strcmp(a, "page")) bike_page = (bike_page + 1) % 5;
    else if (!strcmp(a, "map")) { bike_page = 2; bike_active = true; bike_map_load_route(); bike_map_load_tiles(true); bike_redraw(); }
    else if (!strncmp(a, "gps ", 4)) {
      double lat, lon; float spd, course, alt, acc;
      if (sscanf(a + 4, "%lf,%lf,%f,%f,%f,%f", &lat, &lon, &spd, &course, &alt, &acc) >= 4) bike_apply_gps(lat, lon, spd, course, alt, acc);
    }
    else if (!strcmp(a, "sim")) {
      if (bike_route_ok) {
        static int sim_i = 0; sim_i = (sim_i + 1) % (bike_pt_n - 1);
        const BikePt &p = bike_pts[sim_i], &q = bike_pts[sim_i + 1];
        float brg = atan2f((float)((q.lon - p.lon) * cos(p.lat * 0.0174532925)), q.lat - p.lat) * 57.29578f; bike_apply_gps(p.lat, p.lon, 18.0f, brg, p.ele, 5.0f);
        bike_map_load_tiles(false);
      }
    }
    else if (!strcmp(a, "status")) {
      LOG("bike: active %d page %d ble %d conn %d gps %d sd %d dist %.1f spd %.1f\n", bike_active, bike_page,
          bike_ble_on, bike_connected, bike_have_fix, bike_sd_ok, bike_dist_m, (double)bike_speed);
      bike_update_tx(); LOG("bike: %s\n", bike_summary);
    } else LOG("bike: on|off|reset|pause|page|status\n");
  });
  halo_command("net", [](const char *a) {
    if (!strcmp(a, "ble on")) net_set_ble(true);
    else if (!strcmp(a, "ble off")) net_set_ble(false);
    else if (!strcmp(a, "status")) {
      LOG("net: ble %d bikehudPeer %d oldPeer %d conn %d bikehudLink %d\n", (int)net_ble_on,
          (int)net_ble_peer_bikehud, (int)net_ble_peer_old, (int)bike_connected, (int)bikehud_connected());
    } else LOG("net: ble on|off|status\n");
  });
  halo_command("rtc", [](const char *) {
    int64_t t = 0;
    const bool ok = rtc_get_epoch(&t);
    LOG("rtc: ready %d valid %d epoch %lld\n", rtc_ready, ok, (long long)t);
  });
  halo_command("sd", [](const char *arg) {
    // Bounded snapshot reads, fixed path only. Commands run on the main loop.
    if(arg && !strncmp(arg,"power ",6)){
      char *end=nullptr;
      unsigned long offset=strtoul(arg+6,&end,10);
      if(end==arg+6||*end||!bike_sd_ok){Serial.println("PWR2 ERR SD");return;}
      File file=SD_MMC.open("/bike/power_v2.csv",FILE_READ);
      if(!file){Serial.println("PWR2 ERR FILE");return;}
      uint32_t bytes=file.size();
      if(offset>bytes||!file.seek(offset)){file.close();Serial.println("PWR2 ERR SEEK");return;}
      uint8_t data[192];
      size_t count=bytes-offset;
      if(count>sizeof(data))count=sizeof(data);
      size_t got=count?file.read(data,count):0;
      file.close();
      if(got!=count){Serial.println("PWR2 ERR READ");return;}
      static const char hex[]="0123456789abcdef";
      char packet[450];
      int n=snprintf(packet,sizeof packet,"\nPWR2 %lu %lu ",offset,(unsigned long)bytes);
      uint32_t sum=2166136261u;
      for(size_t i=0;i<count;i++){
        sum=(sum^data[i])*16777619u;
        packet[n++]=hex[data[i]>>4];packet[n++]=hex[data[i]&15];
      }
      snprintf(packet+n,sizeof(packet)-n," %08lx\n",(unsigned long)sum);
      Serial.print(packet);
      return;
    }
    LOG("sd: mounted %d total %llu MB used %llu MB type %d\n", bike_sd_ok,
        (unsigned long long)(bike_sd_ok ? SD_MMC.totalBytes() / 1048576ULL : 0),
        (unsigned long long)(bike_sd_ok ? SD_MMC.usedBytes() / 1048576ULL : 0), bike_sd_ok ? (int)SD_MMC.cardType() : -1);
  });
  halo_command("bh", [](const char *a) {
    if (!strncmp(a, "rx ", 3)) {
      const char *h = a + 3;
      static uint8_t buf[92];  // console line is 191 chars: "bh rx " + 92 bytes hex fits exactly
      size_t n = 0;
      while (h[0] && h[1] && n < sizeof(buf)) {
        auto hv = [](char c) -> int {
          return (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
        };
        int hi = hv(h[0]), lo = hv(h[1]);
        if (hi < 0 || lo < 0) break;
        buf[n++] = (uint8_t)((hi << 4) | lo);
        h += 2;
      }
      if (n) bikehud_on_write(buf, (uint16_t)n);
    } else if (!strcmp(a, "status")) {
      const BhGeom *g = bh_live;
      LOG("bh: conn %d fresh %d spd %.1f brg %.1f turn %lu rem %lu man %u lim %u flags %u grade %d asc %d desc %d frames %lu ver %lu busy %d\n",
          (int)bh.connected, (int)bikehud_nav_fresh(), (double)bh.speed_kmh, (double)bh.bearing_deg,
          (unsigned long)bh.dist_turn_m, (unsigned long)bh.remain_m, (unsigned)bh.maneuver, (unsigned)bh.speed_limit,
          (unsigned)bh.flags, (int)bh.grade_pct, (int)bh.ascent_m, (int)bh.descent_m, (unsigned long)bh.frames,
          (unsigned long)bh.version, (int)bh.busy);
      LOG("bh: map %d rx %d%% roads %d pts %d pois %d labels %d terr %d renders %lu renderMs %lu sceneValid %d\n",
          (int)bikehud_has_map(), bikehud_map_rx_pct(), g ? g->nroad : 0, g ? g->npt : 0, g ? g->npoi : 0,
          g ? g->nlabel : 0, g ? (int)g->terrain_valid : 0, (unsigned long)bh_scene_renders,
          (unsigned long)bh_scene_render_ms, (int)bh_scene_valid);
    } else if (!strcmp(a, "settings")) {
      LOG("bh: set bright %d theme %d orient %d autozoom %d ring %d clean %d walked %d lead %d zoom %d names %d view %d voice %d\n",
          bh_set[1], bh_set[2], bh_set[3], bh_set[4], bh_set[5], bh_set[6], bh_set[7], bh_set[8], bh_set[9], bh_set[10],
          bh_set[11], bh_set[12]);
    } else if (!strncmp(a, "shot", 4)) {
      if (!bh_scene) { LOG("bh: no scene\n"); return; }
      const char *hexd = "0123456789abcdef";
      const int step = 2, sw = BH_S / step;
      const uint8_t *raw = (const uint8_t *)bh_scene;
      LOG("SHOT BEGIN %d %d\n", sw, sw);
      char line[256];
      for (int y = 0; y < sw; y++) {
        for (int x0 = 0; x0 < sw; x0 += 56) {
          int xe = x0 + 56;
          if (xe > sw) xe = sw;
          int p = snprintf(line, sizeof(line), "S %d %d ", y, x0);
          for (int x = x0; x < xe; x++) {
            int idx = ((y * step) * BH_S + (x * step)) * 2;
            uint8_t b0 = raw[idx], b1 = raw[idx + 1];
            line[p++] = hexd[b0 >> 4]; line[p++] = hexd[b0 & 15];
            line[p++] = hexd[b1 >> 4]; line[p++] = hexd[b1 & 15];
          }
          line[p++] = '\n'; line[p] = 0;
          while (Serial.availableForWrite() < p) delay(1);
          Serial.write((const uint8_t *)line, (size_t)p);
        }
      }
      while (Serial.availableForWrite() < 9) delay(1);
      Serial.print("SHOT END\n");
    } else LOG("bh: rx <hex>|status|settings|shot\n");
  });
}

static void bike_phone_apply();
static bool bike_start_on_map() {
  return bikehud_nav_fresh() && !bh_at_goal();
}

#include "voice224.h"
static void bike_loop() {
  bike_poll_ble();
  static uint32_t seen_session;
  if (seen_session != bh_session) {
    seen_session = bh_session;
    if(!bike_recording || !trackBound)bike_phone_have_prev = bike_phone_alt_valid = false;
    bike_slow_since = bike_turn_clear_ms = 0;
    bike_turn_seen = false;
    bike_return_page = -1;
    bike_have_fix = false;
    bike_speed = 0;
    if (bh.connected) bh_scene_valid = false;
  }
  rejectDemo=bike_recording;
  bikehud_update();
  if (bike_recording) bike_phone_apply();
  voiceTick();
}

// The physical POW key is hardwired. BOOT toggles only the panel backlight.
// Sample on the frame task so page changes and display requests are serialized.
static bool bike_display_blank;
static int bike_key_action(uint32_t duration, bool blank) {
  if (duration < 35) return 0;
  return duration >= 2000 ? 2 : 1;
}
static void rideLongKey();
static uint32_t lastInteraction;
#include "auto_ride.h"
static void rootRide(int page);
static bool rideMenuAutoBlocked();
static void bike_auto_navigation(){
  static AutoRideGate gate;
  const bool route=(bh.flags&BH_FLAG_ROUTE)!=0;
  const bool sim=(bh.flags&BH_FLAG_SIM)!=0;
  const bool valid=phoneExt && !bh_at_goal() && bh.remain_m>0 &&
    isfinite(bh.lat) && isfinite(bh.lng) && fabs(bh.lat)<=90 && fabs(bh.lng)<=180 &&
    (bh.lat!=0 || bh.lng!=0);
  if(!gate.consume(bikehud_nav_fresh(),sim,route,valid,navRideId))return;
  if(!bike_recording)bike_reset_ride();
  if(bike_paused || rideMenuAutoBlocked())return;
  rootRide(2);
  lastInteraction=millis();bike_display_blank=false;
  pw_wake(0);halo_touch_on(!pw_locked);bike_redraw();
}
static void sync227();
static bool bike_display_tick() {
  bike_auto_navigation();sync227();
  if(!lastInteraction || halo_finger.pressed || bike_btn_prev || (bike_recording && opt.always))lastInteraction=millis();
  if(!bike_display_blank && opt.timeout && millis()-lastInteraction>=15000u*opt.timeout){bike_display_blank=true;halo_touch_on(false);halo_display_on(false);}
  const uint32_t now = millis();
  const bool low = gpio_get_level((gpio_num_t)BIKE_BTN_BOOT) == 0;
  if (low && !bike_btn_prev) { bike_press_ms = now; bike_key_armed = true; }
  const bool released = !low && bike_btn_prev && bike_key_armed;
  bike_btn_prev = low;
  if (released) {
    bike_key_armed = false;
    const int action = bike_key_action(now-bike_press_ms,bike_display_blank);
    if (action==1) {
      bike_display_blank = !bike_display_blank;
      if (bike_display_blank) {
        halo_touch_on(false);
        halo_display_on(false);
      } else {
        pw_wake(0);
        halo_touch_on(!pw_locked);
        bike_redraw();
      }
    } else if (action==2 && !pw_locked) {
      bike_display_blank=false;pw_wake(0);halo_touch_on(true);rideLongKey();
      halo_wake();
      bike_redraw();
    }
  }
  return bike_display_blank;
}

static bool bike_is_active() { return bike_active; }

// Phone GPS from the BikeHud navigation status (0x01): speed, heading, distance/moving time, max speed,
// optional terrain altitude from record 23. Keeps the same ride statistics as the old text protocol.
static double bike_phone_prev_lat, bike_phone_prev_lon;
static uint32_t bike_phone_prev_ms;
static float bike_phone_last_alt;

static void acceptRideFix(uint32_t now,double lat,double lng,float speed,float heightM,float accuracy,float heading){
  if(!isfinite(lat)||!isfinite(lng)||fabs(lat)>90||fabs(lng)>180)return;
  if(!isfinite(speed)||speed<0||speed>300){
    bike_phone_have_prev=bike_phone_alt_valid=false;ride_gap=true;return;
  }
  if (now-bike_phone_prev_ms >= 3000u) bike_phone_have_prev = bike_phone_alt_valid = false;
  if (!bike_recording) return;
  bike_ever_fix = true;
  if (!rideMenuAutoBlocked() && bike_auto_paused && opt.resume && speed >= 5.0f) {
    bike_auto_paused = bike_paused = false;
    bike_phone_have_prev = false;
    bike_slow_since = 0;
  }
  if (ride_auto_pause && !rideMenuAutoBlocked() && !bike_paused && speed < 3.0f) {
    if (!bike_slow_since) bike_slow_since = now;
    if (now-bike_slow_since >= 5000u) bike_auto_paused = bike_paused = true;
  } else bike_slow_since=0;
  if (!bike_phone_have_prev || bike_paused) ride_gap=true;
  if (bike_phone_have_prev && bike_recording && !bike_paused) {
    const uint32_t mdt = now - bike_phone_prev_ms;
    if (mdt > 0 && mdt < 3000) {
      const float d = bike_haversine(bike_phone_prev_lat, bike_phone_prev_lon, lat, lng);
      if (d <= 12.0f + mdt * 0.035f) {
        if (speed>0.5f && d > 0.2f) {
          if (ride_gap) ride_add(bike_phone_prev_lat,bike_phone_prev_lon,speed,heightM);
          ride_add(lat,lng,speed,heightM);
          bike_dist_m += d;
        }
        bike_elapsed_ms += mdt;
        if (speed > 0.5f) bike_moving_ms += mdt;
        if (speed > bike_max_speed) bike_max_speed = speed;
      } else ride_gap=true;
    }
  }
  float alt = 0;
  if (isfinite(heightM) && (alt=heightM,true)) {
    if (bike_phone_alt_valid && !bike_paused && bike_recording) {
      const float da = alt - bike_phone_last_alt;
      if (da > 0.6f) bike_ascent += da;
      else if (da < -0.6f) bike_descent -= da;
    }
    if (!bike_paused && (bike_profile_n==0 || bike_dist_m-bike_profile_dist>=25)) {
      bike_profile[bike_profile_next]=alt;
      bike_profile_next=(bike_profile_next+1)%64;
      if (bike_profile_n<64) bike_profile_n++;
      bike_profile_dist=bike_dist_m;
    }
    bike_phone_last_alt = alt;
    bike_phone_alt_valid = true;
    bike_alt = alt;
  } else bike_phone_alt_valid=false;
  bike_lat = lat; bike_lon = lng; bike_speed = speed; bike_course = heading; bike_acc = accuracy;
  bike_last_fix_ms = millis(); bike_have_fix = true;
  bike_phone_prev_lat = lat; bike_phone_prev_lon = lng; bike_phone_prev_ms = now; bike_phone_have_prev = true;
  if (bike_sd_ok && bike_log && bike_recording && !bike_paused) {
    char row[160],height[24]={},course[24]={},acc[24]={};
    if(isfinite(heightM))snprintf(height,sizeof height,"%.1f",heightM);
    if(isfinite(heading))snprintf(course,sizeof course,"%.1f",heading);
    if(isfinite(accuracy))snprintf(acc,sizeof acc,"%.1f",accuracy);
    snprintf(row,sizeof row,"%lu,%.7f,%.7f,%s,%.1f,%s,%s",(unsigned long)now,lat,lng,height,speed,course,acc);
    if (bike_log.println(row) < strlen(row) || bike_log.getWriteError()) bike_write_failed=true;
    else if (++bike_points_written % 20 == 0 && opt.flush) bike_log.flush();
  }
}


static float packetFloat(const uint8_t *p){float v;memcpy(&v,p,4);return v;}
static void bike_phone_apply(){
  uint32_t ms=millis();
  if(trackSession!=bh_session){
    trackSession=bh_session;trackAttempts=0;trackRequestAt=0;
    if(trackBound && opt.repair)trackPending=true;
    else{bike_phone_have_prev=bike_phone_alt_valid=false;ride_gap=true;}
  }
  uint8_t pkt[235];
  portENTER_CRITICAL(&bh_publish_mux);
  int len=journalBytes;
  if(len)memcpy(pkt,journalInbox,len);
  journalBytes=0;
  portEXIT_CRITICAL(&bh_publish_mux);
  if(len && bh_rd32(pkt+1)==trackToken){
    if(pkt[10]==3){trackBound=true;trackAttempts=0;trackRequestAt=0;}
    else if(trackPending && bh_rd32(pkt+5)==trackCursor){
      if(pkt[10]==2){
        trackPending=false;trackFailed=true;trackBound=false;trackAttempts=0;
        bike_phone_have_prev=false;ride_gap=true;
      }else if(pkt[10]<=1){
        for(int i=0;i<pkt[9];i++){
          const uint8_t *p=pkt+11+i*32;
          uint32_t stamp=bh_rd32(p);
          if((int32_t)(stamp-trackCursor)<=0)continue;
          acceptRideFix(stamp,(int32_t)bh_rd32(p+4)/1e7,(int32_t)bh_rd32(p+8)/1e7,
            packetFloat(p+12),packetFloat(p+16),packetFloat(p+20),packetFloat(p+24));
          trackCursor=stamp;recovered++;
        }
        trackPending=pkt[10]==1 && pkt[9]>0;trackFailed=false;trackAttempts=0;trackRequestAt=0;
        if(!trackPending && bike_log)bike_log.flush();
      }
    }
  }
  if(!bh.connected){bike_have_fix=false;return;}
  if(phoneExt && (!trackBound || trackPending) && (!trackRequestAt || ms-trackRequestAt>1500)){
    if(trackAttempts<5){
      trackSend(trackBound?0x91:0x90);trackRequestAt=ms;trackAttempts++;
    }else if(trackPending){trackFailed=true;trackPending=false;ride_gap=true;bike_phone_have_prev=false;}
  }
  if(trackPending || !bikehud_nav_fresh() || (bh.flags&BH_FLAG_SIM)){bike_have_fix=false;return;}
  if(bike_last_nav_seq==bh.nav_seq)return;
  bike_last_nav_seq=bh.nav_seq;
  uint32_t stamp=phoneExt?gpsFix:bh.last_nav_ms;
  if(phoneExt && ((int32_t)(stamp-trackCursor)<0 || (stamp==trackCursor && bike_phone_have_prev)))return;
  trackCursor=stamp;
  acceptRideFix(stamp,bh.lat,bh.lng,gpsSpeed?bh.speed_kmh:NAN,gpsAlt,gpsAccuracy,gpsHeading?bh.bearing_deg:NAN);
}
// Main deck: clock, navigation and ride statistics. Menus retain their parent.
#include "Mascot.h"
enum Screen {ROOT,CONTROL,LIGHT,LINK,PREF,HISTORY,QUICK,SYSTEM,MAPOPT,ENDRIDE,SUMMARY,STATS,RESETUI,VOICE224,HOLDMENU,ENERGY};
static int sub,depth;
#include "Endurance.h"
struct Parent {int screen,tab;};
static Parent parents[8];
static uint32_t motionStart;
static void pushRide(int page){
 if(depth>=8)return;
 parents[depth++]={rideMenu,sub};rideMenu=page;sub=0;bike_active=true;
}
static bool rideMenuAutoBlocked(){return rideMenu==ENDRIDE || rideMenu==RESETUI;}
static void rootRide(int page){
 bike_page=page;bike_active=page>=0;depth=rideMenu=reviewMode=sub=0;bike_panel=BIKE_CONTROLS;
}
static void backRide(){
 if(reviewMode){reviewInput(1,false,0);if(reviewMode || rideMenu!=HISTORY)return;}
 if(!depth){rootRide(-1);return;}
 Parent p=parents[--depth];rideMenu=p.screen;sub=p.tab;
 if(!rideMenu && bike_page<0)rootRide(-1);
}
static uint32_t rideNonce,rideRev,rideRetry;
static uint8_t rideCmd;
static void rideSend(uint8_t op){
 rideNonce=esp_random()|1;rideCmd=op;rideRetry=0;
}
static void pause227(bool b){
 bike_paused=b;bike_auto_paused=false;bike_slow_since=0;bike_phone_have_prev=bike_phone_alt_valid=false;ride_gap=true;
}
static void ask227(){
 if(rideMenu!=ENDRIDE)pushRide(ENDRIDE);
 rideSend(3);
}
static void rideLongKey(){
 if(rideMenu==HOLDMENU)backRide();
 if(!bike_active)rootRide(-1);
 if(reviewMode)return;
 if(rideMenu!=ENDRIDE && bike_recording)ask227();
 else if(!bike_recording && rideMenu!=CONTROL)pushRide(CONTROL);
}
static int bike_swipe(float dx,float dy) {
 int threshold=60-12*opt.sensitivity;
 if(fabsf(dx)>=threshold && fabsf(dx)>1.3f*fabsf(dy))return dx<0?-1:1;
 if(fabsf(dy)>=threshold && fabsf(dy)>1.3f*fabsf(dx))return dy<0?-2:2;
 return 0;
}
static int nextDeck(int page,int dir,bool reverse) {
 if(reverse)dir=-dir;
 if(page<0)return dir<0?2:0;
 if(page==2)return dir<0?0:-1;
 return dir<0?-1:2;
}
static bool bike_home_input(bool awake) {
 static bool tracking;
 const HaloFinger &f=halo_finger;
 if(!awake || !halo_nav_on_face()){tracking=false;return false;}
 if(f.pressed)tracking=false;
 if((f.pressed || f.drag_start)&&!f.owner)tracking=halo_finger_claim(&bike_touch_owner);
 if(!f.released)return false;
 bool claimed=tracking && f.owner==&bike_touch_owner;tracking=false;
 int dir=bike_swipe(f.x-f.x0,f.y-f.y0);
 if(!claimed || halo_ms()-f.t0>950 || !bike_home_shortcut(dir))return false;
 rootRide(nextDeck(-1,dir,opt.reverse));
 if(dir==2){rootRide(-1);pushRide(QUICK);}
 motionStart=millis();halo_wake();bike_redraw();return true;
}
static int tabCount(){
 if(rideMenu==MAPOPT)return 4;
 if(rideMenu==SYSTEM)return 4;
 if(rideMenu==VOICE224)return 3;
 if(rideMenu==ENERGY || rideMenu==PREF)return 2;
 if(rideMenu==STATS)return 2+(ride_count>=2)+(ride_count>=2 && isfinite(rideHigh));
 return 1;
}
static void saveUI(){
 if(bh_prefs_open){bh_prefs.putBytes("ui219",&opt,sizeof(opt));bh_prefs.putBool("autoPause",ride_auto_pause);}
}
static void changeOption(int i){
 if(rideMenu==MAPOPT){
  int keys[]={BH_SET_THEME,BH_SET_ORIENT,BH_SET_AUTOZOOM,BH_SET_ZOOM,0,BH_SET_NAMES,BH_SET_CLEAN,BH_SET_WALKED,0,0};
  if(i>=10)return;
  if(i==4)opt.buildings^=1;
  else if(i==8)opt.color^=1;
  else if(i==9)opt.junction^=1;
  else{
   int k=keys[i],v=bh_set_get(k);
   if(i==3)bh_settings_set(BH_SET_AUTOZOOM,0);
   bh_settings_set(k,i==0?(v+1)%3:i==3?(v>=192?24:v<48?48:v<64?64:v<96?96:v<128?128:192):!v);
  }
 }else if(rideMenu==PREF){
  if(i==0){ride_auto_pause=!ride_auto_pause;if(!ride_auto_pause && bike_auto_paused)bike_auto_paused=bike_paused=false;}
  if(i==1)opt.resume^=1;
  if(i==2)opt.always^=1;
  if(i==3)opt.flush^=1;
  if(i==4)opt.repair^=1;
 }else if(rideMenu==SYSTEM){
  if(i==10)pushRide(ENERGY);
  if(i==9)setMascot(!mascot.enabled);
  if(i==0)opt.reverse^=1;
  if(i==1)opt.sensitivity=(opt.sensitivity+1)%3;
  if(i==2)opt.animation^=1;
  if(i==3)opt.timeout=(opt.timeout+1)%5;
  if(i==5)pushRide(RESETUI);
  if(i==6)pushRide(VOICE224);
  if(i==7)pushRide(MAPOPT);
  if(i==8){pushRide(HISTORY);if(!bike_recording)listReview(0);}
 }else if(rideMenu==VOICE224){
  if(i==0)vc.enabled^=1;
  if(i==1)vc.volume=vc.volume%9+1;
  if(i==2)vc.level=vc.level%3+1;
  if(i==3)vc.nav^=1;
  if(i==4)vc.ride^=1;
  if(i==5)vc.link^=1;
  if(i==6)vc.km=vc.km==1?5:vc.km==5?10:vc.km==10?20:1;
  if(i==7)voiceSay(0);
  if(bh_prefs_open)bh_prefs.putBytes("voice224",&vc,sizeof vc);
 }
 saveUI();
}
static void endRide(){
 if(trackPending && bh.connected)return;
 if(bh.connected && trackBound)trackSend(0x92);
 bike_recording=false;bike_saved=false;
 if(bike_log){
  bike_log.flush();bike_saved=bike_points_written && !bike_write_failed && !bike_log.getWriteError();bike_log.close();
 }
 finishReview();rootRide(-1);pushRide(SUMMARY);bike_panel=BIKE_RESULT;
}
static void sync227(){
 static bool wasPaused;
 uint8_t msg[10];
 portENTER_CRITICAL(&bh_publish_mux);memcpy(msg,rideInbox,10);rideInbox[0]=0;portEXIT_CRITICAL(&bh_publish_mux);
 if(msg[0] && bh_rd32(msg+6)==rideNonce)rideCmd=0;
 if(msg[0] && !rideCmd && bh_rd32(msg+2)!=rideRev){
  int op=msg[1];
  if(op==5 && trackPending && bh.connected)return;
  rideRev=bh_rd32(msg+2);
  if(op==5){if(bike_recording){endRide();bike_display_blank=false;pw_wake(0);halo_touch_on(!pw_locked);lastInteraction=millis();}}
  else if(op && !(bh.flags&BH_FLAG_SIM)){
   bool start=!bike_recording;
   if(start){bike_reset_ride();rootRide(op==8?2:0);}
   if(op==3){
    if(rideMenu!=ENDRIDE){rootRide(bike_active?bike_page:0);pushRide(ENDRIDE);}
   }else{
    if(rideMenu==ENDRIDE)backRide();
    if(op==2 || op==7){pause227(true);bike_auto_paused=op==7;if(op==2)rootRide(0);}
    else if(op==4){pause227(false);rootRide(2);}
    else if(op==6 || op==1 || op==8)pause227(false);
   }
   if(start || op==3 || op==2){bike_display_blank=false;pw_wake(0);halo_touch_on(!pw_locked);lastInteraction=millis();}
  }
 }
 if(bike_recording && bike_paused!=wasPaused && !rideCmd && rideMenu!=ENDRIDE && !(msg[0] && (msg[1]==2||msg[1]==7||msg[1]==6))){
   rideSend(bike_paused?(bike_auto_paused?7:2):6);
 }
 wasPaused=bike_recording && bike_paused;
 if(rideCmd && bh.connected && (!rideRetry || millis()-rideRetry>650)){
  uint8_t out[10]={0x97,rideCmd};memcpy(out+2,&rideNonce,4);memcpy(out+6,&rideRev,4);bh_notify(out,10);rideRetry=millis();
 }
}
static int quickSlot(int x,int y) {
 int col=x>=233?1:0;
 int row=y>=233?1:0;
 if(abs(x-155-col*156)>72 || abs(y-160-row*146)>65)return -1;
 return row*2+col;
}
static void tapRide(int x,int y){
 if(reviewMode){reviewInput(0,true,y);if(!reviewMode && rideMenu==HISTORY)backRide();return;}
 if(bike_recording && bike_paused && (rideMenu==STATS || (rideMenu==ROOT && bike_page==0))){
  if(abs(x-233)<143 && abs(y-260)<=31){pause227(false);rideSend(6);}
  else if(abs(x-233)<134 && abs(y-342)<=31)ask227();
  return;
 }
 if(rideMenu==ROOT){
  if(bike_page==2){if(y<136)pushRide(CONTROL);}
  else if(bike_page==3 || bike_page==4){
   if(abs(x-233)>155 || abs(y-233)>124)return;
   pushRide(bike_page==3?MAPOPT:HISTORY);
   if(rideMenu==HISTORY && !bike_recording)listReview(0);
  }
  else if(!bike_recording){
    if(scene==Kiki::Ride){
     if(abs(x-233)<=99 && abs(y-381)<=30 && bh.connected && bikehud_nav_fresh() && !(bh.flags&BH_FLAG_SIM)){
      bike_reset_ride();rideSend(1);rootRide(0);halo_wake();
     }
     return;
    }
    if(y>=338 && y<=402 && abs(x-233)<85)pushRide(PREF);
    else if(abs(y-294)<=32 && abs(x-233)<=153 && bikehud_nav_fresh() && !(bh.flags&BH_FLAG_SIM)){
     bike_reset_ride();rideSend(1);rootRide(0);halo_wake();
    }else pushRide(CONTROL);
   }
  else pushRide(STATS);
  return;
 }
 if(rideMenu==QUICK){
  int slot=quickSlot(x,y);
  const int pages[]={LIGHT,LINK,CONTROL,SYSTEM};
  if(slot>=0)pushRide(pages[slot]);
  return;
 }
 if(rideMenu==LIGHT && abs(y-226)<53 && abs(x-233)>48){rideBrightness(rideLight+(x>233?1:-1));return;}
 if(rideMenu==SUMMARY){
  if(y>=324 && y<=390 && review.count>=2){reviewMode=2;playStart=millis();}
  else if(y>390)backRide();return;
 }
 if(rideMenu==ENDRIDE || rideMenu==RESETUI){
  if(abs(x-233)>136)return;
  if(abs(y-348)<33){if(rideMenu==ENDRIDE){rideSend(4);pause227(false);rootRide(2);}else backRide();}
  else if(abs(y-265)<33){
   if(rideMenu==ENDRIDE){if(!trackPending || !bh.connected){rideSend(5);endRide();}}
   else{setMascot(true);vc=VoiceConfig{};if(bh_prefs_open)bh_prefs.remove("voice224");opt=RideOptions{};ride_auto_pause=true;rideBrightness(7);for(int k=2;k<=10;k++)bh_settings_set(k,bh_set_default[k]);saveUI();backRide();}
  }
  return;
 }
 if(y>=389 && abs(x-233)<88){backRide();return;}
 int row=(y-102)/92;
 if(row>2||abs(y-142-row*92)>39||abs(x-233)>150)return;
 if(rideMenu==CONTROL){
  if(row==2)pushRide(PREF);
  else if(bike_recording){
   if(row==1)ask227();
   else if(!trackPending && bh.connected){pause227(!bike_paused);rideSend(bike_paused?2:6);rootRide(0);}
  }else if(bikehud_nav_fresh() && !(bh.flags&BH_FLAG_SIM) && (!row || ((bh.flags&BH_FLAG_ROUTE)&&!bh_at_goal()))){
   bike_reset_ride();rideSend(row?8:1);rootRide(row?2:0);halo_wake();
  }
 }else changeOption(sub*3+row);
}

struct CenterHold {
 bool armed=false,consume=false;
 int progress=0,page=0,menu=0,tab=0;
 uint32_t start=0;
 bool tick(const HaloFinger &f,uint32_t now){
  int prior=progress;
  progress=0;
  if(f.pressed){
   consume=false;
   float x=f.x0-233,y=f.y0-233;
   armed=!reviewMode && ((rideMenu==ROOT && (bike_page==0||bike_page==2)) || rideMenu==STATS)
          && x*x+y*y<=85*85;
   page=bike_page;menu=rideMenu;tab=sub;start=f.t0;
  }
  float dx=f.x-f.x0,dy=f.y-f.y0;
  if(!f.down || start!=f.t0 || reviewMode || page!=bike_page || menu!=rideMenu ||
     tab!=sub || dx*dx+dy*dy>18*18)armed=false;
  if(armed){
   uint32_t elapsed=now-start;
   if(elapsed>=800){
    armed=false;consume=true;
    lastInteraction=millis();halo_wake();pushRide(HOLDMENU);bike_redraw();
   }else if(elapsed>=150)progress=int(elapsed/20);
  }
  if(prior!=progress)bike_redraw();
  bool eaten=consume;
  if(!f.down)consume=false;
  return eaten;
 }
};
static CenterHold centerHold;
static bool holdCanStart(){
 return bh.connected && bikehud_nav_fresh() && !(bh.flags&BH_FLAG_SIM);
}
static void tapHoldMenu(int x,int y){
 if(abs(x-233)>134)return;
 if(abs(y-337)<=30){backRide();return;}
 if(!bike_recording){
  if(abs(y-246)<=30 && holdCanStart()){
   int page=bike_page;
   bike_reset_ride();rideSend(page==2&&(bh.flags&BH_FLAG_ROUTE)&&!bh_at_goal()?8:1);
   rootRide(page);halo_wake();
  }
 }else if(abs(y-167)<=30 && !(trackPending&&bh.connected)){
  backRide();pause227(!bike_paused);rideSend(bike_paused?2:6);
 }else if(abs(y-252)<=30){
  backRide();ask227();
 }
}
static void bike_update(float dt){
 static uint32_t draw;
 if(!rideMenu && bike_page==2){
  bool previouslySD=sdVisible;
  sdMapTick(bike_sd_ok);
  if(previouslySD && !sdVisible && bikehud_nav_fresh())bh_scene_valid=false;
  if(bikehud_nav_fresh() && selectedMap())bikehud_scene_tick();
 }
 const bool moving=opt.animation && millis()-motionStart<200;
 const bool staticMenu=rideMenu==SYSTEM||rideMenu==PREF||rideMenu==MAPOPT||rideMenu==ENERGY||rideMenu==QUICK;
 const uint32_t interval=moving?32u:staticMenu?1000u:250u;
 if(!bike_display_blank&&pw_mode!=PW_DARK&&millis()-draw>=interval){
  draw=millis();
  if(moving||rideMenu!=ENERGY)bike_redraw();
 }
 if(!halo_finger_claim(&bike_touch_owner)){centerHold=CenterHold{};return;}
 if(centerHold.tick(halo_finger,halo_ms()))return;
 const HaloFinger &f=halo_finger;
 float dx=f.x-f.x0,dy=f.y-f.y0;
 int dir=f.released && halo_ms()-f.t0<=950?bike_swipe(dx,dy):0;
 bool tap=f.tap && fabsf(dx)<=18 && fabsf(dy)<=18 && halo_ms()-f.t0<=450;
 if(!dir&&!tap)return;
 lastInteraction=motionStart=millis();halo_wake();
 if(rideMenu==HOLDMENU){
  if(dir==-2)backRide();
  else if(tap)tapHoldMenu(f.x,f.y);
  bike_redraw();return;
 }
 if(rideMenu==ENDRIDE && dir)return;
  if(dir==-2)backRide();
 else if(reviewMode){
  if(tap)tapRide(f.x,f.y);
  else if(reviewMode==1 && totalRows>3 && abs(dir)==1)listReview(dir<0?(firstRow+3<totalRows?firstRow+3:0):(firstRow?firstRow-3:3*((totalRows-1)/3)));
  else if(reviewMode>=2 && abs(dir)==1){int n=isfinite(review.highest)?3:2;reviewMode=2+(reviewMode-2+n-dir)%n;playStart=millis();}
 }else if(dir==2){if(!rideMenu)pushRide(QUICK);}
 else if(dir && !rideMenu)rootRide(nextDeck(bike_page,dir,opt.reverse));
 else if(dir){int n=tabCount();sub=(sub+n-dir)%n;}
 else tapRide(f.x,f.y);
 bike_redraw();
}

static void bike_center(const HaloFont &f, const char *s, float y, uint32_t col) {
  halo_text(f, s, CX, y, col, 1, 1, 1, 0, 0x050914);
}

static void bike_map_pixels() {
  if (!bike_tile_cache || !bike_sd_ok) return;
  const int ya = max(hb.y, 0), yb = min(hb.y + hb.rows - 1, HALO_H - 1);
  const int xa = max(hb.x0, 0), xb = min(hb.x1, HALO_W - 1);
  // Heading-up 2D navigation: rotate world around the rider so travel direction points up.
  // Tile scale is 1.25x (160 logical px per 128px tile), so the 3 available tile rows fill the screen.
  const float inv = 0.6666667f, c = bike_rc, sn = bike_rs;
  for (int yy = ya; yy <= yb; yy++) {
    const float dy = yy - BIKE_MAP_Y;
    float fx = bike_center_gx + ((xa - BIKE_MAP_X) * c - dy * sn) * inv;
    float fy = bike_center_gy + ((xa - BIKE_MAP_X) * sn + dy * c) * inv;
    const float stepx = c * inv, stepy = sn * inv;
    uint16_t *row = halo_row(yy);
    for (int xx = xa; xx <= xb; xx++, fx += stepx, fy += stepy) {
      const int wx = (int)floorf(fx), wy = (int)floorf(fy);
      const int tx = wx / BIKE_TILE, ty = wy / BIKE_TILE, ix = wx - tx * BIKE_TILE, iy = wy - ty * BIKE_TILE;
      const int gx = tx - bike_map_cx + 2, gy = ty - bike_map_cy + 2;
      if (gx < 0 || gx >= BIKE_GRID || gy < 0 || gy >= BIKE_GRID) continue;
      const int slot = gy * BIKE_GRID + gx;
      if (bike_tile_x[slot] != tx || bike_tile_y[slot] != ty) continue;
      const uint16_t *src = bike_tile_cache + slot * BIKE_TILE * BIKE_TILE;
      row[xx] = __builtin_bswap16(src[iy * BIKE_TILE + ix]);
    }
  }
}

static void bike_map_line(float x0, float y0, float x1, float y1, uint32_t col, float r) {
  const float dx = x1 - x0, dy = y1 - y0;
  const int n = (int)(fmaxf(fabsf(dx), fabsf(dy)) / 3.0f) + 1;
  if (n > 500) return;  // segment is far outside the visible window
  for (int i = 0; i <= n; i++) {
    const float t = (float)i / n;
    halo_circle(x0 + dx * t, y0 + dy * t, r, col, 1);
  }
}

static void bike_map_overlay() {
  const float mx = BIKE_MAP_X, my = BIKE_MAP_Y;
  // Full-screen 2D navigation map: heading-up. Travelled part red, route ahead thick blue with arrows.
  if (bike_route_ok) {
    float px = 0, py = 0;
    for (int i = 0; i < bike_pt_n; i++) {
      double gx, gy; bike_world_px(bike_pts[i].lat, bike_pts[i].lon, &gx, &gy);
      const float wdx = (float)gx - bike_center_gx, wdy = (float)gy - bike_center_gy;
      const float sx = mx + (wdx * bike_rc + wdy * bike_rs) * 1.5f;
      const float sy = my + (-wdx * bike_rs + wdy * bike_rc) * 1.5f;
      if (i) {
        const bool passed = bike_have_fix && bike_pts[i].dist <= bike_along_m;
        if (passed) bike_map_line(px, py, sx, sy, 0xFF3B30, 2.0f);
        else {
          bike_map_line(px, py, sx, sy, 0x072C78, 11.0f);
          bike_map_line(px, py, sx, sy, 0x176BFF, 7.0f);
          bike_map_line(px, py, sx, sy, 0x59D8FF, 3.0f);
        }
      }
      px = sx; py = sy;
    }
  }
  // Rider: cyan-blue halo with white arrowhead fixed upward (heading-up).
  halo_circle(mx, my, 34, 0x0B2A66, 1);
  halo_circle(mx, my, 27, 0x114AC7, 1);
  halo_circle(mx, my, 20, 0x0A1630, 1);
  const float tipx = mx, tipy = my - 22;
  const float blx = mx - 15, bly = my + 12, brx = mx + 15, bry = my + 12, bx = mx, by = my + 5;
  bike_map_line(tipx, tipy, blx, bly, 0xFFFFFF, 6.0f);
  bike_map_line(tipx, tipy, brx, bry, 0xFFFFFF, 6.0f);
  bike_map_line(blx, bly, bx, by, 0xFFFFFF, 5.0f);
  bike_map_line(brx, bry, bx, by, 0xFFFFFF, 5.0f);
  char s[80];
  // Turn instruction bubble above rider (Gaode style, dark card + blue outline).
  const bool off = bike_route_ok && bike_have_fix && !bike_on_route;
  const char *cue = "直行"; int ad = (int)fabsf(bike_turn_deg);
  if (ad >= 145) cue = "掉头"; else if (bike_turn_deg > 22) cue = "右转"; else if (bike_turn_deg < -22) cue = "左转";
  if (bike_route_ok && bike_have_fix) { if (off) snprintf(s, sizeof(s), "偏离路线 %.0f米 回到路线", (double)bike_next_m); else snprintf(s, sizeof(s), "%.0f米后%s", (double)bike_next_m, cue); }
  else if (bike_have_fix) snprintf(s, sizeof(s), "无路书");
  else snprintf(s, sizeof(s), "等待手机 GPS");
  const float bw = off ? 242 : 166, by0 = my - 107;
  halo_rrect(mx - bw, by0, mx + bw, by0 + 48, 20, off ? 0xFFB800 : 0x2F8CFF, 1);
  halo_rrect(mx - bw + 3, by0 + 3, mx + bw - 3, by0 + 45, 18, 0x070C18, 1);
  halo_text(cn16, s, mx, by0 + 9, off ? 0xFFD166 : 0xE8F2FF, 1, 1, 1.5f, 0, 0x070C18);
  // Top translucent black stats bar: speed ring + distance + calories + average.
  halo_rrect(42, 30, W - 42, 116, 30, 0x0B2B6B, 1);
  halo_rrect(45, 33, W - 45, 113, 28, 0x070B14, 1);
  const float scx = 96, scy = 73;
  halo_circle(scx, scy, 33, 0x176BFF, 1); halo_circle(scx, scy, 28, 0x070B14, 1);
  snprintf(s, sizeof(s), "%.0f", bike_have_fix ? (double)bike_speed : 0.0);
  halo_text(gl_t24, s, scx, scy - 16, 0xE8F2FF, 1, 1, 1, 0, 0x070B14);
  halo_text(cn16, "时速", scx, scy + 8, 0x6BCBFF, 1, 1, 1, 0, 0x070B14);
  const float mv = bike_moving_ms / 1000.0f;
  const float avg = mv > 0.5f ? (float)(bike_dist_m / mv * 3.6) : 0;
  snprintf(s, sizeof(s), "%.0f", bike_dist_m); halo_text(gl_t24, s, 190, 54, 0xE8F2FF, 1, 1, 1, 0, 0x070B14); halo_text(cn16, "距离 m", 190, 82, 0x7894B8, 1, 1, 1, 0, 0x070B14);
  snprintf(s, sizeof(s), "%.0f", bike_dist_m * 0.03f); halo_text(gl_t24, s, 272, 54, 0xE8F2FF, 1, 1, 1, 0, 0x070B14); halo_text(cn16, "千卡", 272, 82, 0x7894B8, 1, 1, 1, 0, 0x070B14);
  snprintf(s, sizeof(s), "%.1f", (double)avg); halo_text(gl_t24, s, 354, 54, 0xE8F2FF, 1, 1, 1, 0, 0x070B14); halo_text(cn16, "均速", 354, 82, 0x7894B8, 1, 1, 1, 0, 0x070B14);
  // Bottom destination/remaining strip.
  halo_rrect(112, 384, W - 112, 434, 22, 0x071223, 1);
  snprintf(s, sizeof(s), "剩余 %.2f公里", bike_remain_m / 1000.0);
  halo_text(cn16, s, CX, 393, 0xFF9B2F, 1, 1, 1.5f, 0, 0x071223);
}

static void roundClockDraw(int dy){
 // Equal advance on either side of the two fixed dots.
 const int centers[]={109,181,285,357};
 for(int j=0;j<4;j++){
  char digit[]={fc_time[j+(j>=2)],0};
  if(digit[0]>='0' && digit[0]<='9')bike_ink_text(digit,centers[j],233+dy,76,122,0xFAFAFF);
  else halo_rrect(centers[j]-23,226+dy,centers[j]+23,240+dy,7,0xFAFAFF,1);
 }
 halo_circle(233,213+dy,10,0xFAFAFF,1);
 halo_circle(233,253+dy,10,0xFAFAFF,1);
}
static void roundClockDraw(){roundClockDraw(0);}
static void bike_garmin_ring() {
  const float d2r = 0.0174532925f;
  // Halo measures angles clockwise from 12 o'clock and takes half the stroke width.
  const uint32_t colors[] = {0xFFD44D,0xFF756C,0x26CBFF,0x65F5C8};
  for (int i=0;i<4;i++)
    halo_arc(CX,CY,222,4.5f,(90*i+2)*d2r,(90*i+88)*d2r,colors[i],1);
}
static void bike_clock_str(char *out, size_t n) {
  const time_t now = time(nullptr);
  if (now < 1735689600LL) { snprintf(out, n, "%s",fc_time); return; }
  struct tm t; localtime_r(&now, &t); snprintf(out, n, "%02d:%02d", t.tm_hour, t.tm_min);
}
static void bike_status_switch(float x0, float y0, bool on, uint32_t on_col) {
  halo_rrect(x0, y0, x0 + 66, y0 + 36, 18, on ? on_col : 0x2A3442, 1);
  const float kx = on ? x0 + 48 : x0 + 18;
  halo_circle(kx, y0 + 18, 14, 0xF2F5F8, 1);
}

#include "ride_ui.h"

static void bike_draw(){
 if(rideMenu==HOLDMENU){
  halo_rect(0,0,465,465,0);
  bike_garmin_ring();
  labelRide("骑行控制",233,85,240,32);
  if(bike_recording){
   bool busy=trackPending&&bh.connected;
   rideButton(167,busy?"正在补传":bike_paused?"继续骑行":"暂停骑行",busy?0x384455:bike_paused?0x1366D5:0xFFC343,268);
   rideButton(252,"结束骑行",0xB51D38,268);
  }else{
   bool ready=holdCanStart();
   if(!ready)labelRide(!bh.connected?"等待手机连接":(bh.flags&BH_FLAG_SIM)?"模拟":"等待手机定位",233,163,292,25,ice);
   rideButton(246,"开始骑行",ready?0x1366D5:0x384455,268);
  }
  rideButton(337,"取消",0x253041,268);
  return;
 }
 const bool navigation=!rideMenu && !reviewMode && bike_page==2;
 halo_rect(0,0,465,465,(navigation||scene==Kiki::Ride)?0:0x080F1F);
 if(reviewMode)drawReview();
 else if(rideMenu)drawMenu219();
 else if(bike_page==2){
  if(bh_scene_valid)bikehud_scene_blit();
  else if(bikehud_nav_fresh())halo_rect(0,136,465,344,ride_night()?0x101E30:0xFAF9F4);
  if(bikehud_nav_fresh())drawLivePath();
  bikehud_scene_overlay();
  if(bikehud_nav_fresh() && (bh.flags&BH_FLAG_SIM)){
    halo_rrect(46,156,136,194,16,0x673A00,1);
    labelRide(demoPaused?"暂停":"模拟",91,175,78,23,0xFFDE93);
  }
  if(sdVisible && bikehud_nav_fresh()){
   halo_rrect(48,277,130,311,14,0x093F34,1);
   labelRide("离线",89,294,72,22,0x8BEDCB);
  }

 }else if(bike_page==3 || bike_page==4){
  bool map=bike_page==3;
  uint32_t accent=map?ice:lilac;
  char clk[20];bike_clock_str(clk,sizeof clk);labelRide(clk,233,65,170,26);

  cardGlyph(233,177,map?5:4,accent);
  labelRide(map?"地图设置":"历史记录",233,245,264,36);
  rideButton(311,"点击进入",0x207BDD,244);
  dotsRide(5,opt.reverse?(map?3:2):(map?2:3));
 }else drawStats();
 if(!navigation)bike_garmin_ring();
 if(centerHold.progress){
  halo_arc(233,233,63,5,0,6.28f,0x17273E,1);
  halo_arc(233,233,63,4,0,centerHold.progress*0.15707963f,0x5BD9FF,1);
 }
 if(bike_recording && (!bh.connected || trackPending || trackFailed)){
  halo_circle(390,110,10,0,1);halo_circle(390,110,7,trackPending&&bh.connected?ice:amberRide,1);
 }
}
