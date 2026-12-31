#pragma once
// Garmin-style vector map renderer for the BikeHud protocol layer.
// Renders the BikeHud vector frame (decoded by bikehud.h) into a 466x466 PSRAM scene buffer with a small
// software rasteriser (polygon fill + thick anti-aliased-free lines + circular POI marks), then blits the scene
// band by band into Halo and draws the Garmin-style overlays with Halo primitives (text, cards, ring).
// Requires: Halo.h, halo_assets.h (gl_* fonts), W / CX / CY and bikehud.h included before this header.

#include <math.h>

#define BH_S 466
static uint16_t *bh_scene = nullptr;      // 466x466 RGB565, stored in display memory order (HALO_PX)
static bool bh_scene_valid = false;
static uint32_t bh_scene_ver = 0;
static uint32_t bh_scene_sig = 0;
static uint32_t bh_scene_last_ms = 0;
static float bh_disp_scale = 1.0f;
static bool bh_disp_scale_init = false;
static float bh_camera_angle, bh_camera_e, bh_camera_n, bh_camera_cos, bh_camera_sin;
static bool bh_camera_moving;
static float bh_heading_delta(float target,float current) {
  return fmodf(target-current+540.0f,360.0f)-180.0f;
}
static uint32_t bh_scene_renders = 0;
static uint32_t bh_scene_render_ms = 0;
static float bh_sx[520], bh_sy[520];
static int bh_xint[520];

static inline uint16_t bh_565_store(uint32_t rgb) {
  uint16_t c = (uint16_t)(((rgb >> 8) & 0xF800u) | ((rgb >> 5) & 0x07E0u) | ((rgb >> 3) & 0x001Fu));
  return __builtin_bswap16(c);
}

static void bikehud_draw_begin() {
  if (!bh_scene) bh_scene = (uint16_t *)heap_caps_malloc(BH_S * BH_S * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  LOG("bikehud: scene buffer %s\n", bh_scene ? "ok" : "FAILED");
}

// ---- scene primitives (single-threaded, called from bike_update) ----
static inline void bh_px(int x, int y, uint16_t c) {
  if ((unsigned)x < (unsigned)BH_S && (unsigned)y < (unsigned)BH_S) bh_scene[y * BH_S + x] = c;
}
static void bh_span(int x0, int x1, int y, uint16_t c) {
  if (y < 0 || y >= BH_S) return;
  if (x0 < 0) x0 = 0;
  if (x1 >= BH_S) x1 = BH_S - 1;
  if (x0 > x1) return;
  uint16_t *p = bh_scene + y * BH_S + x0;
  uint16_t *e = bh_scene + y * BH_S + x1 + 1;
  if ((uintptr_t)p & 2) *p++ = c;  // align to 32-bit
  const uint32_t cc = (uint32_t)c | ((uint32_t)c << 16);
  uint32_t *q = (uint32_t *)p;
  int n = (int)(e - p) >> 1;
  while (n-- > 0) *q++ = cc;
  if ((uint16_t *)q < e) *(uint16_t *)q = c;
}
static void bh_fill_rect(int x0, int y0, int x1, int y1, uint16_t c) {
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 >= BH_S) x1 = BH_S - 1;
  if (y1 >= BH_S) y1 = BH_S - 1;
  for (int y = y0; y <= y1; y++) bh_span(x0, x1, y, c);
}
static void bh_fill_circle(float cx, float cy, float r, uint16_t c) {
  int x0 = (int)floorf(cx - r), x1 = (int)ceilf(cx + r), y0 = (int)floorf(cy - r), y1 = (int)ceilf(cy + r);
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 >= BH_S) x1 = BH_S - 1;
  if (y1 >= BH_S) y1 = BH_S - 1;
  float r2 = r * r;
  for (int y = y0; y <= y1; y++) {
    float dy = y + 0.5f - cy;
    if (dy * dy > r2) continue;
    float hw = sqrtf(r2 - dy * dy);
    int xa = (int)ceilf(cx - hw - 0.5f), xb = (int)floorf(cx + hw - 0.5f);
    bh_span(xa, xb, y, c);
  }
}
static void bh_fill_poly(const float *xs, const float *ys, int n, uint16_t c) {
  if (n < 3) return;
  float miny = ys[0], maxy = ys[0];
  for (int i = 1; i < n; i++) {
    if (ys[i] < miny) miny = ys[i];
    if (ys[i] > maxy) maxy = ys[i];
  }
  int ya = (int)floorf(miny), yb = (int)ceilf(maxy);
  if (ya < 0) ya = 0;
  if (yb >= BH_S) yb = BH_S - 1;
  for (int y = ya; y <= yb; y++) {
    float yc = y + 0.5f;
    int k = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) {
      float yi = ys[i], yj = ys[j];
      if ((yi <= yc && yj > yc) || (yj <= yc && yi > yc)) {
        if (k < 520) {
          float x = xs[i] + (yc - yi) * (xs[j] - xs[i]) / (yj - yi);
          bh_xint[k++] = (int)lroundf(x - 0.5f);
        }
      }
    }
    if (k < 2) continue;
    for (int i = 1; i < k; i++) {  // insertion sort, k is small
      int v = bh_xint[i], j = i - 1;
      while (j >= 0 && bh_xint[j] > v) { bh_xint[j + 1] = bh_xint[j]; j--; }
      bh_xint[j + 1] = v;
    }
    for (int i = 0; i + 1 < k; i += 2) bh_span(bh_xint[i], bh_xint[i + 1], y, c);
  }
}
static void bh_draw_seg(float x0, float y0, float x1, float y1, float w, uint16_t c) {
  // Thick line with round caps rasterised row by row (capsule cross-section = interval per scanline) so every
  // write is part of a horizontal run in PSRAM (cache friendly). O(rows * constant) per segment.
  float hw = w * 0.5f;
  if (hw < 0.85f) hw = 0.85f;
  float dx = x1 - x0, dy = y1 - y0;
  const float len = sqrtf(dx * dx + dy * dy);
  const float L2 = dx * dx + dy * dy;
  const float hw2 = hw * hw;
  int ya = (int)floorf(fminf(y0, y1) - hw), yb = (int)ceilf(fmaxf(y0, y1) + hw);
  if (yb < 0 || ya >= BH_S) return;
  if (ya < 0) ya = 0;
  if (yb >= BH_S - 1) yb = BH_S - 1;
  for (int y = ya; y <= yb; y++) {
    const float yc = y + 0.5f;
    float lo = 1e9f, hi = -1e9f;
    // round end caps
    float d = yc - y0;
    if (fabsf(d) <= hw) {
      const float h = sqrtf(hw2 - d * d);
      if (x0 - h < lo) lo = x0 - h;
      if (x0 + h > hi) hi = x0 + h;
    }
    d = yc - y1;
    if (fabsf(d) <= hw) {
      const float h = sqrtf(hw2 - d * d);
      if (x1 - h < lo) lo = x1 - h;
      if (x1 + h > hi) hi = x1 + h;
    }
    // band: |(x-x0)*dy - (yc-y0)*dx| <= hw*len and 0 <= (x-x0)*dx + (yc-y0)*dy <= L2
    if (len > 1e-4f) {
      bool ok = true;
      float blo = -1e9f, bhi = 1e9f;
      if (fabsf(dy) > 1e-4f) {
        const float c0 = (yc - y0) * dx;
        blo = (c0 - hw * len) / dy + x0;
        bhi = (c0 + hw * len) / dy + x0;
        if (blo > bhi) { float t = blo; blo = bhi; bhi = t; }
      } else if (fabsf(yc - y0) > hw) {
        ok = false;
      }
      if (ok) {
        const float base = (yc - y0) * dy;
        float tlo, thi;
        if (fabsf(dx) > 1e-4f) {
          tlo = (-base) / dx + x0;
          thi = (L2 - base) / dx + x0;
          if (tlo > thi) { float t = tlo; tlo = thi; thi = t; }
        } else {
          if (yc < fminf(y0, y1) || yc > fmaxf(y0, y1)) { ok = false; tlo = thi = 0; }
          else { tlo = -1e9f; thi = 1e9f; }
        }
        if (ok) {
          if (tlo > blo) blo = tlo;
          if (thi < bhi) bhi = thi;
          if (blo <= bhi) {
            if (blo < lo) lo = blo;
            if (bhi > hi) hi = bhi;
          }
        }
      }
    }
    if (hi < lo) continue;
    int xa = (int)ceilf(lo - 0.5f), xb = (int)floorf(hi - 0.5f);
    bh_span(xa, xb, y, c);
  }
}

