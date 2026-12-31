#pragma once
// BikeHud (https://github.com/Rengar-Yang/bikehud, MIT) phone-link compatibility layer for PopkaWatch 1.85B.
// Device side of BikeHud's binary BLE protocol: service 0xFFE0, write char 0xFFE1, notify char 0xFFE2.
// The official BikeHud Android app can connect, push vector map frames and navigation status; rendering lives in
// bikehud_draw.h and draws in the current Garmin-style Halo UI.
//
// Not implemented here (documented in BikeHud集成说明.md): Opus voice playback, 2.5D / chase / lane view, CJK labels.

#include <Arduino.h>
#include <Preferences.h>
#include <esp_rom_crc.h>
#include <miniz.h>
#include "src/cjk_font.h"

class BLECharacteristic;

// ---- limits mirrored from bikehud firmware/main/board.h (same wire limits as MapVec.kt) ----
#define BH_MAX_PTS 20000
#define BH_MAX_ROADS 3800
#define BH_MAX_LABELS 48
#define BH_MAX_POIS 240
#define BH_LABEL_CHARS 25
#define BH_MAX_RAW (200 * 1024)
#define BH_MAX_Z (160 * 1024)

// ---- geometry classes (firmware/main/board.h + MapVec.kt) ----
#define BH_CLS_MINOR 0
#define BH_CLS_STREET 1
#define BH_CLS_MAJOR 2
#define BH_CLS_ROUTE 3
#define BH_CLS_CYCLE 4
#define BH_CLS_RAIL 5
#define BH_CLS_PATH 6
#define BH_CLS_HIGHWAY 7
#define BH_CLS_BUILDING 10
#define BH_CLS_PARK 11
#define BH_CLS_WATER 12
#define BH_CLS_BLOCK 13
#define BH_CLS_STREAM 15
#define BH_CLS_WOOD 16
#define BH_CLS_GRASS 17
#define BH_CLS_CLIMB 18
#define BH_CLS_DESCEND 19
#define BH_CLS_LABEL 20
#define BH_CLS_POI 21
#define BH_CLS_BUILDING_H 22
#define BH_CLS_TERRAIN 23

#define BH_POI_LIGHT 1
#define BH_POI_CAMERA 2
#define BH_POI_LIMIT 3
#define BH_POI_SUBWAY 4
#define BH_POI_BUS 5
#define BH_POI_MARKET 6
#define BH_POI_STORE 7
#define BH_POI_TOILET 8
#define BH_POI_FUEL 9
#define BH_POI_HOSPITAL 10
#define BH_POI_BIKE 11
#define BH_POI_WATER 12
#define BH_POI_FOOD 13
#define BH_POI_SIGHT 14
#define BH_POI_SCHOOL 15
#define BH_POI_PARKING 16
#define BH_POI_TYPES 17

// ---- navigation status flags ----
#define BH_FLAG_NIGHT 0x01
#define BH_FLAG_OFFROUTE 0x02
#define BH_FLAG_SIM 0x04
#define BH_FLAG_ROUTE 0x08
#define BH_FLAG_REROUTE 0x10
#define BH_NONE16 0xFFFF
#define BH_TERRAIN_SIDE 49
#define BH_TERRAIN_BYTES (4 + BH_TERRAIN_SIDE * BH_TERRAIN_SIDE * 2)

// ---- settings keys (firmware/main/settings.h; numbers are shared with the phone) ----
enum {
  BH_SET_BRIGHT = 1,
  BH_SET_THEME = 2,
  BH_SET_ORIENT = 3,
  BH_SET_AUTOZOOM = 4,
  BH_SET_RING = 5,
  BH_SET_CLEAN = 6,
  BH_SET_WALKED = 7,
  BH_SET_LEAD = 8,
  BH_SET_ZOOM = 9,
  BH_SET_NAMES = 10,
  BH_SET_VIEW = 11,
  BH_SET_VOICE = 12,
  BH_SET_COUNT = 13,
};

struct BhPt { int16_t e, n; };
struct BhRoad { uint8_t cls; uint8_t n; uint16_t begin; uint8_t h; };
struct BhLabel { int16_t e, n; char name[BH_LABEL_CHARS]; };
struct BhPoi { int16_t e, n; uint8_t type, value, flags; char name[BH_LABEL_CHARS]; };

struct BhGeom {
  BhPt *pts;
  BhRoad *roads;
  BhLabel *labels;
  BhPoi *pois;
  int16_t *terrain;  // 49*49 signed metres, rows south -> north
  int16_t terrain_e, terrain_n;
  bool terrain_valid;
  int npt, nroad, nlabel, npoi;
  double lat, lng;   // frame centre
  uint32_t seq;
  bool ok;
};

