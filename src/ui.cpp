// Faces, ported from the browser preview (courtside_preview.html).
// Coordinates are in the 240 x 240 screen space; y values are text baselines.
#include "ui.h"
#include <Arduino.h>
#include <sys/time.h>
#include <cmath>
#include <cstring>
#include "config.h"
#include "display.h"
#include "parse.h"
#include "net.h"
#include "fonts/fonts.h"

// ---------- colours (same as the preview) ----------
namespace C {
  const uint32_t ink = 0xF2F4F7, dim = 0x8B95A5, faint = 0x262C36, ball = 0xDDF23A,
                 ppa = 0x3E7DF2, mlp = 0x22C38E, f1 = 0xF23B2F, live = 0xFF5A47, dark = 0x05070A;
}
static const char* WD[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
static const char* MON[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
static const char* DOT = "\xC2\xB7";           // ·

static AppData* D;
static UiState* S;
static lv_layer_t layer;
static lv_layer_t* L = &layer;

// ---------- drawing primitives ----------
enum Align { CENTER, LEFT, RIGHT };

static int textW(const char* s, const lv_font_t* f, int sp = 0) {
  return lv_text_get_width(s, strlen(s), f, sp);
}
static void text(const char* s, int x, int y, const lv_font_t* f, uint32_t col,
                 Align al = CENTER, int sp = 0, lv_opa_t opa = LV_OPA_COVER) {
  lv_draw_label_dsc_t d;
  lv_draw_label_dsc_init(&d);
  d.text = s; d.text_local = 1; d.font = f; d.color = lv_color_hex(col);
  d.opa = opa; d.letter_space = sp; d.align = LV_TEXT_ALIGN_LEFT; d.flag = LV_TEXT_FLAG_EXPAND;
  const int w = textW(s, f, sp) + 2;
  const int top = y - (f->line_height - f->base_line);
  lv_area_t a;
  a.x1 = al == CENTER ? x - w / 2 : al == LEFT ? x : x - w;
  a.x2 = a.x1 + w; a.y1 = top; a.y2 = top + f->line_height;
  lv_draw_label(L, &d, &a);
}
static void text(const std::string& s, int x, int y, const lv_font_t* f, uint32_t col,
                 Align al = CENTER, int sp = 0, lv_opa_t opa = LV_OPA_COVER) {
  text(s.c_str(), x, y, f, col, al, sp, opa);
}
// Text wider than `max` px scrolls sideways inside a box `max` px wide (a
// marquee) instead of being cut off: it holds still for a moment, slides left
// until a second copy has come round to the start, then holds again.
static uint32_t faceSince = 0;      // when the current face came up; scrolling restarts from here
static bool scrolling = false;      // something scrolled this frame, so draw faster
static const int SCROLL_GAP = 28, SCROLL_PX_S = 32, SCROLL_HOLD_MS = 1800;
static void marquee(const std::string& s, int x, int y, const lv_font_t* f, uint32_t col, int max,
                    Align al = CENTER, int sp = 0, lv_opa_t opa = LV_OPA_COVER) {
  const int w = textW(s.c_str(), f, sp);
  if (w <= max) return text(s, x, y, f, col, al, sp, opa);
  scrolling = true;
  const int x1 = al == CENTER ? x - max / 2 : al == LEFT ? x : x - max;
  const int lap = w + SCROLL_GAP;
  const uint32_t moveMs = (uint32_t)lap * 1000 / SCROLL_PX_S, t = (millis() - faceSince) % (SCROLL_HOLD_MS + moveMs);
  const int off = t < SCROLL_HOLD_MS ? 0 : (int)((t - SCROLL_HOLD_MS) * SCROLL_PX_S / 1000);
  const lv_area_t saved = L->_clip_area;
  const int top = y - (f->line_height - f->base_line);
  lv_area_t box = {x1, top - 2, x1 + max - 1, top + f->line_height + 2};
  box.x1 = std::max(box.x1, saved.x1); box.y1 = std::max(box.y1, saved.y1);
  box.x2 = std::min(box.x2, saved.x2); box.y2 = std::min(box.y2, saved.y2);
  if (box.x1 > box.x2 || box.y1 > box.y2) return;
  L->_clip_area = box;
  text(s, x1 - off, y, f, col, LEFT, sp, opa);
  if (off > lap - max) text(s, x1 - off + lap, y, f, col, LEFT, sp, opa);
  L->_clip_area = saved;
}
static void rect(int x, int y, int w, int h, uint32_t col, int radius = 0, lv_opa_t opa = LV_OPA_COVER) {
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = lv_color_hex(col); d.bg_opa = opa; d.radius = radius;
  lv_area_t a = {x, y, x + w - 1, y + h - 1};
  lv_draw_rect(L, &d, &a);
}
static void dot(int cx, int cy, int r, uint32_t col, lv_opa_t opa = LV_OPA_COVER) {
  rect(cx - r, cy - r, 2 * r + 1, 2 * r + 1, col, LV_RADIUS_CIRCLE, opa);
}
static void line(float x1, float y1, float x2, float y2, uint32_t col, int w, bool round = true, lv_opa_t opa = LV_OPA_COVER) {
  lv_draw_line_dsc_t d;
  lv_draw_line_dsc_init(&d);
  d.p1.x = x1; d.p1.y = y1; d.p2.x = x2; d.p2.y = y2;
  d.color = lv_color_hex(col); d.width = w; d.opa = opa;
  d.round_start = round; d.round_end = round;
  lv_draw_line(L, &d);
}
// arc around the screen centre; angles in degrees, 0 = right, clockwise; r = centre of the stroke
static void arcDeg(int r, int a0, int a1, uint32_t col, int w, int cx = 120, int cy = 120) {
  lv_draw_arc_dsc_t d;
  lv_draw_arc_dsc_init(&d);
  d.center.x = cx; d.center.y = cy; d.radius = r + w / 2; d.width = w;
  d.start_angle = a0; d.end_angle = a1; d.color = lv_color_hex(col); d.rounded = 1;
  lv_draw_arc(L, &d);
}
// progress ring from 12 o'clock
static void ring(int r, float frac, uint32_t col, int w) {
  arcDeg(r, 0, 360, C::faint, w);
  if (frac > 0.003f) {
    if (frac >= 0.999f) { arcDeg(r, 0, 360, col, w); return; }   // 270->270 would draw nothing
    int end = 270 + (int)lroundf(frac * 360);
    arcDeg(r, 270, end > 360 ? end - 360 : end, col, w);
  }
}
// Photos are blended straight into the canvas pixels after the layer has been
// drawn (no LVGL image decoder needed). The face queues one here; drawFrame
// holds the shared_ptr until it has been copied, so the pixels can't be freed.
static std::shared_ptr<const DriverPhoto> pendingPhoto;
static int photoX = 0, photoY = 0;
static void blitPhoto(lv_obj_t* cv, const DriverPhoto& p, int x0, int y0) {
  lv_draw_buf_t* db = lv_canvas_get_draw_buf(cv);
  uint8_t* base = (uint8_t*)db->data;
  const uint32_t stride = db->header.stride;
  const uint16_t* rgb = (const uint16_t*)p.px.data();
  const uint8_t* alpha = p.px.data() + (size_t)p.w * p.h * 2;
  for (int y = 0; y < p.h; y++) {
    int sy = y0 + y;
    if (sy < 0 || sy >= (int)db->header.h) continue;
    uint16_t* row = (uint16_t*)(base + sy * stride);
    for (int x = 0; x < p.w; x++) {
      int sx = x0 + x;
      uint8_t a = alpha[y * p.w + x];
      if (!a || sx < 0 || sx >= (int)db->header.w) continue;
      uint16_t s = rgb[y * p.w + x];
      if (a == 255) { row[sx] = s; continue; }
      uint16_t d = row[sx];
      int r = (((s >> 11) & 31) * a + ((d >> 11) & 31) * (255 - a)) / 255;
      int g = (((s >> 5) & 63) * a + ((d >> 5) & 63) * (255 - a)) / 255;
      int b = ((s & 31) * a + (d & 31) * (255 - a)) / 255;
      row[sx] = (uint16_t)((r << 11) | (g << 5) | b);
    }
  }
}

static int halfChord(int y) { int dy = y - 120; return (int)sqrtf((float)std::max(0, 120 * 120 - dy * dy)); }

// a row of differently styled pieces, centred; a piece with max > 0 scrolls if wider than that
struct Run {
  std::string s; const lv_font_t* f; uint32_t col; int sp; int max;
  Run(std::string s, const lv_font_t* f, uint32_t col, int sp, int max = 0) : s(std::move(s)), f(f), col(col), sp(sp), max(max) {}
  int width() const { int w = textW(s.c_str(), f, sp); return max > 0 && w > max ? max : w; }
};
static void runs(int y, std::initializer_list<Run> items, int gap = 6) {
  int total = 0, n = 0;
  for (auto& r : items) { total += r.width(); n++; }
  int x = 120 - (total + gap * (n - 1)) / 2;
  for (auto& r : items) {
    if (r.max > 0) marquee(r.s, x, y, r.f, r.col, r.max, LEFT, r.sp); else text(r.s, x, y, r.f, r.col, LEFT, r.sp);
    x += r.width() + gap;
  }
}
static void pill(int cx, int cy, const char* s, uint32_t col) {
  const int w = textW(s, &f_b7_11, 2) + 20, h = 20;
  rect(cx - w / 2, cy - h / 2, w, h, col, h / 2);
  text(s, cx + 1, cy + 4, &f_b7_11, C::dark, CENTER, 2);
}

// ---------- time ----------
static int64_t nowMs() { struct timeval tv; gettimeofday(&tv, nullptr); return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000; }
static struct tm localTm(time_t t) { struct tm r; localtime_r(&t, &r); return r; }
static std::string fmt(const char* f, ...) {
  char b[96]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); return b;
}
static lv_opa_t pulse(int64_t ms) { return (lv_opa_t)(255 * (0.55f + 0.45f * sinf(ms / 260.0f))); }
static std::string pts(float p) { return (p == floorf(p)) ? fmt("%d", (int)p) : fmt("%.1f", p); }
static uint32_t tourCol(const std::string& t) { return t == "PPA" ? C::ppa : C::mlp; }

// ---------- boot splash easing ----------
static float clamp01f(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static float easeOutCubic(float t) { t = clamp01f(t); float u = 1 - t; return 1 - u * u * u; }
static float easeOutBounce(float t) {
  t = clamp01f(t);
  if (t < 4 / 11.0f) return (121 * t * t) / 16.0f;
  if (t < 8 / 11.0f) return (363 / 40.0f * t * t) - (99 / 10.0f * t) + 17 / 5.0f;
  if (t < 9 / 10.0f) return (4356 / 361.0f * t * t) - (35442 / 1805.0f * t) + 16061 / 1805.0f;
  return (54 / 5.0f * t * t) - (513 / 25.0f * t) + 268 / 25.0f;
}
static lv_opa_t fadeIn(uint32_t e, uint32_t a, uint32_t b) {
  if (e <= a) return 0;
  if (e >= b) return LV_OPA_COVER;
  return (lv_opa_t)(255 * (e - a) / (b - a));
}

static std::vector<const PbEvent*> upcoming(time_t now) {
  std::vector<const PbEvent*> v;
  for (auto& e : D->events) if (e.end > now) v.push_back(&e);
  return v;
}
// whole calendar days from today (UK) to t
static int dayDiff(time_t now, time_t t) {
  struct tm a = localTm(now); a.tm_hour = a.tm_min = a.tm_sec = 0; a.tm_isdst = -1;
  return (int)floor(difftime(t, mktime(&a)) / 86400.0 + 0.01);
}
static std::string dateRange(time_t s, time_t eEx) {
  struct tm a = localTm(s), b = localTm(eEx - 43200);
  if (a.tm_mon == b.tm_mon) return fmt("%d\xE2\x80\x93%d %s", a.tm_mday, b.tm_mday, MON[a.tm_mon]);
  return fmt("%d %s \xE2\x80\x93 %d %s", a.tm_mday, MON[a.tm_mon], b.tm_mday, MON[b.tm_mon]);
}
struct F1Next { const Race* race; const Session* cur; const Session* raceSession; };
static bool f1Next(time_t now, F1Next& out) {
  for (auto& r : D->races) for (auto& s : r.sessions)
    if (s.start + s.durMin * 60 > now) { out = {&r, &s, &r.sessions.back()}; return true; }
  return false;
}
static void waiting(const char* what) {
  text(what, 120, 116, &f_b6_12, C::dim, CENTER, 2);
  text(S->online ? "LOADING" : "OFFLINE", 120, 136, &f_b6_10, C::faint, CENTER, 2);
}

// =====================================================================
//  Faces
// =====================================================================
static void faceClock(time_t now, int64_t ms) {
  struct tm t = localTm(now);
  for (int i = 0; i < 60; i++) {
    float a = i / 60.0f * 2 * PI - PI / 2; bool major = i % 5 == 0;
    int r0 = major ? 102 : 107, r1 = 111;
    line(120 + cosf(a) * r0, 120 + sinf(a) * r0, 120 + cosf(a) * r1, 120 + sinf(a) * r1,
         major ? C::dim : C::faint, major ? 2 : 1, false);
  }
  float sec = t.tm_sec + (ms % 1000) / 1000.0f;
  int end = 270 + (int)(sec / 60 * 360);
  if (sec > 0.2f) arcDeg(116, 270, end > 360 ? end - 360 : end, C::ball, 3);
  text(DEVICE_NAME, 120, 50, &f_b6_9, C::dim, CENTER, 3);
  text(fmt("%s %d %s", WD[t.tm_wday], t.tm_mday, MON[t.tm_mon]), 120, 74, &f_b6_14, C::dim, CENTER, 2);
  text(fmt("%02d:%02d", t.tm_hour, t.tm_min), 120, 136, &f_c7_80, C::ink);

  auto ev = upcoming(now);
  if (!ev.empty()) {
    const PbEvent& e = *ev[0];
    bool live = now >= e.start; int d = dayDiff(now, e.start);
    std::string tail = live ? "LIVE" : d <= 0 ? "TODAY" : d == 1 ? "TOMORROW" : fmt("%dD", d);
    runs(166, {{e.tour, &f_b7_12, tourCol(e.tour), 1},
               {utf8Upper(e.name), &f_b5_13, C::ink, 1, 104},
               {tail, &f_b6_13, live ? C::live : C::dim, 1}}, 7);
  }
  F1Next n;
  if (f1Next(now, n)) {
    long diff = (long)(n.raceSession->start - now); bool live = now >= n.cur->start;
    std::string tail = live ? "LIVE" : diff >= 86400 ? fmt("%ldD %ldH", diff / 86400, diff % 86400 / 3600)
                                                     : fmt("%ldH %ldM", diff / 3600, diff % 3600 / 60);
    runs(189, {{"F1", &f_b7_12, C::f1, 1}, {n.race->shortName, &f_b5_13, C::ink, 1, 110},
               {tail, &f_b6_13, live ? C::live : C::dim, 1}}, 7);
  }
}

static void court(uint32_t col) {
  const float k = 4.3f, w = 20 * k, h = 44 * k, x0 = 120 - w / 2, y0 = 120 - h / 2, kit = 7 * k;
  const lv_opa_t o = 46;
  line(x0, y0, x0 + w, y0, col, 1, false, o); line(x0, y0 + h, x0 + w, y0 + h, col, 1, false, o);
  line(x0, y0, x0, y0 + h, col, 1, false, o); line(x0 + w, y0, x0 + w, y0 + h, col, 1, false, o);
  line(x0, 120 - kit, x0 + w, 120 - kit, col, 1, false, o); line(x0, 120 + kit, x0 + w, 120 + kit, col, 1, false, o);
  line(120, y0, 120, 120 - kit, col, 1, false, o); line(120, 120 + kit, 120, y0 + h, col, 1, false, o);
  line(x0 - 8, 120, x0 + w + 8, 120, col, 3, false, 80);
}

static void faceNext(time_t now, int64_t ms) {
  if (!D->scheduleOk) return waiting("PICKLEBALL");
  auto ev = upcoming(now);
  if (ev.empty()) { text("OFF SEASON", 120, 128, &f_c7_32, C::ink, CENTER, 1); return; }
  const PbEvent& e = *ev[0]; uint32_t col = tourCol(e.tour);
  court(col);
  pill(120, 46, e.tour == "PPA" ? "PPA TOUR" : e.tour.c_str(), col);
  marquee(e.name, 120, 88, &f_c6_28, C::ink, 170);
  if (now >= e.start) {
    int total = (int)lround(difftime(e.end, e.start) / 86400.0), day = (int)(difftime(now, e.start) / 86400) + 1;
    ring(114, (float)difftime(now, e.start) / (float)difftime(e.end, e.start), col, 4);
    text(fmt("DAY %d", day), 120, 150, &f_c7_64, C::ink);
    std::string a = fmt("OF %d  %s  ", total, DOT);
    int wa = textW(a.c_str(), &f_b6_12, 2), wl = textW("LIVE", &f_b6_12, 2), x = 120 - (wa + wl) / 2;
    dot(x - 9, 172, 3, C::live, pulse(ms));
    text(a, x, 176, &f_b6_12, C::dim, LEFT, 2);
    text("LIVE", x + wa, 176, &f_b6_12, C::live, LEFT, 2);
  } else {
    int d = dayDiff(now, e.start);
    if (d >= 1) {
      text(fmt("%d", d), 120, 156, &f_c7_88, C::ink);
      text(d == 1 ? "DAY TO GO" : "DAYS TO GO", 120, 177, &f_b6_12, C::dim, CENTER, 2);
    } else {
      int h = std::max(1, (int)ceil(difftime(e.start, now) / 3600));
      text(fmt("%d", h), 120, 156, &f_c7_88, C::ink);
      text(h == 1 ? "HOUR TO GO" : "HOURS TO GO", 120, 177, &f_b6_12, C::dim, CENTER, 2);
    }
  }
  marquee(utf8Upper(e.city), 120, 201, &f_b5_12, C::dim, 160, CENTER, 1);
  text(dateRange(e.start, e.end), 120, 218, &f_b6_13, C::ink, CENTER, 1);
}

static void faceList(time_t now, int64_t ms) {
  text("UP NEXT", 120, 40, &f_b6_12, C::dim, CENTER, 3);
  rect(104, 47, 32, 2, C::faint);
  if (!D->scheduleOk) return waiting("PICKLEBALL");
  auto ev = upcoming(now);
  if (ev.empty()) { text("NOTHING SCHEDULED", 120, 128, &f_b6_14, C::dim, CENTER, 1); return; }
  for (size_t i = 0; i < ev.size() && i < 3; i++) {
    const PbEvent& e = *ev[i]; int cy = 82 + (int)i * 48; uint32_t col = tourCol(e.tour);
    struct tm s = localTm(e.start);
    if (now >= e.start) {
      dot(62, cy - 9, 3, C::live, pulse(ms));
      text("LIVE", 62, cy + 11, &f_b7_12, C::live, CENTER, 1);
    } else {
      text(MON[s.tm_mon], 62, cy - 6, &f_b6_10, C::dim, CENTER, 2);
      text(fmt("%02d", s.tm_mday), 62, cy + 15, &f_c7_24, C::ink);
    }
    rect(84, cy - 14, 3, 30, col);
    int right = 120 + halfChord(cy + 14) - 20, max = right - 96;
    marquee(e.name, 96, cy + 2, &f_c6_20, C::ink, max, LEFT);
    marquee(e.tour + "  " + DOT + "  " + utf8Upper(e.city), 96, cy + 17, &f_b5_10, C::dim, max, LEFT, 1);
    if (i < 2 && i + 1 < ev.size()) rect(44, cy + 25, 152, 1, C::faint);
  }
}

static void faceF1(time_t now, int64_t ms) {
  if (!D->racesOk) return waiting("FORMULA 1");
  F1Next n;
  if (!f1Next(now, n)) {
    text("SEASON OVER", 120, 124, &f_c7_32, C::ink, CENTER, 1);
    text("BACK IN MARCH", 120, 146, &f_b6_12, C::dim, CENTER, 2);
    return;
  }
  bool live = now >= n.cur->start;
  ring(113, 1.0f - (float)difftime(n.raceSession->start, now) / (7 * 86400.0f), C::f1, 3);
  runs(48, {{"F1", &f_b7_13, C::f1, 2}, {DOT, &f_b6_12, C::dim, 0}, {fmt("ROUND %d", n.race->round), &f_b6_12, C::dim, 2}}, 6);
  marquee(n.race->shortName, 120, 86, &f_c7_32, C::ink, 180, CENTER, 1);
  text(utf8Upper(n.race->locality), 120, 105, &f_b5_11, C::dim, CENTER, 2);
  if (live) {
    text("LIVE", 120, 154, &f_c7_50, C::live, CENTER, 2, pulse(ms));
    text(n.cur->kind + " IN PROGRESS", 120, 174, &f_b6_10, C::dim, CENTER, 2);
  } else {
    long diff = (long)(n.cur->start - now);
    long v[3]; const char* l[3]; int g;
    if (diff >= 3600) { v[0] = diff / 86400; v[1] = diff % 86400 / 3600; v[2] = diff % 3600 / 60; l[0] = "DAYS"; l[1] = "HRS"; l[2] = "MIN"; g = 3; }
    else { v[0] = diff / 60; v[1] = diff % 60; l[0] = "MIN"; l[1] = "SEC"; g = 2; }
    const int step = 58, x0 = 120 - step * (g - 1) / 2;
    for (int i = 0; i < g; i++) {
      int cx = x0 + i * step;
      text(fmt("%02ld", v[i]), cx, 153, &f_c7_50, C::ink);
      text(l[i], cx, 173, &f_b6_10, C::dim, CENTER, 2);
      if (i) text(":", cx - step / 2, 150, &f_c7_50, C::faint);
    }
  }
  struct tm st = localTm(n.cur->start);
  runs(199, {{n.cur->kind, &f_b7_13, C::ink, 1}, {fmt("%s %02d:%02d", WD[st.tm_wday], st.tm_hour, st.tm_min), &f_b5_13, C::dim, 1}}, 8);
  for (int row = 0; row < 2; row++) for (int c = 0; c < 10; c++)
    rect(100 + c * 4, 210 + row * 4, 4, 4, (row + c) % 2 ? 0x1A1D22 : C::ink);
}

struct TableRow { std::string name, sub, pts; uint32_t col; bool me; };
static void table(const char* title, const std::vector<TableRow>& rows, const std::string& foot) {
  runs(40, {{title, &f_b6_12, C::ink, 3}, {fmt("AFTER RD %d", D->standingsRound), &f_b6_10, C::dim, 2}}, 10);
  const int right = 120 + halfChord(78 + 2 * 44 + 14) - 20, max = right - 80 - 34;
  for (size_t i = 0; i < rows.size(); i++) {
    const TableRow& r = rows[i]; int cy = 78 + (int)i * 44;
    text(fmt("%d", (int)i + 1), 54, cy + 10, &f_c7_28, i == 0 ? C::ink : C::dim);
    rect(68, cy - 13, 3, 29, r.col);
    marquee(r.name, 78, cy + 2, &f_c6_20, r.me ? C::ball : C::ink, max, LEFT);
    marquee(r.sub, 78, cy + 16, &f_b5_10, C::dim, max, LEFT, 1);
    text(r.pts, right, cy + 3, &f_c7_24, C::ink, RIGHT);
    text("PTS", right, cy + 15, &f_b6_9, C::dim, RIGHT, 1);
    if (i + 1 < rows.size()) rect(44, cy + 24, 152, 1, C::faint);
  }
  text(foot, 120, 210, &f_b6_10, C::dim, CENTER, 2);
}

static void faceDrivers(time_t, int64_t) {
  if (!D->standingsOk || D->drivers.size() < 2) return waiting("DRIVERS");
  std::vector<TableRow> rows;
  for (size_t i = 0; i < 3 && i < D->drivers.size(); i++) {
    auto& d = D->drivers[i];
    rows.push_back({d.last, utf8Upper(d.teamName), pts(d.points), teamColour(d.teamId), d.code == S->cfg.driver});
  }
  table("DRIVERS", rows, fmt("%s LEADS BY %s", D->drivers[0].code.c_str(), pts(D->drivers[0].points - D->drivers[1].points).c_str()));
}

static void faceTeams(time_t, int64_t) {
  if (D->teams.size() < 2) return waiting("TEAMS");
  std::vector<TableRow> rows;
  for (size_t i = 0; i < 3 && i < D->teams.size(); i++) {
    auto& t = D->teams[i];
    rows.push_back({t.name, t.codes, pts(t.points), teamColour(t.id), false});
  }
  table("TEAMS", rows, "GAP TO P2  " + pts(D->teams[0].points - D->teams[1].points) + " PTS");
}

static void faceMine(time_t, int64_t) {
  if (!D->standingsOk || D->drivers.size() < 2) return waiting("YOUR DRIVER");
  const DriverRow* d = nullptr;
  for (auto& r : D->drivers) if (r.code == S->cfg.driver) d = &r;
  if (!d) {
    text("DRIVER NOT FOUND", 120, 112, &f_b6_12, C::dim, CENTER, 2);
    text(S->cfg.driver, 120, 140, &f_c7_32, C::ink, CENTER, 1);
    text("CHANGE IT AT " MDNS_NAME ".LOCAL", 120, 164, &f_b6_9, C::faint, CENTER, 2);
    return;
  }
  const DriverRow& lead = D->drivers[0];
  uint32_t tc = teamColour(d->teamId);
  ring(112, lead.points > 0 ? d->points / lead.points : 0, tc, 4);
  std::string gap = d == &lead ? "+" + pts(d->points - D->drivers[1].points) + " AHEAD"
                               : pts(lead.points - d->points) + " BEHIND";
  int last = 0;
  for (auto& r : D->lastResults) if (r.code == d->code) last = r.pos;

  if (D->photo && D->photo->code == d->code) {
    // photo layout: headshot in a team-colour ring, name, then position + points
    const DriverPhoto& p = *D->photo;
    const int cx = 120, cy = 64, r = p.w / 2;
    dot(cx, cy, r + 1, tc, LV_OPA_30);
    pendingPhoto = D->photo; photoX = cx - p.w / 2; photoY = cy - p.h / 2;
    arcDeg(r + 1, 0, 360, tc, 3, cx, cy);
    marquee(utf8Upper(d->last), 120, 138, &f_c7_32, C::ink, 184, CENTER, 1);
    text(utf8Upper(d->teamName), 120, 155, &f_b7_11, tc, CENTER, 2);
    // f_c7_50 has digits only, so the "P" comes from the 32 px font
    std::string pn = fmt("%d", d->pos), pt = pts(d->points) + " PTS";
    int wP = textW("P", &f_c7_32), wn = textW(pn.c_str(), &f_c7_50), wp = wP + 1 + wn;
    int wr = std::max(textW(pt.c_str(), &f_b7_13, 1), textW(gap.c_str(), &f_b5_13, 1));
    int x = 120 - (wp + 10 + wr) / 2;
    text("P", x, 199, &f_c7_32, C::dim, LEFT);
    text(pn, x + wP + 1, 199, &f_c7_50, C::ink, LEFT);
    text(pt, x + wp + 10, 182, &f_b7_13, C::ink, LEFT, 1);
    text(gap, x + wp + 10, 199, &f_b5_13, C::dim, LEFT, 1);
    if (last) runs(216, {{"LAST RACE", &f_b6_9, C::dim, 2}, {fmt("P%d", last), &f_b7_10, last == 1 ? C::ball : C::ink, 1}}, 6);
    return;
  }

  text(utf8Upper(d->teamName), 120, 46, &f_b7_11, tc, CENTER, 2);
  text(utf8Upper(d->first), 120, 70, &f_b5_12, C::dim, CENTER, 2);
  marquee(utf8Upper(d->last), 120, 99, &f_c7_32, C::ink, 184, CENTER, 1);
  text(fmt("P%d", d->pos), 120, 158, &f_c7_64, C::ink);
  text("IN THE CHAMPIONSHIP", 120, 175, &f_b6_9, C::dim, CENTER, 2);
  runs(197, {{pts(d->points) + " PTS", &f_b7_13, C::ink, 1}, {DOT, &f_b5_13, C::dim, 0}, {gap, &f_b5_13, C::dim, 1}}, 7);
  if (last) runs(214, {{"LAST RACE", &f_b6_9, C::dim, 2}, {fmt("P%d", last), &f_b7_10, last == 1 ? C::ball : C::ink, 1}}, 6);
}

static void faceSetup(time_t, int64_t) {
  for (int r : {12, 22, 32}) arcDeg(r - 2, 225, 315, C::ppa, 4, 120, 86);
  dot(120, 86, 3, C::ppa);
  text("SET UP WI-FI", 120, 122, &f_c7_32, C::ink, CENTER, 1);
  struct Step { const char* a; uint32_t ca; const lv_font_t* fa; const char* b; };
  Step steps[] = {{"Join", C::dim, &f_b5_13, SETUP_AP_NAME}, {"Choose your home Wi-Fi", C::ink, &f_b5_13, ""},
                  {"Done, it remembers it", C::ink, &f_b5_13, ""}};
  int maxW = 0;
  for (auto& s : steps) maxW = std::max(maxW, textW(s.a, s.fa) + (*s.b ? 5 + textW(s.b, &f_b7_13) : 0));
  int left = 120 - (24 + maxW) / 2;
  for (int i = 0; i < 3; i++) {
    int y = 150 + i * 22;
    dot(left + 8, y - 4, 8, C::faint);
    text(fmt("%d", i + 1), left + 8, y, &f_b7_11, C::ink);
    text(steps[i].a, left + 24, y, steps[i].fa, steps[i].ca, LEFT);
    if (*steps[i].b) text(steps[i].b, left + 24 + textW(steps[i].a, steps[i].fa) + 5, y, &f_b7_13, C::ink, LEFT);
  }
  text("2.4 GHZ WI-FI ONLY", 120, 218, &f_b6_9, C::dim, CENTER, 2);
}

static void faceUpdate(time_t, int64_t ms) {
  ring(112, S->otaPct / 100.0f, C::ppa, 5);
  line(120, 40, 120, 56, C::ppa, 3); line(113, 50, 120, 57, C::ppa, 3); line(127, 50, 120, 57, C::ppa, 3);
  rect(111, 61, 18, 3, C::ppa);
  text("UPDATING", 120, 84, &f_b6_12, C::dim, CENTER, 3);
  std::string n = fmt("%d", S->otaPct);
  int wn = textW(n.c_str(), &f_c7_72), wp = textW("%", &f_c7_32), x = 120 - (wn + wp + 2) / 2;
  text(n, x, 142, &f_c7_72, C::ink, LEFT);
  text("%", x + wn + 2, 142, &f_c7_32, C::dim, LEFT);
  if (S->otaPhase == 2) {
    for (int i = 0; i < 3; i++) dot(108 + i * 12, 162, 3, C::ink, (lv_opa_t)(64 + 191 * std::max(0.0f, sinf(ms / 220.0f - i * 0.9f))));
  } else text(S->otaPhase == 0 ? "DOWNLOADING" : "INSTALLING", 120, 166, &f_b6_11, C::ink, CENTER, 2);
  // "v1.0.0 -> v1.1.0" with a drawn arrow (Barlow has no arrow glyph)
  int wa = textW(S->otaFrom.c_str(), &f_b5_13), wb = textW(S->otaTo.c_str(), &f_b7_13), xa = 120 - (wa + wb + 30) / 2;
  text(S->otaFrom, xa, 189, &f_b5_13, C::dim, LEFT);
  int ax = xa + wa + 7;
  line(ax, 185, ax + 15, 185, C::dim, 1); line(ax + 11, 182, ax + 15, 185, C::dim, 1); line(ax + 11, 188, ax + 15, 185, C::dim, 1);
  text(S->otaTo, ax + 23, 189, &f_b7_13, C::ink, LEFT);
  text("DON'T UNPLUG", 120, 206, &f_b6_9, C::dim, CENTER, 2);
}

// =====================================================================
//  Boot splash: a pickleball drops in and bounces, a loader ring fills,
//  then the JM-01 wordmark and byline fade up. Played once at startup.
// =====================================================================
uint32_t uiBootMs() { return 2600; }

void uiDrawBoot(uint32_t e) {
  lv_obj_t* cv = displayCanvas();
  lv_canvas_fill_bg(cv, lv_color_black(), LV_OPA_COVER);
  lv_canvas_init_layer(cv, &layer);

  // loader ring in ball yellow, growing clockwise from 12 o'clock
  ring(114, easeOutCubic((e - 250) / 1150.0f), C::ball, 4);

  // pickleball drops from above the screen and bounces to rest
  if (e > 300) {
    float b = easeOutBounce((e - 300) / 780.0f);
    int cx = 120, cy = (int)(-30 + (90 - (-30)) * b), r = 22;
    dot(cx, cy, r, C::ball);
    static const int hx[7] = {-9, 9, -14, 0, 14, -7, 7};   // pickleball holes
    static const int hy[7] = {-11, -11, 2, 1, 2, 13, 13};
    for (int i = 0; i < 7; i++) dot(cx + hx[i], cy + hy[i], 2, C::dark);
  }

  // wordmark fades in and slides up a touch
  lv_opa_t o1 = fadeIn(e, 980, 1520);
  if (o1) {
    int y = 150 + (int)(7 * (1 - easeOutCubic((e - 980) / 540.0f)));
    text("JM-01", 120, y, &f_c7_32, C::ink, CENTER, 2, o1);
  }
  // byline
  lv_opa_t o2 = fadeIn(e, 1500, 2050);
  if (o2) text("BY ALEX.CODES", 120, 178, &f_b6_11, C::ball, CENTER, 3, o2);

  lv_canvas_finish_layer(cv, &layer);
}

// =====================================================================
typedef void (*FaceFn)(time_t, int64_t);
// Same order as kFaceNames[] / the settings mask bits (see settings.cpp).
static const FaceFn ROTATION[] = {faceClock, faceNext, faceList, faceF1, faceDrivers, faceTeams, faceMine};
static const int N_FACES = sizeof(ROTATION) / sizeof(ROTATION[0]);
static_assert(N_FACES == N_SETTABLE_FACES, "ROTATION[] and the settings face mask must match");
static int face = 0;

static bool faceOn(int i) { return (S->cfg.faceMask & (1u << i)) != 0; }
// The next shown face after `from`, skipping ones James has switched off.
static int nextShownFace(int from) {
  for (int k = 1; k <= N_FACES; k++) { int i = (from + k) % N_FACES; if (faceOn(i)) return i; }
  return from;   // mask is never 0, but don't spin if it somehow is
}
static uint32_t lastFrame = 0, fadeStart = 0;
static Mode lastMode = Mode::Faces;

static void drawFrame() {
  lv_obj_t* cv = displayCanvas();
  lv_canvas_fill_bg(cv, lv_color_black(), LV_OPA_COVER);
  lv_canvas_init_layer(cv, &layer);
  int64_t ms = nowMs(); time_t now = (time_t)(ms / 1000);
  scrolling = false;
  dataLock();
  switch (S->mode) {
    case Mode::Setup:    faceSetup(now, ms); break;
    case Mode::Updating: faceUpdate(now, ms); break;
    default:
      if (now < 1700000000) waiting(S->online ? "SETTING THE TIME" : "CONNECTING");   // clock not synced yet
      else { if (!faceOn(face)) face = nextShownFace(face); ROTATION[face](now, ms); }   // honour hidden faces at once
      break;
  }
  dataUnlock();
  lv_canvas_finish_layer(cv, &layer);
  if (pendingPhoto) { blitPhoto(cv, *pendingPhoto, photoX, photoY); pendingPhoto.reset(); }
}

static lv_obj_t* offCanvas = nullptr;   // hidden, so LVGL never puts it on screen
bool uiRenderFace(int i, uint16_t* px) {
  if (i < 0 || i >= N_FACES || !px) return false;
  if (!offCanvas) {
    offCanvas = lv_canvas_create(lv_screen_active());
    lv_obj_add_flag(offCanvas, LV_OBJ_FLAG_HIDDEN);
  }
  lv_canvas_set_buffer(offCanvas, px, 240, 240, LV_COLOR_FORMAT_RGB565);
  lv_canvas_fill_bg(offCanvas, lv_color_black(), LV_OPA_COVER);
  lv_canvas_init_layer(offCanvas, &layer);
  int64_t ms = nowMs(); time_t now = (time_t)(ms / 1000);
  dataLock();
  if (now < 1700000000) waiting(S->online ? "SETTING THE TIME" : "CONNECTING");
  else ROTATION[i](now, ms);
  dataUnlock();
  lv_canvas_finish_layer(offCanvas, &layer);
  if (pendingPhoto) { blitPhoto(offCanvas, *pendingPhoto, photoX, photoY); pendingPhoto.reset(); }
  return true;
}

void uiBegin(AppData* data, UiState* state) { D = data; S = state; faceSince = millis(); }

void uiNextFace() { face = nextShownFace(face); faceSince = fadeStart = millis(); }
void uiSetFace(int i) { face = i % N_FACES; faceSince = fadeStart = millis(); }
int uiFaceCount() { return N_FACES; }

void uiRedrawNow() { drawFrame(); displayLoop(); }

void uiLoop() {
  uint32_t t = millis();
  if (S->mode != lastMode) { lastMode = S->mode; fadeStart = faceSince = t; }
  if (S->mode == Mode::Faces && t - faceSince > (uint32_t)S->cfg.faceSeconds * 1000UL) uiNextFace();
  // ~30 fps while text is scrolling so it moves smoothly, otherwise 10 fps
  if (t - lastFrame >= (scrolling ? 33u : 100u)) {
    lastFrame = t;
    // short fade-in after each face change
    uint32_t f = t - fadeStart;
    lv_obj_set_style_opa(displayCanvas(), f >= 250 ? LV_OPA_COVER : (lv_opa_t)(f * 255 / 250), 0);
    drawFrame();
  }
}