// ---- terrain altitude sampling (for the climb page when the phone sends record 23) ----
static bool bikehud_altitude(float *out) {
  const BhGeom *g = selectedGeom();
  if (!g || !g->ok || !g->terrain_valid || !bikehud_nav_fresh()) return false;
  double kx = 111320.0 * cos(g->lat * 0.017453292519943295);
  float e = (float)((bh.lng - g->lng) * kx);
  float n = (float)((bh.lat - g->lat) * 110540.0);
  const int SIDE = 49;
  float gx = 24.0f + (e - g->terrain_e) / 64.0f;   // 49x49 grid, 64 m spacing, centre at index 24
  float gy = 24.0f + (n - g->terrain_n) / 64.0f;
  if (gx < 0 || gx > 48 || gy < 0 || gy > 48) return false;
  int ix = gx >= 47 ? 46 : (int)gx, iy = gy >= 47 ? 46 : (int)gy;
  float fx = gx - ix, fy = gy - iy;
  const int16_t *h = g->terrain;
  float a = h[iy * SIDE + ix] + (h[iy * SIDE + ix + 1] - h[iy * SIDE + ix]) * fx;
  float b = h[(iy + 1) * SIDE + ix] + (h[(iy + 1) * SIDE + ix + 1] - h[(iy + 1) * SIDE + ix]) * fx;
  *out = a + (b - a) * fy;
  return true;
}

// ---- scene renderer ----
static void bh_project_road(const BhRoad *r, float re, float rn, float cs, float sn, float ppm, float ox, float oy,
                            int *n_out, float *minx, float *maxx, float *miny, float *maxy) {
  const BhPt *p = selectedGeom()->pts + r->begin;
  int n = r->n;
  float xa = 1e9f, xb = -1e9f, ya = 1e9f, yb = -1e9f;
  for (int i = 0; i < n; i++) {
    float de = (float)p[i].e - re, dn = (float)p[i].n - rn;
    float sx = ox + (de * cs - dn * sn) * ppm;
    float sy = oy - (de * sn + dn * cs) * ppm;
    bh_sx[i] = sx; bh_sy[i] = sy;
    if (sx < xa) xa = sx;
    if (sx > xb) xb = sx;
    if (sy < ya) ya = sy;
    if (sy > yb) yb = sy;
  }
  *n_out = n; *minx = xa; *maxx = xb; *miny = ya; *maxy = yb;
}