struct BhState {
  // link + nav
  bool connected;
  bool has_nav;
  uint32_t last_nav_ms;
  uint32_t nav_seq;
  float speed_kmh, bearing_deg;
  uint32_t dist_turn_m, remain_m;
  uint16_t eta_min;
  uint8_t maneuver;
  double lat, lng;
  char name[32];
  uint8_t speed_limit, flags;
  uint16_t light_dist, cam_dist, progress_pm, clock_min;
  uint32_t clock_ms;
  uint8_t lights_left;
  uint8_t next_maneuver, sign_mnv;
  uint16_t sign_dist_m;
  int dl_pct;
  int8_t grade_pct;
  uint8_t ahead_kind, ahead_rise;
  uint16_t ahead_dist;
  uint16_t ascent_m, descent_m;
  // weather (0x09 packet, 20 bytes)
  bool wx_ok;
  uint32_t wx_ms;
  uint8_t wx[20];
  // receiving frame
  bool meta_ok;
  uint16_t frame_id;
  double meta_lat, meta_lng;
  uint32_t raw_len, z_len, crc, filled;
  bool corrupt;
  uint32_t meta_ms;
  // worker / statistics
  bool busy;
  uint16_t job_id;
  double job_lat, job_lng;
  uint32_t job_raw, job_z, job_crc;
  uint32_t frames, last_bytes, last_ms, last_parse_ms;
  uint32_t version;
  // UI dirty flag set whenever something visible changed
  volatile bool dirty;
  uint32_t voice_packets;
};

static BhState bh;
static BhGeom *bh_live = nullptr, *bh_scratch = nullptr;
static uint8_t *bh_zbuf = nullptr, *bh_raw = nullptr;
static BLECharacteristic *bh_tx_char = nullptr;
static SemaphoreHandle_t bh_job_sem = nullptr;
static uint8_t bh_set[BH_SET_COUNT];
static bool bh_set_dirty, bh_set_changed;
static uint32_t bh_set_dirty_ms;
static int bh_reply_id = -1, bh_reply_status = 0;
static bool bh_send_settings_flag = false;
static uint32_t bh_last_status_ms;
static int bh_last_bright = -1;
static Preferences bh_prefs;
static bool bh_prefs_open = false;
static const int rideLightLevels[]={24,34,48,66,90,118,150,180,255};
struct RideOptions {
 uint8_t buildings=1,junction=1,color=0,animation=1,sensitivity=1,timeout=0,reverse=0,always=1,repair=1,flush=1,resume=1;
};
static RideOptions opt;
static uint8_t cardOrder[2]={3,2};
static int cardIndex,cardParent;
static int rideLight=7;
static void rideBrightness(int step){
  rideLight=constrain(step,0,8);
  pw_awake_level=rideLightLevels[rideLight];
  if(bh_prefs_open)bh_prefs.putUChar("rideLight",rideLight);
}
static bool bike_auto_turn = true, ride_auto_pause=true;
// Publish parsed maps on the UI thread, never swap geometry during projection.
static portMUX_TYPE bh_publish_mux = portMUX_INITIALIZER_UNLOCKED;
static bool bh_map_ready = false;
// BLE callbacks, the decoder and the display loop may outlive a connection.
static volatile uint32_t bh_session;
static uint32_t bh_job_session, bh_nav_session, bh_live_session;
static bool bh_current(uint32_t session) { return bh.connected && session == bh_session; }
static uint8_t bh_pending_nav[241];
static uint16_t bh_pending_len;
static uint32_t bh_pending_time;

static const uint8_t bh_set_default[BH_SET_COUNT] = {0, 80, 0, 0, 1, 1, 0, 0, 3, 64, 1, 0, 0};
static const uint8_t bh_set_min[BH_SET_COUNT] = {0, 10, 0, 0, 0, 0, 0, 0, 0, 24, 0, 0, 0};
static const uint8_t bh_set_max[BH_SET_COUNT] = {0, 100, 2, 1, 1, 1, 1, 1, 6, 192, 1, 1, 100};