static bool ride_night(){
  int theme=bh_set_get(BH_SET_THEME);
  if(theme) return theme==2;
  time_t now=time(nullptr); struct tm t; localtime_r(&now,&t);
  return now>=1735689600 && (t.tm_hour<6 || t.tm_hour>=19);
}
static bool bh_scene_render() {
  const BhGeom *g = selectedGeom();
  if (!bh_scene || !g || !g->ok) return false;
  uint32_t t0 = millis();
  const bool night = ride_night();
  const uint16_t cGround = bh_565_store(night ? 0x000000 : 0xEFF3F7), cBlock = bh_565_store(night ? 0x0B1524 : 0xE5EBEF), cPark = bh_565_store(night ? 0x0B2A20 : 0xB1E9BC),
                 cWood = bh_565_store(night ? 0x0D2E23 : 0x99D7A4), cGrass = bh_565_store(night ? 0x0B2A20 : 0xC5EDC4), cWater = bh_565_store(night ? 0x08243F : 0x9BD9FA),
                 cStream = bh_565_store(night ? 0x1E5A8A : 0x72C5F0), cBuilding = bh_565_store(night ? 0x16212F : 0xD3DCE4), cBuildEdge = bh_565_store(night ? 0x22324A : 0xC4CFDA),
                 cPath = bh_565_store(night ? 0x34445A : 0xC4CCCF), cMinor = bh_565_store(night ? 0x40516B : 0xFFFFFF), cMinorCase = bh_565_store(night ? 0x000000 : 0xA7B4C2),
                 cStreet = bh_565_store(night ? 0x58708E : 0xFFFFFF), cStreetCase = bh_565_store(night ? 0x0A1424 : 0x929FAF),
                 cMajor = bh_565_store(night ? 0x6C84A8 : 0xFFFFFF), cMajorCase = bh_565_store(night ? 0x101A2C : 0xBDCBD9),
                 cHighway = bh_565_store(night ? 0x8FB0D8 : 0xFFF9EA), cHighwayCase = bh_565_store(night ? 0x182742 : 0xE1CB9C),
                 cCycle = bh_565_store(night ? 0x2FAF7A : 0x37B579), cRail = bh_565_store(night ? 0x55606E : 0x829298),
                 cRoute = bh_565_store(opt.color ? 0x7B55FF : 0x00B879), cRouteCase = bh_565_store(night ? 0x072C78 : 0x007E52), cRouteCore = bh_565_store(opt.color ? 0xCCBEFF : 0x64F9B8),
                 cWalked = bh_565_store(night ? 0x637186 : 0xA3ADBA), cWalkedCase = bh_565_store(night ? 0x405066 : 0x8492A0),
                 cClimb = bh_565_store(night ? 0xFF9F1C : 0x00B879), cDescend = bh_565_store(night ? 0x24D15C : 0x00B879);

  for (int i = 0; i < BH_S * BH_S; i++) bh_scene[i] = cGround;

  const bool fresh = bikehud_nav_fresh();
  const float speed = fresh ? bh.speed_kmh : 0.0f;
  // Interpolate the shortest arc through north. Ignore jitter at a standstill.
  if (!bh_scene_valid || millis()-bh_scene_last_ms>3000u) bh_camera_angle=bh.bearing_deg;
  float delta = speed>=2 ? bh_heading_delta(bh.bearing_deg,bh_camera_angle) : 0;
  bh_camera_angle = fmodf(bh_camera_angle+360.0f+delta*(fabsf(delta)<2?1.0f:0.52f),360.0f);
  const float bearing = bh_camera_angle;
  const bool heading_up = bh_set_get(BH_SET_ORIENT) == 0;
  float s = bh_set_get(BH_SET_ZOOM) / 64.0f;
  if (bh_set_get(BH_SET_AUTOZOOM)) {
    float k = (speed - 10.0f) / 25.0f;
    k = k < 0 ? 0 : (k > 1 ? 1 : k);
    s *= 1.0f - 0.35f * k;
  }
  if(opt.junction){
    int m = bh.maneuver;
    if ((bh.flags & BH_FLAG_ROUTE) && m >= 2 && m <= 6 && bh.dist_turn_m < 150) {
      // Keep the upcoming junction below the header, even at maximum zoom.
      s = fminf(s * (1.0f+0.75f*(1.0f-bh.dist_turn_m/150.0f)), 154.0f / fmaxf(1.0f, (float)bh.dist_turn_m));
    }
  }
  if (s < 0.3f) s = 0.3f;
  if (s > 4.0f) s = 4.0f;
  if (!bh_disp_scale_init) { bh_disp_scale = s; bh_disp_scale_init = true; }
  else bh_disp_scale += (s - bh_disp_scale) * 0.35f;
  bh_camera_moving = fabsf(delta)>2 || fabsf(s-bh_disp_scale)>0.015f;
  const float mpp = 1.20f / bh_disp_scale;
  const float ppm = 1.0f / mpp;
  const float scale_ratio = bh_disp_scale;  // width scale

  float re = 0, rn = 0;
  if (fresh) {
    double kx = 111320.0 * cos(g->lat * 0.017453292519943295);
    re = (float)((bh.lng - g->lng) * kx);
    rn = (float)((bh.lat - g->lat) * 110540.0);
  }
  const float rot = heading_up ? bearing * 0.0174532925f : 0.0f;
  const float cs = cosf(rot), sn = sinf(rot);
  bh_camera_e=re; bh_camera_n=rn; bh_camera_cos=cs; bh_camera_sin=sn;
  const float ox = CX, oy = 285.0f;

  int n; float xa, xb, ya, yb;
  // ---- area fills ----
  const uint8_t area_cls[] = {BH_CLS_BLOCK, BH_CLS_GRASS, BH_CLS_PARK, BH_CLS_WOOD, BH_CLS_WATER, BH_CLS_BUILDING};
  const uint16_t area_col[] = {cBlock, cGrass, cPark, cWood, cWater, cBuilding};
  for (int a = 0; a < 6; a++) {
    for (int r = 0; r < g->nroad; r++) {
      const BhRoad *rd = &g->roads[r];
      if(!opt.buildings && rd->cls==BH_CLS_BUILDING)continue;
      if (rd->cls != area_cls[a] || rd->n < 3) continue;
      if ((int)rd->n > 520) continue;
      bh_project_road(rd, re, rn, cs, sn, ppm, ox, oy, &n, &xa, &xb, &ya, &yb);
      if (xb < 0 || xa >= BH_S || yb < 0 || ya >= BH_S) continue;
      bh_fill_poly(bh_sx, bh_sy, n, area_col[a]);

      if (rd->cls == BH_CLS_BUILDING && mpp < 1.6f && n >= 3) {
        // subtle edge outline on close zoom
        for (int i = 1; i < n; i++) bh_draw_seg(bh_sx[i - 1], bh_sy[i - 1], bh_sx[i], bh_sy[i], 1.6f, cBuildEdge);
      }
    }
  }
  // ---- line features ----
  struct LineLayer { uint8_t cls; float w; uint16_t c; };
  const float zf = scale_ratio;
  LineLayer base_lines[] = {
      {BH_CLS_STREAM, 2.2f, cStream},
      {BH_CLS_RAIL, 1.4f, cRail},
      {BH_CLS_PATH, mpp < 2.5f ? 1.6f : 0.0f, cPath},
      {BH_CLS_CYCLE, 2.2f, cCycle},
  };
  for (auto &L : base_lines) {
    if (L.w <= 0) continue;
    for (int r = 0; r < g->nroad; r++) {
      const BhRoad *rd = &g->roads[r];
      if (rd->cls != L.cls || rd->n < 2) continue;
      if ((int)rd->n > 520) continue;
      bh_project_road(rd, re, rn, cs, sn, ppm, ox, oy, &n, &xa, &xb, &ya, &yb);
      if (xb < -10 || xa > BH_S + 10 || yb < -10 || ya > BH_S + 10) continue;
      for (int i = 1; i < n; i++) bh_draw_seg(bh_sx[i - 1], bh_sy[i - 1], bh_sx[i], bh_sy[i], L.w, L.c);
    }
  }
  struct RoadLayer { uint8_t cls; float base; float minw; uint16_t fill; uint16_t cas; bool draw; };
  const float w_minor = fmaxf(2.4f, 2.0f * zf), w_street = fmaxf(3.2f, 3.4f * zf), w_major = fmaxf(4.5f, 5.6f * zf),
              w_hw = fmaxf(5.5f, 7.0f * zf);
  RoadLayer roads[] = {
      {BH_CLS_MINOR, 2.4f, 2.0f, cMinor, cMinorCase, mpp < 2.6f},
      {BH_CLS_STREET, 3.2f, 2.5f, cStreet, cStreetCase, true},
      {BH_CLS_MAJOR, 4.5f, 3.5f, cMajor, cMajorCase, true},
      {BH_CLS_HIGHWAY, 5.5f, 4.0f, cHighway, cHighwayCase, true},
  };
  // cases first, then fills (all roads of a kind together like the official renderer)
  for (int wi = 0; wi < 2; wi++) {
    for (auto &RL : roads) {
      if (!RL.draw) continue;
      float w = fmaxf(RL.minw, RL.base * zf) * 1.65f;
      if (wi == 0) w += 2.2f;
      for (int r = 0; r < g->nroad; r++) {
        const BhRoad *rd = &g->roads[r];
        if (rd->cls != RL.cls || rd->n < 2) continue;
        if ((int)rd->n > 520) continue;
        bh_project_road(rd, re, rn, cs, sn, ppm, ox, oy, &n, &xa, &xb, &ya, &yb);
        if (xb < -12 || xa > BH_S + 12 || yb < -12 || ya > BH_S + 12) continue;
        uint16_t c = wi == 0 ? RL.cas : RL.fill;
        for (int i = 1; i < n; i++) bh_draw_seg(bh_sx[i - 1], bh_sy[i - 1], bh_sx[i], bh_sy[i], w, c);
      }
    }
  }
  // ---- route (ahead / walked split at nearest point to the rider) ----
  int best_r = -1, best_k = 0;
  float best_t = 0.0f, best_d = 1e12f;
  for (int r = 0; r < g->nroad; r++) {
    const BhRoad *rd = &g->roads[r];
    if (rd->cls != BH_CLS_ROUTE && rd->cls != BH_CLS_CLIMB && rd->cls != BH_CLS_DESCEND) continue;
    for (int k = 1; k < rd->n; k++) {
      const BhPt *pa = &g->pts[rd->begin + k - 1], *pb = &g->pts[rd->begin + k];
      float abx = (float)(pb->e - pa->e), aby = (float)(pb->n - pa->n);
      float apx = re - (float)pa->e, apy = rn - (float)pa->n;
      float ab2 = abx * abx + aby * aby;
      float t = ab2 < 0.5f ? 0.0f : (apx * abx + apy * aby) / ab2;
      if (t < 0) t = 0;
      if (t > 1) t = 1;
      float ex = apx - abx * t, ey = apy - aby * t;
      float d = ex * ex + ey * ey;
      if (d < best_d) { best_d = d; best_r = r; best_k = k; best_t = t; }
    }
  }
  const float rw = fmaxf(9.0f, fminf(14.0f, 11.0f * zf));
  const bool erase_walked = bh_set_get(BH_SET_WALKED) != 0;
  if (best_r >= 0) {
    // split point in screen space
    const BhRoad *sr = &g->roads[best_r];
    const BhPt *pa = &g->pts[sr->begin + best_k - 1], *pb = &g->pts[sr->begin + best_k];
    float pe = (float)pa->e + (float)(pb->e - pa->e) * best_t, pn = (float)pa->n + (float)(pb->n - pa->n) * best_t;
    float sde = pe - re, sdn = pn - rn;
    float split_x = ox + (sde * cs - sdn * sn) * ppm, split_y = oy - (sde * sn + sdn * cs) * ppm;
    for (int pass = 0; pass < 4; pass++) {
      bool walked_pass = pass < 2;
      bool casing = (pass % 2) == 0;
      if (walked_pass && erase_walked) continue;
      for (int r = 0; r < g->nroad; r++) {
        const BhRoad *rd = &g->roads[r];
        if (rd->cls != BH_CLS_ROUTE && rd->cls != BH_CLS_CLIMB && rd->cls != BH_CLS_DESCEND) continue;
        if ((int)rd->n > 520) continue;
        bh_project_road(rd, re, rn, cs, sn, ppm, ox, oy, &n, &xa, &xb, &ya, &yb);
        if (xb < -20 || xa > BH_S + 20 || yb < -20 || ya > BH_S + 20) continue;
        for (int k = 1; k < rd->n; k++) {
          bool before = (r < best_r) || (r == best_r && k < best_k);
          bool at = (r == best_r && k == best_k);
          float ax = bh_sx[k - 1], ay = bh_sy[k - 1], bx = bh_sx[k], by = bh_sy[k];
          if (at) {
            if (walked_pass) { bx = split_x; by = split_y; }
            else { ax = split_x; ay = split_y; }
          } else if (before != walked_pass) continue;
          if (walked_pass) {
            bh_draw_seg(ax, ay, bx, by, casing ? rw + 2.5f : rw * 0.8f, casing ? cWalkedCase : cWalked);
          } else if (casing) {
            bh_draw_seg(ax, ay, bx, by, rw + 3.0f, cRouteCase);
          } else {
            uint16_t fill = rd->cls == BH_CLS_CLIMB ? cClimb : (rd->cls == BH_CLS_DESCEND ? cDescend : cRoute);
            bh_draw_seg(ax, ay, bx, by, rw, fill);

          }
        }
      }
    }
  } else {
    // no route in this frame: draw any route-class ribbons as plain route
    for (int r = 0; r < g->nroad; r++) {
      const BhRoad *rd = &g->roads[r];
      if (rd->cls != BH_CLS_ROUTE && rd->cls != BH_CLS_CLIMB && rd->cls != BH_CLS_DESCEND) continue;
      if ((int)rd->n > 520) continue;
      bh_project_road(rd, re, rn, cs, sn, ppm, ox, oy, &n, &xa, &xb, &ya, &yb);
      if (xb < -20 || xa > BH_S + 20 || yb < -20 || ya > BH_S + 20) continue;
      uint16_t fill = rd->cls == BH_CLS_CLIMB ? cClimb : (rd->cls == BH_CLS_DESCEND ? cDescend : cRoute);
      for (int i = 1; i < n; i++) {
        bh_draw_seg(bh_sx[i - 1], bh_sy[i - 1], bh_sx[i], bh_sy[i], rw + 3.0f, cRouteCase);
        bh_draw_seg(bh_sx[i - 1], bh_sy[i - 1], bh_sx[i], bh_sy[i], rw, fill);
      }
    }
  }
  // ---- POI markers ----
  if (bh_set_get(BH_SET_CLEAN) == 0) {
    for (int i = 0; i < g->npoi; i++) {
      const BhPoi *p = &g->pois[i];
      if (mpp > 2.4f && p->type != BH_POI_LIGHT && p->type != BH_POI_CAMERA && p->type != BH_POI_LIMIT) continue;
      float de = (float)p->e - re, dn = (float)p->n - rn;
      float px = ox + (de * cs - dn * sn) * ppm, py = oy - (de * sn + dn * cs) * ppm;
      if (px < -12 || px > BH_S + 12 || py < -12 || py > BH_S + 12) continue;
      if (p->type!=BH_POI_LIGHT && p->type!=BH_POI_CAMERA && p->type!=BH_POI_LIMIT) continue;
      switch (p->type) {
        case BH_POI_LIGHT: {
          // A fixed three-lamp symbol marks a junction, not a live signal phase.
          px+=13;
          bh_draw_seg(px,py-7,px,py+7,11,bh_565_store(0x152135));
          bh_fill_circle(px,py-7,3,bh_565_store(0xFF433A));
          bh_fill_circle(px,py,3,bh_565_store(0xFFC500));
          bh_fill_circle(px,py+7,3,bh_565_store(0x28D56B));
          break;
        }
        case BH_POI_CAMERA: bh_fill_circle(px, py, 5.0f, bh_565_store(0xFF9F1C)); bh_fill_circle(px, py, 2.6f, bh_565_store(0x070C18)); break;
        case BH_POI_LIMIT:
          bh_fill_circle(px, py, 8.0f, bh_565_store(0xE5382E));
          bh_fill_circle(px, py, 5.6f, bh_565_store(0xFFFFFF));
          break;
        default: break;
      }
    }
  }
  // The live marker is drawn last, over both route layers.
  bh_scene_renders++;
  bh_scene_render_ms = millis() - t0;
  return true;
}

// ---- scene scheduling (called from bike_update when the map page is visible) ----
static uint32_t bh_scene_hash() {
  uint32_t h = selectedVersion() * 2654435761u;
  h = h * 31 + (uint32_t)bh_set_get(BH_SET_ORIENT);
  h = h * 31 + (uint32_t)bh_set_get(BH_SET_ZOOM);
  h = h * 31 + opt.color*4+opt.junction*2+opt.buildings;
  h = h * 31 + (uint32_t)bh_set_get(BH_SET_AUTOZOOM);
  h = h * 31 + (uint32_t)bh_set_get(BH_SET_RING);
  h = h * 31 + (uint32_t)bh_set_get(BH_SET_CLEAN);
  h = h * 31 + (uint32_t)bh_set_get(BH_SET_WALKED);
  h = h * 31 + (uint32_t)bh_set_get(BH_SET_NAMES);
  h = h * 31 + ride_night();
  if (bikehud_nav_fresh()) {
    h = h * 31 + (uint32_t)(int32_t)(bh.lat * 1e6);
    h = h * 31 + (uint32_t)(int32_t)(bh.lng * 1e6);
    h = h * 31 + (uint32_t)(int)(bh.bearing_deg * 4);
    h = h * 31 + (uint32_t)(int)(bh.speed_kmh * 4);
    h = h * 31 + bh.maneuver;
    h = h * 31 + (bh.dist_turn_m / 20);
    h = h * 31 + bh.flags;
  } else {
    h = h * 31 + 0x9e3779b9u;
  }
  return h;
}