static inline uint16_t bh_rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static inline uint32_t bh_rd24(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
}
static inline uint32_t bh_rd32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int bh_set_get(int key) {
  if (key <= 0 || key >= BH_SET_COUNT) return 0;
  return bh_set[key];
}
static bool bikehud_nav_fresh() { return bh_current(bh_nav_session) && bh.has_nav && (uint32_t)(millis() - bh.last_nav_ms) < 3000u; }
static bool bikehud_uplink_ok() { return bh.connected; }
static const char *bikehud_maneuver_text(uint8_t m) {
  switch (m) {
    case 2: return "LEFT";
    case 3: return "RIGHT";
    case 4: return "SLIGHT LEFT";
    case 5: return "SLIGHT RIGHT";
    case 6: return "U-TURN";
    case 7: return "ARRIVE";
    case 1: return "STRAIGHT";
    default: return "STRAIGHT";
  }
}
static const char *bikehud_maneuver_cn(uint8_t m) {
  switch (m) {
    case 2: return "左转";
    case 3: return "右转";
    case 4: return "稍向左";
    case 5: return "稍向右";
    case 6: return "掉头";
    case 7: return "到达终点";
    case 1: return "直行";
    default: return "直行";
  }
}
static const char *bikehud_wx_cn(uint8_t kind) {
  switch (kind) {
    case 1: return "晴";
    case 2: return "多云";
    case 3: return "阴";
    case 4: return "雾";
    case 5: return "小雨";
    case 6: return "中雨";
    case 7: return "大雨";
    case 8: return "雷雨";
    case 9: return "雪";
    default: return "";
  }
}
// Chinese cue text shared by the Garmin pages and the map overlay: "<距离> <转向>"
static void bikehud_cue_cn(char *out, size_t n, uint8_t maneuver, uint32_t dist_m) {
  if (maneuver == 7) snprintf(out, n, "到达终点");
  else if (dist_m >= 1000) snprintf(out, n, "%.1f公里%s", dist_m / 1000.0, bikehud_maneuver_cn(maneuver));
  else snprintf(out, n, "%u米%s", (unsigned)dist_m, bikehud_maneuver_cn(maneuver));
}

// ---- notifications to phone ----
static void bh_notify(const uint8_t *d, uint16_t n) {
  if (!bh_tx_char || !bh.connected || !d || !n) return;
  bh_tx_char->setValue((uint8_t *)d, n);
  bh_tx_char->notify();
}

static void bh_frame_result(uint16_t id, uint8_t status, int roads, int pois) {
  uint8_t out[8];
  out[0] = 0x83;
  out[1] = (uint8_t)(id & 0xff);
  out[2] = (uint8_t)(id >> 8);
  out[3] = status;
  out[4] = (uint8_t)(roads & 0xff);
  out[5] = (uint8_t)(roads >> 8);
  out[6] = (uint8_t)(pois & 0xff);
  out[7] = (uint8_t)(pois >> 8);
  bh_notify(out, sizeof(out));
}

static void bh_send_settings_now() {
  uint8_t out[2 + BH_SET_COUNT * 2];
  out[0] = 0x81;
  int n = 0;
  for (int k = 1; k < BH_SET_COUNT && n + 2 <= (int)sizeof(out) - 2; k++) {
    out[2 + n++] = (uint8_t)k;
    out[2 + n++] = bh_set[k];
  }
  out[1] = (uint8_t)(n / 2);
  bh_notify(out, (uint16_t)(n + 2));
}

static void bh_send_status_now() {
  uint8_t out[10] = {0x82, 0xFF, 0, 2, 6, 0, 0, 0, 0, 0};
  HaloBattery b = halo_battery();
  if (b.ok && b.present && b.percent >= 0) out[1] = (uint8_t)b.percent;
  out[2] = (b.ok && b.usb && b.charging) ? 1 : 0;
  out[5] = (uint8_t)(bh.frames & 0xff);
  out[6] = (uint8_t)(bh.frames >> 8);
  bh_notify(out, sizeof(out));
}

// ---- settings ----
static uint8_t bh_clamp_set(int key, int v) {
  if (v < bh_set_min[key]) v = bh_set_min[key];
  if (v > bh_set_max[key]) v = bh_set_max[key];
  if (key == BH_SET_LEAD) v = v < 2 ? 0 : (v < 5 ? 3 : 6);

  if (key == BH_SET_VIEW) v = 0;   // 2.5D is not implemented on this build: keep the phone in flat mode
  if (key == BH_SET_VOICE) v = 0;  // Opus voice playback is not implemented: keep the phone from streaming audio
  return (uint8_t)v;
}

static void bh_settings_load() {
  for (int k = 0; k < BH_SET_COUNT; k++) bh_set[k] = bh_set_default[k];
  bh_set[BH_SET_THEME] = 0;
  bh_prefs_open = bh_prefs.begin("bhud", false);
  if (bh_prefs_open) {
    uint8_t stored[4],next[2];int used=0;
    size_t size=bh_prefs.getBytesLength("cards");
    if((size==2 || size==3 || size==4) && bh_prefs.getBytes("cards",stored,size)==size){
      unsigned mask=0;
      for(int i=0;i<size;i++){
        int v=stored[i];
        if(v>=2 && v<4 && !(mask&(1u<<v)) && used<2){next[used++]=v;mask|=1u<<v;}
      }
      if(mask==12)memcpy(cardOrder,next,2);
    }
    if(bh_prefs.getBytesLength("ui219")==sizeof(opt))bh_prefs.getBytes("ui219",&opt,sizeof(opt));
    rideLight=min(8,(int)bh_prefs.getUChar("rideLight",7));
    pw_awake_level=rideLightLevels[rideLight];
    ride_auto_pause=bh_prefs.getBool("autoPause",true);
    bike_auto_turn = bh_prefs.getBool("autoTurn",true);
    uint8_t blob[BH_SET_COUNT];
    size_t len = bh_prefs.getBytes("set", blob, sizeof(blob));
    if (len == sizeof(blob)) {
      for (int k = 1; k < BH_SET_COUNT; k++) bh_set[k] = bh_clamp_set(k, blob[k]);
    }
  }
  bh_set_dirty = false;
  bh_set_changed = true;
}