static void bikehud_scene_tick() {
  if (!bh_scene || !selectedMap()) return;
  uint32_t h = bh_scene_hash();
  uint32_t now = millis();
  bool map_changed = (selectedVersion() != bh_scene_ver);
  if (!map_changed && bh_scene_valid && !bh_camera_moving && h == bh_scene_sig) return;
  if (!map_changed && bh_scene_valid && (uint32_t)(now - bh_scene_last_ms) < 200u) return;
  if (bh_scene_render()) {
    bh_scene_ver = selectedVersion();
    bh_scene_sig = h;
    bh_scene_last_ms = millis();
    bh_scene_valid = true;
  }
}

// ---- band blit (called from draw on both cores) ----
static void bikehud_scene_blit() {
  if (!bh_scene || !bh_scene_valid) return;
  int ya = hb.y < 0 ? 0 : hb.y;
  int yb = hb.y + hb.rows - 1;
  if (yb >= BH_S) yb = BH_S - 1;
  int xa = hb.x0 < 0 ? 0 : hb.x0;
  int xb = hb.x1 >= BH_S ? BH_S - 1 : hb.x1;
  if (xa > xb) return;
  for (int y = ya; y <= yb; y++) {
    uint16_t *dst = halo_row(y);
    const uint16_t *src = bh_scene + y * BH_S;
    for (int x = xa; x <= xb; x++) dst[x] = src[x];
  }
}