static void bh_settings_flush(bool force) {
  if (!bh_set_dirty || !bh_prefs_open) return;
  if (!force && (uint32_t)(millis() - bh_set_dirty_ms) < 3000u) return;
  bh_prefs.putBytes("set", bh_set, sizeof(bh_set));
  bh_set_dirty = false;
}

static bool bh_settings_set(int key, int value) {
  if (key <= 0 || key >= BH_SET_COUNT) return false;
  uint8_t v = bh_clamp_set(key, value);
  if (bh_set[key] == v) return false;
  bh_set[key] = v;
  bh_set_dirty = true;
  bh_set_changed = true;
  bh_set_dirty_ms = millis();
  bh.dirty = true;
  return true;
}

// ---- geometry parsing (port of bikehud firmware/main/nav_model.cc parse_geom) ----
struct BhReader { const uint8_t *p; uint32_t len, i; bool bad; };

static uint8_t bh_rd_byte(BhReader *r) {
  if (r->i >= r->len) { r->bad = true; return 0; }
  return r->p[r->i++];
}
static int32_t bh_rd_zz(BhReader *r) {
  uint32_t v = 0;
  int shift = 0;
  while (true) {
    if (r->i >= r->len || shift > 28) { r->bad = true; return 0; }
    uint8_t b = r->p[r->i++];
    v |= (uint32_t)(b & 0x7f) << shift;
    if ((b & 0x80) == 0) break;
    shift += 7;
  }
  return (int32_t)(v >> 1) ^ -(int32_t)(v & 1);
}
static int16_t bh_clamp16(int32_t v) { return v > 32767 ? 32767 : (v < -32767 ? -32767 : (int16_t)v); }
static void bh_rd_name(BhReader *r, char *out) {
  uint8_t n = bh_rd_byte(r);
  if (r->bad || r->i + n > r->len) { r->bad = true; out[0] = 0; return; }
  uint8_t keep = n < BH_LABEL_CHARS - 1 ? n : BH_LABEL_CHARS - 1;
  while (keep > 0 && keep < n && (r->p[r->i + keep] & 0xC0) == 0x80) keep--;
  memcpy(out, r->p + r->i, keep);
  out[keep] = 0;
  r->i += n;
}

static bool bh_parse_geom(BhGeom *g, const uint8_t *buf, uint32_t len) {
  BhReader r = {buf, len, 0, false};
  g->terrain_valid = false;
  int npt = 0, nroad = 0, nlabel = 0, npoi = 0;
  while (r.i < r.len && !r.bad) {
    uint8_t cls = bh_rd_byte(&r);
    if (r.bad) break;
    if (cls == BH_CLS_TERRAIN) {
      if (r.len - r.i < BH_TERRAIN_BYTES) return false;
      const uint8_t *t = buf + r.i;
      int16_t te = (int16_t)bh_rd16(t), tn = (int16_t)bh_rd16(t + 2);
      if (te >= -800 && te <= 800 && tn >= -800 && tn <= 800) {
        bool okh = true;
        for (int k = 0; k < BH_TERRAIN_SIDE * BH_TERRAIN_SIDE; k++) {
          int16_t h = (int16_t)bh_rd16(t + 4 + k * 2);
          if (h < -600 || h > 9100) { okh = false; break; }
        }
        if (okh) {
          g->terrain_e = te; g->terrain_n = tn; g->terrain_valid = true;
          for (int k = 0; k < BH_TERRAIN_SIDE * BH_TERRAIN_SIDE; k++) g->terrain[k] = (int16_t)bh_rd16(t + 4 + k * 2);
        }
      }
      r.i += BH_TERRAIN_BYTES;
      continue;
    }
    if (cls == BH_CLS_LABEL) {
      int32_t e = bh_rd_zz(&r), n = bh_rd_zz(&r);
      char name[BH_LABEL_CHARS];
      bh_rd_name(&r, name);
      if (!r.bad && nlabel < BH_MAX_LABELS && name[0]) {
        BhLabel *l = &g->labels[nlabel++];
        l->e = bh_clamp16(e); l->n = bh_clamp16(n);
        memcpy(l->name, name, sizeof(name));
      }
      continue;
    }
    if (cls == BH_CLS_POI) {
      uint8_t type = bh_rd_byte(&r);
      int32_t e = bh_rd_zz(&r), n = bh_rd_zz(&r);
      uint8_t value = bh_rd_byte(&r), flags = bh_rd_byte(&r);
      char name[BH_LABEL_CHARS];
      bh_rd_name(&r, name);
      if (!r.bad && npoi < BH_MAX_POIS && type > 0 && type < BH_POI_TYPES) {
        BhPoi *p = &g->pois[npoi++];
        p->e = bh_clamp16(e); p->n = bh_clamp16(n);
        p->type = type; p->value = value; p->flags = flags;
        memcpy(p->name, name, sizeof(name));
      }
      continue;
    }
    uint8_t h = 0;
    if (cls == BH_CLS_BUILDING_H) { h = bh_rd_byte(&r); cls = BH_CLS_BUILDING; }
    else if (cls >= BH_CLS_LABEL) return false;
    uint8_t n = bh_rd_byte(&r);
    if (r.bad || n < 2) return false;
    bool keep = (npt + n <= BH_MAX_PTS) && (nroad < BH_MAX_ROADS);
    int32_t x = 0, y = 0;
    uint16_t begin = (uint16_t)npt;
    for (int k = 0; k < n; k++) {
      x += bh_rd_zz(&r);
      y += bh_rd_zz(&r);
      if (keep) { g->pts[npt].e = bh_clamp16(x); g->pts[npt].n = bh_clamp16(y); npt++; }
    }
    if (r.bad) return false;
    if (keep) {
      g->roads[nroad].cls = cls; g->roads[nroad].n = n; g->roads[nroad].begin = begin; g->roads[nroad].h = h;
      nroad++;
    }
  }
  if (r.bad || (nroad == 0 && nlabel == 0 && npoi == 0)) return false;
  g->npt = npt; g->nroad = nroad; g->nlabel = nlabel; g->npoi = npoi;
  g->ok = true;
  return true;
}