// ---- Garmin-style Chinese overlays over the vector map (Halo primitives) ----
static void bh_overlay_project(const BhGeom *g, int16_t e, int16_t n, float *sx, float *sy) {
  const float ppm=bh_disp_scale/1.20f;
  const float cs=bh_camera_cos, sn=bh_camera_sin;
  const float de=e-bh_camera_e, dn=n-bh_camera_n;
  *sx = CX + (de * cs - dn * sn) * ppm;
  *sy = 285.0f - (de * sn + dn * cs) * ppm;
}

static void bh_draw_labels(const BhGeom *g) {
  if (!g || !g->ok || bh_set_get(BH_SET_NAMES) == 0) return;
  const float mpp = 1.20f / (bh_disp_scale > 0.05f ? bh_disp_scale : 1.0f);
  if (mpp > 2.6f) return;  // too far out: keep the map calm
  float boxes[12][4];
  int nb = 0;
  for (int i = 0; i < g->nlabel && nb < 12; i++) {
    const BhLabel *l = &g->labels[i];
    if (!l->name[0]) continue;
    float sx, sy;
    bh_overlay_project(g, l->e, l->n, &sx, &sy);
    if (sx < 70 || sx > 396 || sy < 184 || sy > 394) continue;                 // stay inside the round safe area
    if (fabsf(sx - CX) < 52 && fabsf(sy - 285.0f) < 64) continue;              // rider marker / bubble zone
    const int tw = halo_text_width(cn16, l->name);
    const float x0 = sx - tw * 0.5f - 5, x1 = sx + tw * 0.5f + 5, y0 = sy - 11, y1 = sy + 11;
    // Keep labels clear of the route and the circular edge.
    const float dx = fabsf(sx-CX) + 5 + tw*0.5f, dy = fabsf(sy-CY)+11;
    if (dx*dx+dy*dy > 226*226 || (sx < CX+32+tw/2 && sx > CX-32-tw/2)) continue;
    bool clash = false;
    for (int k = 0; k < nb; k++) {
      if (!(x1 < boxes[k][0] || x0 > boxes[k][2] || y1 < boxes[k][1] || y0 > boxes[k][3])) { clash = true; break; }
    }
    if (clash) continue;
    boxes[nb][0] = x0; boxes[nb][1] = y0; boxes[nb][2] = x1; boxes[nb][3] = y1; nb++;
    halo_rrect(x0, y0, x1, y1, 6, 0x0A1220, 0.80f);
    halo_text(cn16, l->name, sx, sy - 10, 0xD6E4F5, 1, 1, 1, 0, -1);
  }
}

// Header coordinates use the 466-unit Halo canvas. Map has no controls over the route.
static bool bh_lost_route() { return (bh.flags & (BH_FLAG_OFFROUTE | BH_FLAG_REROUTE)) != 0; }
static bool bh_at_goal() {
  return !bh_lost_route() && (bh.flags & BH_FLAG_ROUTE) && bh.maneuver == 7 && bh.remain_m <= 5;
}
static bool bh_close_turn() {
  return !bh_lost_route() && (bh.flags & BH_FLAG_ROUTE) && bh.maneuver >= 2 &&
         bh.maneuver <= 6 && bh.dist_turn_m <= 100;
}
static void bh_arrival(char *out, size_t size) {
  if (bh.clock_min >= 1440 || bh.eta_min == BH_NONE16) { snprintf(out,size,"--:--"); return; }
  unsigned t = (bh.clock_min + bh.eta_min) % 1440;
  snprintf(out,size,"%02u:%02u",t/60,t%60);
}
struct BikeGlyph { uint16_t code; uint32_t offset; uint8_t w,h; int8_t x,y; uint8_t advance; };
#include "bike_ink.h"
struct BikeFace { int size,count; const BikeGlyph *glyphs; const uint8_t *ink; unsigned packed,raw; };
#define BIKE_FACE(N) {N, int(sizeof(glyph##N)/sizeof(BikeGlyph)), glyph##N, ink##N,sizeof(ink##N),raw##N}
static BikeFace bike_faces[]={BIKE_FACE(94),BIKE_FACE(38),BIKE_FACE(29),BIKE_FACE(22),BIKE_FACE(17)};
#undef BIKE_FACE
static void unpackRideFonts(){
  for(auto &face:bike_faces){
    auto buf=(uint8_t*)ps_malloc(face.raw);
    if(!buf || tinfl_decompress_mem_to_mem(buf,face.raw,face.ink,face.packed,TINFL_FLAG_PARSE_ZLIB_HEADER)!=face.raw){
      free(buf);face.count=0;
    }else face.ink=buf;
  }
}
// Inverse of the ST77916 driver's floor(physical * 466 / 360) sampling.
// Duplicate coverage into skipped logical pixels to tolerate band boundary clamping.
static inline int bike_phys(int v){return (v*360+465)/466;}
static bool bike_ink_text(const char* str,float x,float mid,float width,float target,uint32_t rgb) {
  if (HALO_W!=466 || HALO_H!=466) return false;
  if(mid+target<hb.y || mid-target>=hb.y+hb.rows) return true;
  uint16_t codes[48]; int n=0;
  for(const uint8_t* t=(const uint8_t*)str;*t;){
    if(n>=48) return false;
    unsigned c=*t++;
    if(c>=128){
      if(c<224 || c>=240 || (t[0]&192)!=128 || (t[1]&192)!=128) return false;
      c=((c&15)<<12)|((t[0]&63)<<6)|(t[1]&63); t+=2;
    }
    codes[n++]=c;
  }
  const BikeGlyph *gs[48];
  for(const BikeFace &face:bike_faces){
    if(target>100 && face.size<94)return false;
    if(face.size>target*360/466*1.17f && face.size>17) continue;
    int total=0;
    for(int k=0;k<n;k++){
      int lo=0,hi=face.count;
      while(lo<hi){int j=(lo+hi)/2;if(face.glyphs[j].code<codes[k])lo=j+1;else hi=j;}
      if(lo==face.count || face.glyphs[lo].code!=codes[k]){total=9999;break;}
      gs[k]=face.glyphs+lo; total+=gs[k]->advance;
    }
    if(total>width*360/466)continue;
    int pen=lroundf(x*360/466-total*0.5f);
    const int base=lroundf(mid*360/466+face.size*0.37f);
    for(int k=0;k<n;k++){
      const BikeGlyph &g=*gs[k];
      const int left=pen+g.x,top=base+g.y; pen+=g.advance;
      const int x0=max((int)hb.x0,left*466/360-1),x1=min((int)hb.x1,(left+g.w)*466/360+1);
      for(int row=hb.y;row<hb.y+hb.rows;row++){
        int iy=bike_phys(row)-top;
        if(iy<0 || iy>=g.h) continue;
        const uint8_t *line=face.ink+g.offset+iy*((g.w+1)/2);
        uint16_t *dst=halo_row(row);
        for(int col=x0;col<=x1;col++){
          int ix=bike_phys(col)-left;
          if(ix<0 || ix>=g.w)continue;
          int alpha=(line[ix/2]>>((ix&1)?0:4))&15;
          if(alpha==15)dst[col]=halo_565(rgb);
          else if(alpha)halo_blend(dst+col,(rgb>>19)&31,(rgb>>10)&63,(rgb>>3)&31,alpha*17);
        }
      }
    }
    return true;
  }
  return false;
}
static void bh_caption(const char *str, float x, float y, float width, float scale, uint32_t color, uint32_t bg) {
  if(bike_ink_text(str,x,y+scale*10,width,scale*17,color))return;
  int w = halo_text_width(cn16,str);
  if (w > 0) halo_text(cn16,str,x,y,color,1,1,fminf(scale,width/w),0,bg);
}
// Arrow strokes in screen space, independent of map rotation.
static void bh_arrow(int m, uint32_t color) {
  const int d = (m==2 || m==4 || m==6) ? -1 : 1;
  const float x = 156, y = 82;
  auto stroke = [&](int a,int b,int c,int e) {
    int steps = (abs(c-a)+abs(e-b))/3+1;
    for (int i=0;i<=steps;i++) halo_circle(x+d*(a+(c-a)*i/(float)steps),y+b+(e-b)*i/(float)steps,4,color,1);
  };
  if (m==6) {
    stroke(-14,17,-14,-6); stroke(-14,-6,-6,-15); stroke(-6,-15,7,-15);
    stroke(7,-15,14,-6); stroke(14,-6,14,14); stroke(5,5,14,14); stroke(23,5,14,14);
  } else if (m==2 || m==3) {
    stroke(-15,17,-15,-6); stroke(-15,-6,18,-6); stroke(7,-17,18,-6); stroke(7,5,18,-6);
  } else if (m==4 || m==5) {
    stroke(-12,17,-12,6); stroke(-12,6,12,-18); stroke(-3,-18,12,-18); stroke(12,-3,12,-18);
  } else {
    stroke(0,17,0,-17); stroke(-12,-5,0,-17); stroke(12,-5,0,-17);
  }
}
static void bikehud_scene_overlay() {
  const bool live = bikehud_nav_fresh();
  const bool route = live && (bh.flags & BH_FLAG_ROUTE);
  const bool lost = live && bh_lost_route(), done = live && bh_at_goal();
  const uint32_t bg = lost ? 0x451020 : done ? 0x063827 : 0x000000;
  const uint32_t fg = live && bh_close_turn() ? 0xFFD328 : 0xFFFFFF;
  if(!live && !bh_scene_valid)halo_rect(0,0,465,465,0x091222);
  if (live && bh_scene_valid && bh_scene_ver==selectedVersion() && selectedMap()) bh_draw_labels(selectedGeom());
  halo_rect(0,0,465,136,bg);
  char title[48] = {}, sub[48] = {}, speed[24]="-- km/h", left[24]="-- km", eta[16]="--:--";
  bool arrow = false;
  if (!live) {
    snprintf(title,sizeof(title),"%s",bikehud_connected() ? "等待手机定位" : "等待蓝牙连接");
    strcpy(sub,"地图未更新");
  } else if (lost) {
    strcpy(title,"已偏航");
    strcpy(sub,(bh.flags & BH_FLAG_REROUTE) ? "正在重新规划" : "请返回路线");
  } else if (done) {
    strcpy(title,"已到达"); strcpy(sub,"骑行终点");
  } else if (route) {
    arrow = bh.maneuver>=1 && bh.maneuver<=6;
    if (bh.dist_turn_m>=1000) snprintf(title,sizeof(title),"%.1f km",bh.dist_turn_m/1000.0);
    else snprintf(title,sizeof(title),"%u m",(unsigned)bh.dist_turn_m);
    snprintf(sub,sizeof(sub),"%s",bh.maneuver==7 ? "距离终点" : (arrow ? bikehud_maneuver_cn(bh.maneuver) : "沿路线行驶"));
  } else { strcpy(title,"自由骑行"); strcpy(sub,"无需目的地"); }
  if (live) snprintf(speed,sizeof(speed),"%.0f km/h",(double)bh.speed_kmh);
  if (route && !lost) {
    if (bh.remain_m>=1000) snprintf(left,sizeof(left),"%.1f km",bh.remain_m/1000.0);
    else snprintf(left,sizeof(left),"%u m",(unsigned)bh.remain_m);
    bh_arrival(eta,sizeof(eta));
  }
  if (arrow) bh_arrow(bh.maneuver,0x50FF36);
  if (done && bh_scene_valid) {
    halo_rect(231,285,234,334,0x122541);
    for (int r=0;r<3;r++) for (int c=0;c<5;c++)
      halo_rect(235+c*8,285+r*8,242+c*8,292+r*8,(r+c)%2?0xFFFFFF:0x122541);
  }
  bh_caption(title,arrow?266:CX,36,arrow?150:228,2.2f,fg,bg);
  bh_caption(sub,arrow?266:CX,84,arrow?178:290,arrow?1.95f:1.55f,arrow?0x50FF77:0xFFFFFF,bg);
  uint32_t paper=0xFAFCFF, ink=0x101721;
  halo_rect(0,344,465,465,paper);
  halo_rect(0,342,465,344,0x00BB72);
  if(live && gpsSpeed)snprintf(speed,sizeof(speed),"%.1f km/h",bh.speed_kmh);
  else strcpy(speed,"-- km/h");
  if(route && !lost && !gpsSpeed){bh_caption(left,CX,366,238,1.9f,ink,paper);}
  else if(route && !lost){
    halo_rect(232,355,233,415,0x95A1AA);
    bh_caption("实时速度",153,350,141,1.25f,ink,paper);
    bh_caption("剩余距离",313,350,141,1.25f,ink,paper);
    bh_caption(speed,158,379,141,1.8f,ink,paper);
    bh_caption(left,308,379,141,1.8f,ink,paper);
  }else if(live && gpsSpeed){
    bh_caption("实时速度",CX,350,194,1.3f,ink,paper);
    bh_caption(speed,CX,379,232,2.1f,ink,paper);
  }else if(!live){
    bh_caption(bikehud_connected()?"请前往开阔处":"请打开 BikeHud",CX,367,254,1.5f,ink,paper);
  }
  if(live && !bh_scene_valid && route && aheadCount<2 && !done){
    bh_caption("等待路线数据",CX,177,260,1.4f,ride_night()?0xFFFFFF:0x192941,paper);
  }
}