// ---- map frame worker (heavy inflate + parse, 20 KB stack) ----
static void bh_worker(void *arg) {
  (void)arg;
  for (;;) {
    if (xSemaphoreTake(bh_job_sem, portMAX_DELAY) != pdTRUE) continue;
    uint32_t t0 = millis();
    uint8_t status = 0;

    if (esp_rom_crc32_le(0, bh_zbuf, bh.job_z) != bh.job_crc) status = 1;
    size_t out = 0;
    if (!status) {
      out = tinfl_decompress_mem_to_mem(bh_raw, BH_MAX_RAW, bh_zbuf, bh.job_z, TINFL_FLAG_PARSE_ZLIB_HEADER);
      if (out == TINFL_DECOMPRESS_MEM_TO_MEM_FAILED || out != bh.job_raw) status = 2;
    }
    if (!status) {
      bh_scratch->terrain_valid = false;
      bh_scratch->ok = false;
      bh_scratch->lat = bh.job_lat;
      bh_scratch->lng = bh.job_lng;
      if (!bh_parse_geom(bh_scratch, bh_raw, (uint32_t)out)) status = 3;
    }
    bh.last_parse_ms = millis() - t0;
    if (!status) {
      portENTER_CRITICAL(&bh_publish_mux);
      bh_map_ready = true;
      portEXIT_CRITICAL(&bh_publish_mux);
    } else {
      const uint16_t id = bh.job_id;
      const uint32_t session = bh_job_session;
      bh.busy = false;
      if (bh_current(session)) bh_frame_result(id,status,0,0);
    }
  }
}

// ---- packets from phone (runs in BLE callback context: keep it short) ----
static float gpsAlt=NAN,gpsAccuracy=NAN;
static bool gpsHeading=false,gpsSpeed=false,phoneExt=false;
static uint32_t gpsFix;
static BhPt aheadPath[34];
static int aheadCount;
static uint32_t lastPacketMs;
static bool weakFix;
static bool phoneHeight(float *v){
  *v=gpsAlt;return isfinite(gpsAlt);
}
static bool rejectDemo=false,demoPaused=false;
static uint32_t navRideId;
static void bh_on_nav(const uint8_t *d, uint16_t len) {
  if (len < 57) return;
  navRideId=0;
  if(len>=104 && d[81]==0x52 && d[82]==1 && (d[83]&128)){
    if(len<108 || (len!=108 && (d[104]>33 || len!=109+d[104]*4)))return;
    len-=4;navRideId=bh_rd32(d+len);
  }
  lastPacketMs=millis();weakFix=false;aheadCount=0;
  if(len>=105 && d[81]==0x52 && d[82]==1 && d[104]<=34 && len==105+4*d[104]){
    aheadCount=d[104];
    for(int i=0;i<aheadCount;i++){
      aheadPath[i].e=(int16_t)bh_rd16(d+105+i*4);
      aheadPath[i].n=(int16_t)bh_rd16(d+107+i*4);
    }
  }
  bool replay=len>=58 && (d[57]&BH_FLAG_SIM);
  phoneExt=len>=104 && d[81]==0x52 && d[82]==1;
  demoPaused=replay && phoneExt && (d[83]&4);
  gpsAlt=gpsAccuracy=NAN;
  gpsSpeed=!phoneExt || (d[83]&1);
  gpsHeading=phoneExt && (d[83]&2);
  if(phoneExt){
    float vertical;
    memcpy(&gpsAlt,d+84,4); memcpy(&gpsAccuracy,d+88,4);memcpy(&vertical,d+100,4);
    if((isfinite(vertical) && vertical>15) || gpsAlt < -500 || gpsAlt>9500)gpsAlt=NAN;
    gpsFix=bh_rd32(d+96);
    const time_t stamp=bh_rd32(d+92),now=time(nullptr);
    if(!replay && stamp>=1735689600LL && llabs((long long)stamp-now)>2){
      timeval tv={stamp,0}; settimeofday(&tv,nullptr); rtc_set_epoch(stamp);
    }
    if(isfinite(gpsAccuracy) && gpsAccuracy>50){weakFix=true;bh.has_nav=false;return;}
  }
  bh.has_nav = true;
  bh.last_nav_ms = millis();
  bh.nav_seq++;
  bh.speed_kmh = bh_rd16(d + 1) / 10.0f;
  bh.bearing_deg = bh_rd16(d + 3) / 10.0f;
  bh.dist_turn_m = bh_rd32(d + 5);
  bh.remain_m = bh_rd32(d + 9);
  bh.eta_min = bh_rd16(d + 13);
  bh.maneuver = d[15];
  bh.lat = (int32_t)bh_rd32(d + 16) / 1e7;
  bh.lng = (int32_t)bh_rd32(d + 20) / 1e7;
  memcpy(bh.name, d + 25, 31);
  bh.name[31] = 0;
  bh.speed_limit = 0; bh.flags = 0; bh.light_dist = BH_NONE16; bh.lights_left = 0; bh.cam_dist = BH_NONE16;
  bh.progress_pm = BH_NONE16; bh.clock_min = BH_NONE16; bh.next_maneuver = 0; bh.sign_mnv = 0;
  bh.sign_dist_m = BH_NONE16; bh.dl_pct = -1; bh.grade_pct = 127; bh.ahead_kind = 0; bh.ahead_dist = BH_NONE16;
  bh.ahead_rise = 0; bh.ascent_m = BH_NONE16; bh.descent_m = BH_NONE16;
  if (len >= 68) {
    bh.speed_limit = d[24];
    bh.flags = d[57];
    bh.light_dist = bh_rd16(d + 58);
    bh.lights_left = d[60];
    bh.cam_dist = bh_rd16(d + 61);
    bh.progress_pm = bh_rd16(d + 63);
    bh.clock_min = bh_rd16(d + 65);
    bh.clock_ms = millis();
    bh.next_maneuver = d[67];
    if (len >= 69) bh.dl_pct = d[68] <= 100 ? d[68] : -1;
    if (len >= 72) { bh.sign_mnv = d[69]; bh.sign_dist_m = bh_rd16(d + 70); }
    if (len >= 77) { bh.grade_pct = (int8_t)d[72]; bh.ahead_kind = d[73]; bh.ahead_dist = bh_rd16(d + 74); bh.ahead_rise = d[76]; }
  }
  if (len >= 81) { bh.ascent_m = bh_rd16(d + 77); bh.descent_m = bh_rd16(d + 79); }
  bh.dirty = true;
}

static void bh_on_meta(const uint8_t *d, uint16_t len) {
  if (len < 24 || d[1] != 3 || !bh_zbuf) return;
  uint16_t id = bh_rd16(d + 22);
  if (bh.busy) { bh_reply_id = id; bh_reply_status = 6; return; }
  uint32_t raw_len = bh_rd32(d + 10), z_len = bh_rd32(d + 14);
  if (z_len < 8 || z_len > BH_MAX_Z || raw_len < 4 || raw_len > BH_MAX_RAW) {
    bh_reply_id = id; bh_reply_status = 4; bh.meta_ok = false; return;
  }
  bh.meta_ok = true;
  bh.frame_id = id;
  bh.meta_lat = (int32_t)bh_rd32(d + 2) / 1e7;
  bh.meta_lng = (int32_t)bh_rd32(d + 6) / 1e7;
  bh.raw_len = raw_len;
  bh.z_len = z_len;
  bh.crc = bh_rd32(d + 18);
  bh.filled = 0;
  bh.corrupt = false;
  bh.meta_ms = millis();
}

static void bh_on_chunk(const uint8_t *d, uint16_t len) {
  if (len < 5 || !bh.meta_ok || bh.busy) return;
  uint32_t offset = bh_rd24(d + 1);
  uint16_t n = (uint16_t)(len - 4);
  if (bh.corrupt) return;
  if (offset != bh.filled || offset + n > bh.z_len) { bh.corrupt = true; return; }
  memcpy(bh_zbuf + offset, d + 4, n);
  bh.filled += n;
}

static void bh_on_commit(const uint8_t *d, uint16_t len) {
  if (len < 3) return;
  uint16_t id = bh_rd16(d + 1);
  if (!bh.meta_ok || id != bh.frame_id) { bh_reply_id = id; bh_reply_status = 5; return; }
  bh.meta_ok = false;
  if (bh.corrupt || bh.filled != bh.z_len) { bh_reply_id = id; bh_reply_status = 5; return; }
  bh.busy = true;
  bh_job_session = bh_session;
  bh.job_id = id;
  bh.job_lat = bh.meta_lat;
  bh.job_lng = bh.meta_lng;
  bh.job_raw = bh.raw_len;
  bh.job_z = bh.z_len;
  bh.job_crc = bh.crc;
  if (bh_job_sem) xSemaphoreGive(bh_job_sem);
  else bh.busy = false;
}

static uint32_t sdRequest,sdRequestMs;
static uint16_t sdSection;
static uint8_t journalInbox[235];
static uint16_t journalBytes;
static volatile uint8_t voiceOutput=1,phoneKm=5;
static uint8_t rideInbox[10];
static void bikehud_on_write(const uint8_t *d, uint16_t len) {
  if (!d || !len) return;
  switch (d[0]) {
    case 0x0E:
      if(len==10){portENTER_CRITICAL(&bh_publish_mux);memcpy(rideInbox,d,10);portEXIT_CRITICAL(&bh_publish_mux);}break;
    case 0x0D: if(len==3 && d[1]<=2){voiceOutput=d[1];phoneKm=d[2];}break;
    case 0x0C:
      if(len==7){
        portENTER_CRITICAL(&bh_publish_mux);
        sdRequest=bh_rd32(d+1);sdSection=bh_rd16(d+5);sdRequestMs=millis();
        portEXIT_CRITICAL(&bh_publish_mux);
      }
      break;
    case 0x0B:
      if(len>=11 && len<=sizeof(journalInbox) && d[9]<=7 && len==11+d[9]*32){
        portENTER_CRITICAL(&bh_publish_mux);
        memcpy(journalInbox,d,len);journalBytes=len;
        portEXIT_CRITICAL(&bh_publish_mux);
      }
      break;
    case 0x01: {
      if (len < 57) break;
      uint32_t stamp = millis();
      portENTER_CRITICAL(&bh_publish_mux);
      bh_pending_len = len > sizeof(bh_pending_nav) ? sizeof(bh_pending_nav) : len;
      memcpy(bh_pending_nav,d,bh_pending_len);
      bh_pending_time = stamp;
      portEXIT_CRITICAL(&bh_publish_mux);
      break;
    }
    case 0x05: bh_on_meta(d, len); break;
    case 0x02: bh_on_chunk(d, len); break;
    case 0x06: bh_on_commit(d, len); break;
    case 0x07:
      for (uint16_t i = 1; i + 1 < len; i += 2) bh_settings_set(d[i], d[i + 1]);
      break;
    case 0x08: bh_send_settings_flag = true; break;
    case 0x09:
      if (len >= 20) { memcpy(bh.wx, d, 20); bh.wx_ms = millis(); bh.wx_ok = true; bh.dirty = true; }
      break;
    case 0x0A: bh.voice_packets++; break;  // Opus voice playback not implemented on this build
    default: break;
  }
}

static void bikehud_on_link(bool connected) {
  portENTER_CRITICAL(&bh_publish_mux);
  bh.connected = false;
  ++bh_session;sdRequest=0;
  bh_pending_len = 0;
  bh_reply_id = -1;
  bh.meta_ok = false;
  bh.corrupt = false;
  bh.filled = 0;
  bh.connected = connected;
  portEXIT_CRITICAL(&bh_publish_mux);
  if (connected) {
    bh_last_status_ms = 0;
    bh_send_settings_flag = true;
  }
  bh.dirty = true;
}

static bool bikehud_connected() { return bh.connected; }
static bool bikehud_has_map() { return bh_current(bh_live_session) && bh_live && bh_live->ok; }
static int bikehud_map_rx_pct() {
  if (bh.busy) return 100;
  if (bh.meta_ok && bh.z_len) return (int)((uint64_t)bh.filled * 100 / bh.z_len);
  return -1;
}

static void bikehud_update() {
  uint8_t nav[241];
  portENTER_CRITICAL(&bh_publish_mux);
  const uint32_t session = bh_session;
  const bool ready = bh_map_ready;
  bh_map_ready = false;
  const uint16_t len = bh_pending_len;
  if (len) {
    memcpy(nav,bh_pending_nav,len);
    bh_pending_len=0;
  }
  const uint32_t stamp=bh_pending_time;
  portEXIT_CRITICAL(&bh_publish_mux);
  if (len && bh_current(session)) {
    if(rejectDemo && len>=58 && (nav[57]&BH_FLAG_SIM)){
      bh.has_nav=false; aheadCount=0;
    }else{
      bh_nav_session = session;
      bh_on_nav(nav,len);
      bh.last_nav_ms=stamp;
    }
  }
  if (ready && !bh_current(bh_job_session)) {
    bh.busy=false;
  } else if (ready) {
    bh_live_session = bh_job_session;
    BhGeom *tmp=bh_live; bh_live=bh_scratch; bh_scratch=tmp;
    bh_live->seq=++bh.version;
    bh.frames++;
    bh.last_bytes=bh.job_z;
    bh.last_ms=bh.last_parse_ms;
    bh.dirty=true;
    const uint16_t id=bh.job_id;
    bh.busy=false;
    if (bh_current(bh_live_session)) bh_frame_result(id,0,bh_live->nroad,bh_live->npoi);
  }
  // one-shot frame result replies (gap / busy / size)
  if (bh_reply_id >= 0) {
    int id = bh_reply_id, st = bh_reply_status;
    bh_reply_id = -1;
    bh_frame_result((uint16_t)id, (uint8_t)st, 0, 0);
  }
  if (bh_send_settings_flag) { bh_send_settings_flag = false; bh_send_settings_now(); }
  if (bh.connected && (uint32_t)(millis() - bh_last_status_ms) >= 1000u) {
    bh_last_status_ms = millis();
    bh_send_status_now();
  }
  if (bh_set_dirty) bh_settings_flush(false);
  // brightness (10..100 -> 0..255)
  if (bh_set_changed) {
    bh_set_changed = false;
    int lvl = bh_set[BH_SET_BRIGHT] * 255 / 100;
    if (lvl != bh_last_bright) { bh_last_bright = lvl; halo_brightness((uint8_t)lvl); }
  }
}

static void bikehud_set_tx(BLECharacteristic *tx) {
  bh_tx_char = tx;
  bh.connected = false;
  bh.has_nav = false;
  bh.meta_ok = false;
  bh.corrupt = false;
  bh.filled = 0;
  bh_send_settings_flag = false;
  bh_last_status_ms = 0;
  bh.dirty = true;
}

static void bikehud_begin(BLECharacteristic *tx) {
  (void)tx;
  bh.light_dist = BH_NONE16; bh.cam_dist = BH_NONE16; bh.progress_pm = BH_NONE16; bh.clock_min = BH_NONE16;
  bh.sign_dist_m = BH_NONE16; bh.ahead_dist = BH_NONE16; bh.ascent_m = BH_NONE16; bh.descent_m = BH_NONE16;
  bh.dl_pct = -1; bh.grade_pct = 127;
  bh_settings_load();
  bh_live = (BhGeom *)heap_caps_calloc(1, sizeof(BhGeom), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  bh_scratch = (BhGeom *)heap_caps_calloc(1, sizeof(BhGeom), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  bh_zbuf = (uint8_t *)heap_caps_malloc(BH_MAX_Z, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  bh_raw = (uint8_t *)heap_caps_malloc(BH_MAX_RAW, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  bool ok = bh_live && bh_scratch && bh_zbuf && bh_raw;
  if (ok) {
    for (int pass = 0; pass < 2; pass++) {
      BhGeom *g = pass ? bh_scratch : bh_live;
      g->pts = (BhPt *)heap_caps_calloc(BH_MAX_PTS, sizeof(BhPt), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      g->roads = (BhRoad *)heap_caps_calloc(BH_MAX_ROADS, sizeof(BhRoad), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      g->labels = (BhLabel *)heap_caps_calloc(BH_MAX_LABELS, sizeof(BhLabel), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      g->pois = (BhPoi *)heap_caps_calloc(BH_MAX_POIS, sizeof(BhPoi), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      g->terrain = (int16_t *)heap_caps_calloc(BH_TERRAIN_SIDE * BH_TERRAIN_SIDE, sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      if (!g->pts || !g->roads || !g->labels || !g->pois || !g->terrain) ok = false;
    }
  }
  bh_job_sem = xSemaphoreCreateBinary();
  if (ok && bh_job_sem) {
    BaseType_t r = xTaskCreatePinnedToCore(bh_worker, "bhmap", 20480, nullptr, 2, nullptr, 0);
    LOG("bikehud: buffers ok, worker %s, free internal %u KB psram %u KB\n", r == pdPASS ? "started" : "FAILED",
        (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
        (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
  } else {
    LOG("bikehud: PSRAM allocation failed (live=%d scratch=%d zbuf=%d raw=%d)\n", bh_live != nullptr,
        bh_scratch != nullptr, bh_zbuf != nullptr, bh_raw != nullptr);
  }
  bikehud_set_tx(tx);
}
