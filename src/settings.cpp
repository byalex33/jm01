#include "settings.h"
#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// Team colour as 0xRRGGBB, defined in parse.cpp (declared here so this file
// doesn't need ArduinoJson). Same colours the faces on the display use.
uint32_t teamColour(const std::string& constructorId);

// Same order as ROTATION[] in ui.cpp. Keep the two lists in step.
const char* const kFaceNames[N_SETTABLE_FACES] = {
  "Clock", "Next event", "Up next", "F1 countdown", "Drivers", "Teams", "Your driver"
};

std::vector<DriverRow> sortByConstructor(std::vector<DriverRow> drivers,
                                         const std::vector<TeamRow>& teams) {
  auto rank = [&](const std::string& id) {
    for (size_t i = 0; i < teams.size(); i++) if (teams[i].id == id) return (int)i;
    return (int)teams.size();
  };
  std::stable_sort(drivers.begin(), drivers.end(), [&](const DriverRow& a, const DriverRow& b) {
    int ra = rank(a.teamId), rb = rank(b.teamId);
    return ra != rb ? ra < rb : a.pos < b.pos;
  });
  return drivers;
}

bool inNightWindow(int hour, int start, int end) {
  if (start == end) return false;               // no dimming
  if (start < end)  return hour >= start && hour < end;
  return hour >= start || hour < end;           // wraps midnight (e.g. 23 -> 7)
}

// ---------------------------------------------------------------------
//  HTML helpers
// ---------------------------------------------------------------------
static void esc(std::string& out, const std::string& in) {
  for (char c : in) {
    switch (c) {
      case '&': out += "&amp;";  break;
      case '<': out += "&lt;";   break;
      case '>': out += "&gt;";   break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&#39;"; break;
      default: out += c;
    }
  }
}

static void appendf(std::string& out, const char* fmt, ...) {
  char buf[512];
  va_list ap; va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  out += buf;
}

static std::string hourOptions(int selected) {
  std::string o;
  for (int h = 0; h < 24; h++)
    appendf(o, "<option value='%d'%s>%02d:00</option>", h, h == selected ? " selected" : "", h);
  return o;
}

// ---------------------------------------------------------------------
//  The page
// ---------------------------------------------------------------------
//  Inline icons (Feather-style line SVGs - self-contained, theme via currentColor)
// ---------------------------------------------------------------------
static const char* ICON_FLAG  = "<path d='M4 15s1-1 4-1 5 2 8 2 4-1 4-1V3s-1 1-4 1-5-2-8-2-4 1-4 1z'/><line x1='4' y1='22' x2='4' y2='14'/>";
static const char* ICON_SUN   = "<circle cx='12' cy='12' r='4'/><path d='M12 2v2M12 20v2M4.9 4.9l1.4 1.4M17.7 17.7l1.4 1.4M2 12h2M20 12h2M4.9 19.1l1.4-1.4M17.7 6.3l1.4-1.4'/>";
static const char* ICON_MOON  = "<path d='M21 12.8A9 9 0 1 1 11.2 3 7 7 0 0 0 21 12.8z'/>";
static const char* ICON_CLOCK = "<circle cx='12' cy='12' r='9'/><path d='M12 7v5l3 2'/>";
static const char* ICON_GRID  = "<path d='M12 2 2 7l10 5 10-5-10-5z'/><path d='M2 17l10 5 10-5M2 12l10 5 10-5'/>";

static void sect(std::string& h, const char* icon, const char* title) {
  h += "<div class='sect'><span class='ic'><svg viewBox='0 0 24 24' fill='none' stroke='currentColor' "
       "stroke-width='1.9' stroke-linecap='round' stroke-linejoin='round'>";
  h += icon;
  h += "</svg></span><h2>";
  h += title;                 // titles are fixed ASCII, no escaping needed
  h += "</h2></div>";
}

static void slider(std::string& h, const char* name, const char* label,
                   int val, int lo, int hi, const char* unit) {
  int pct = hi > lo ? (val - lo) * 100 / (hi - lo) : 0;
  appendf(h, "<div class='field'><div class='flabel'><span>%s</span>"
             "<span class='val'><b class='v'>%d</b>%s</span></div>"
             "<input type='range' name='%s' min='%d' max='%d' value='%d' style='--p:%d%%'></div>",
          label, val, unit, name, lo, hi, val, pct);
}

static const char* TICK_SVG =
  "<span class='tick'><svg viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='2.8' "
  "stroke-linecap='round' stroke-linejoin='round'><path d='M20 6 9 17l-5-5'/></svg></span>";

// One selectable driver: round photo (official F1 headshot, loaded by the
// phone from GitHub) with the car number chip in the team colour, name, team.
// No photo, or the phone is offline: the circle shows the three-letter code.
// A radio button underneath, so the form still posts driver=<code>.
static void driverRow(std::string& h, const std::string& code, int number,
                      const std::string& name, const std::string& team,
                      uint32_t colour, bool selected, const std::string& photoBase) {
  int r = (colour >> 16) & 255, g = (colour >> 8) & 255, b = colour & 255;
  bool light = (299 * r + 587 * g + 114 * b) / 1000 > 150;   // pick readable chip text
  h += "<label class='drv'><input type='radio' name='driver' value='";
  esc(h, code);
  h += selected ? "' checked>" : "'>";
  appendf(h, "<span class='row' style='--tc:#%06X;--tcb:rgba(%d,%d,%d,.15);--tcp:rgba(%d,%d,%d,.28)'>"
             "<span class='ph'>",
          (unsigned)(colour & 0xFFFFFF), r, g, b, r, g, b);
  if (!photoBase.empty()) {   // the code after it shows only if the photo fails
    h += "<img alt='' loading='lazy' decoding='async' onerror='this.remove()' src='";
    esc(h, photoBase);
    esc(h, code);
    h += ".png'>";
  }
  h += "<span class='cd'>";
  esc(h, code);
  h += "</span>";
  if (number > 0)
    appendf(h, "<span class='no' style='color:%s'>%d</span>", light ? "#0b0d10" : "#fff", number);
  h += "</span><span class='who'><b>";
  esc(h, name);
  h += "</b><em>";
  esc(h, team);
  h += "</em></span>";
  h += TICK_SVG;
  h += "</span></label>";
}

// ---------------------------------------------------------------------
std::string renderSettingsPage(const Settings& s,
                               const std::vector<DriverRow>& drivers,
                               bool saved, const std::string& photoBase) {
  std::string h;
  h.reserve(12288);
  h += "<!doctype html><html lang='en'><head><meta charset='utf-8'>"
       "<meta name='viewport' content='width=device-width, initial-scale=1, viewport-fit=cover'>"
       "<meta name='theme-color' content='#0b0d10'>"
       "<title>JM-01 settings</title><style>"
       ":root{--bg:#0b0d10;--card:#15181e;--card2:#191d24;--ink:#eef1f6;--dim:#8b929e;"
       "--faint:#5a616c;--line:#262b33;--acc:#f5d340;--acc-d:#f3c623;color-scheme:dark}"
       "*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}"
       "body{margin:0;background:var(--bg);color:var(--ink);"
       "font:16px/1.5 -apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,Helvetica,Arial,sans-serif;"
       "-webkit-font-smoothing:antialiased}"
       "body::before{content:'';position:fixed;inset:0 0 auto;height:320px;pointer-events:none;"
       "background:radial-gradient(90% 100% at 50% -20%,rgba(245,211,64,.10),transparent 70%)}"
       ".wrap{position:relative;max-width:480px;margin:0 auto;padding:22px 16px 10px}"
       ".top{display:flex;align-items:center;gap:11px;margin:2px 0 4px}"
       ".mark{font-weight:800;font-size:21px;letter-spacing:2px}"
       ".mark i{color:var(--acc);font-style:normal}"
       ".tag{font-size:10px;font-weight:800;letter-spacing:2px;color:var(--acc);"
       "background:rgba(245,211,64,.12);border:1px solid rgba(245,211,64,.28);"
       "padding:4px 9px;border-radius:999px}"
       ".lead{color:var(--dim);font-size:13.5px;margin:0 0 20px}"
       ".card{background:linear-gradient(180deg,var(--card2),var(--card));"
       "border:1px solid var(--line);border-radius:18px;padding:17px 16px;margin:0 0 13px;"
       "box-shadow:0 1px 0 rgba(255,255,255,.04) inset,0 10px 24px -14px rgba(0,0,0,.7)}"
       ".sect{display:flex;align-items:center;gap:10px;margin:0 0 15px}"
       ".ic{display:grid;place-items:center;width:30px;height:30px;border-radius:9px;"
       "color:var(--acc);background:rgba(245,211,64,.11);border:1px solid rgba(245,211,64,.16)}"
       ".ic svg{width:17px;height:17px}"
       "h2{font-size:12px;font-weight:700;text-transform:uppercase;letter-spacing:1.4px;"
       "color:var(--dim);margin:0}"
       ".sel{position:relative}"
       ".sel::after{content:'';position:absolute;right:15px;top:46%;width:8px;height:8px;"
       "border-right:2px solid var(--dim);border-bottom:2px solid var(--dim);"
       "transform:translateY(-50%) rotate(45deg);pointer-events:none}"
       "select,input[type=text]{width:100%;padding:13px 14px;font-size:16px;font-weight:500;"
       "color:var(--ink);background:#0e1116;border:1px solid #2c323c;border-radius:12px;"
       "appearance:none;-webkit-appearance:none}"
       "select{padding-right:38px}"
       "select:focus,input[type=text]:focus{outline:none;border-color:var(--acc);"
       "box-shadow:0 0 0 3px rgba(245,211,64,.14)}"
       ".drivers{position:relative;max-height:352px;overflow-y:auto;margin:0 -4px;padding:0 4px;"
       "-webkit-overflow-scrolling:touch;scrollbar-width:thin;scrollbar-color:#2c323c transparent}"
       ".drv{display:block;cursor:pointer;margin:0 0 7px}.drv:last-child{margin:0}"
       ".drv input{position:absolute;opacity:0;width:0;height:0}"
       ".row{display:flex;align-items:center;gap:12px;padding:9px 12px 9px 9px;border-radius:13px;"
       "border:1px solid var(--line);background:#0e1116;transition:border-color .15s,background .15s}"
       ".ph{position:relative;flex:0 0 auto;width:46px;height:46px;border-radius:50%;"
       "background:radial-gradient(circle at 50% 30%,var(--tcp),var(--tcb) 70%);"
       "box-shadow:0 0 0 2px var(--tc) inset}"
       ".ph img{position:absolute;inset:0;width:100%;height:100%;border-radius:50%;object-fit:cover}"
       ".cd{position:absolute;inset:0;display:grid;place-items:center;font-weight:800;font-size:12px;"
       "letter-spacing:.5px;color:var(--tc)}.ph img+.cd{display:none}"
       ".no{position:absolute;right:-6px;bottom:-3px;min-width:23px;height:18px;padding:0 5px;"
       "display:grid;place-items:center;border-radius:6px;font-weight:800;font-size:11px;"
       "font-variant-numeric:tabular-nums;background:var(--tc);box-shadow:0 0 0 2px #0e1116}"
       ".who{display:flex;flex-direction:column;line-height:1.25;min-width:0;flex:1}"
       ".who b{font-weight:600;font-size:15.5px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}"
       ".who em{font-style:normal;font-size:12.5px;font-weight:600;color:var(--tc)}"
       ".tick{flex:0 0 auto;opacity:0;color:var(--tc);transition:opacity .15s}"
       ".tick svg{width:20px;height:20px;display:block}"
       ".drv input:checked+.row{border-color:var(--tc);background:var(--tcb)}"
       ".drv input:checked+.row .no{box-shadow:0 0 0 2px #15181e}"
       ".drv input:checked+.row .tick{opacity:1}"
       ".drv input:focus-visible+.row{box-shadow:0 0 0 3px rgba(245,211,64,.25)}"
       ".count{font-size:12px;color:var(--faint);margin:-6px 0 12px}"
       ".field{margin:0 0 18px}.field:last-child{margin:0}"
       ".flabel{display:flex;justify-content:space-between;align-items:center;margin:0 0 10px;font-size:15px}"
       ".val{font-size:13px;color:var(--acc);background:rgba(245,211,64,.1);"
       "border-radius:999px;padding:3px 11px;font-variant-numeric:tabular-nums}"
       ".val .v{font-weight:800;font-size:14px}"
       "input[type=range]{-webkit-appearance:none;appearance:none;width:100%;height:8px;"
       "border-radius:999px;background:linear-gradient(90deg,var(--acc) var(--p,50%),#2a2f38 var(--p,50%));"
       "outline:none;margin:4px 0}"
       "input[type=range]::-webkit-slider-thumb{-webkit-appearance:none;width:24px;height:24px;"
       "border-radius:50%;background:#fff;border:4px solid var(--acc-d);cursor:pointer;"
       "box-shadow:0 2px 6px rgba(0,0,0,.45)}"
       "input[type=range]::-moz-range-thumb{width:20px;height:20px;border-radius:50%;background:#fff;"
       "border:4px solid var(--acc-d);cursor:pointer;box-shadow:0 2px 6px rgba(0,0,0,.45)}"
       ".two{display:flex;gap:11px}.two>div{flex:1}"
       ".flabel2{font-size:13px;color:var(--dim);margin:0 0 7px}"
       ".tog{display:flex;align-items:center;justify-content:space-between;"
       "padding:13px 2px;border-bottom:1px solid var(--line);cursor:pointer;font-size:15.5px}"
       ".tog:last-of-type{border-bottom:0}"
       ".tog input{position:absolute;opacity:0;width:0;height:0}"
       ".track{position:relative;flex:0 0 auto;width:48px;height:29px;border-radius:999px;"
       "background:#2b313a;transition:background .18s}"
       ".track::after{content:'';position:absolute;top:3px;left:3px;width:23px;height:23px;"
       "border-radius:50%;background:#e9edf2;transition:transform .18s;box-shadow:0 1px 3px rgba(0,0,0,.45)}"
       ".tog input:checked+.track{background:var(--acc)}"
       ".tog input:checked+.track::after{transform:translateX(19px)}"
       ".tog input:focus-visible+.track{box-shadow:0 0 0 3px rgba(245,211,64,.25)}"
       ".hint{color:var(--faint);font-size:12px;margin:11px 0 0}"
       ".toast{display:flex;align-items:center;gap:9px;font-size:14px;color:#a8f0bd;"
       "background:linear-gradient(180deg,#133a22,#0f2c1a);border:1px solid #1f6b37;"
       "padding:12px 14px;border-radius:12px;margin:0 0 16px}"
       ".toast svg{width:18px;height:18px;flex:0 0 auto}"
       ".savebar{position:sticky;bottom:0;margin:6px -16px 0;padding:14px 16px;"
       "padding-bottom:calc(14px + env(safe-area-inset-bottom));"
       "background:linear-gradient(to top,var(--bg) 60%,rgba(11,13,16,0))}"
       "button.save{width:100%;padding:16px;font-size:16.5px;font-weight:800;letter-spacing:.3px;"
       "color:#1a1407;border:0;border-radius:14px;cursor:pointer;"
       "background:linear-gradient(180deg,#ffe25c,var(--acc-d));"
       "box-shadow:0 8px 20px -6px rgba(243,198,35,.45)}"
       "button.save:active{transform:translateY(1px)}"
       ".back{display:block;text-align:center;color:var(--dim);text-decoration:none;"
       "font-size:14px;padding:16px 0 26px}"
       "</style></head><body><div class='wrap'>";

  h += "<div class='top'><div class='mark'>JM<i>-</i>01</div><div class='tag'>SETTINGS</div></div>"
       "<p class='lead'>Changes save to the display straight away.</p>";
  if (saved)
    h += "<div class='toast'><svg viewBox='0 0 24 24' fill='none' stroke='#a8f0bd' "
         "stroke-width='2.4' stroke-linecap='round' stroke-linejoin='round'><path d='M20 6 9 17l-5-5'/></svg>"
         "<span>Saved. The display has been updated.</span></div>";

  h += "<form method='post' action='/settings'>";

  // ---- Driver ----
  h += "<div class='card'>";
  sect(h, ICON_FLAG, "Your F1 driver");
  if (drivers.empty()) {
    h += "<input type='text' name='driver' maxlength='3' autocapitalize='characters' "
         "autocomplete='off' pattern='[A-Za-z]{3}' value='";
    esc(h, s.driver);
    h += "'>"
         "<p class='hint'>Three-letter code, e.g. VER, NOR, HAM. The full driver list "
         "appears here once the display has F1 data.</p>";
  } else {
    bool found = false;
    for (const auto& d : drivers) if (d.code == s.driver) found = true;
    appendf(h, "<p class='count'>%u drivers this season</p>", (unsigned)drivers.size());
    h += "<div class='drivers'>";
    // a saved driver who is no longer in the field stays selectable at the top
    if (!found && !s.driver.empty())
      driverRow(h, s.driver, 0, s.driver, "Saved driver, not in the current field", 0x8B95A5, true, "");
    for (const auto& d : drivers)
      driverRow(h, d.code, d.number, d.first + " " + d.last, d.teamName,
                teamColour(d.teamId), d.code == s.driver, photoBase);
    h += "</div>";
  }
  h += "</div>";

  // ---- Brightness ----
  h += "<div class='card'>";
  sect(h, ICON_SUN, "Brightness");
  slider(h, "bd", "Daytime", s.brightDay,   0, 255, "");
  slider(h, "bn", "Night",   s.brightNight, 0, 255, "");
  h += "<p class='hint'>0 is off, 255 is brightest.</p></div>";

  // ---- Night mode ----
  h += "<div class='card'>";
  sect(h, ICON_MOON, "Night mode");
  h += "<div class='two'>"
       "<div><div class='flabel2'>Dims at</div><div class='sel'><select name='ns'>"
       + hourOptions(s.nightStart) +
       "</select></div></div>"
       "<div><div class='flabel2'>Back on at</div><div class='sel'><select name='ne'>"
       + hourOptions(s.nightEnd) +
       "</select></div></div></div>"
       "<p class='hint'>Set both to the same time for no night dimming.</p></div>";

  // ---- Speed ----
  h += "<div class='card'>";
  sect(h, ICON_CLOCK, "Display");
  slider(h, "fs", "Seconds per face", s.faceSeconds, 3, 30, "s");
  h += "</div>";

  // ---- Faces ----
  h += "<div class='card'>";
  sect(h, ICON_GRID, "Faces to show");
  for (int i = 0; i < N_SETTABLE_FACES; i++) {
    appendf(h, "<label class='tog'><span>");
    esc(h, kFaceNames[i]);
    appendf(h, "</span><input type='checkbox' name='f%d'%s><span class='track'></span></label>",
            i, (s.faceMask & (1u << i)) ? " checked" : "");
  }
  h += "<p class='hint'>At least one stays on.</p></div>";

  h += "<div class='savebar'><button class='save' type='submit'>Save</button></div></form>";
  h += "<a class='back' href='/'>Back to menu</a>";

  // keep the slider fill and readout live as he drags (page still works without JS)
  h += "<script>(function(){function u(e){var a=+e.min,b=+e.max;"
       "e.style.setProperty('--p',((e.value-a)/(b-a)*100)+'%');"
       "var v=e.closest('.field').querySelector('.v');if(v)v.textContent=e.value;}"
       "document.querySelectorAll('input[type=range]').forEach(function(e){"
       "e.addEventListener('input',function(){u(e);});});"
       // scroll the chosen driver into the middle of the list
       "var l=document.querySelector('.drivers'),c=l&&l.querySelector('input:checked');"
       "if(c){var r=c.parentNode;l.scrollTop=r.offsetTop-l.clientHeight/2+r.offsetHeight/2;}"
       "})();</script>";
  h += "</div></body></html>";
  return h;
}

// ---------------------------------------------------------------------
//  Form validation (no exceptions: this also builds for the ESP32)
// ---------------------------------------------------------------------
Settings parseSettingsForm(const Settings& cur,
                           const std::function<bool(const char*, std::string&)>& field) {
  Settings s = cur;
  std::string v;

  if (field("driver", v)) {
    std::string code;
    for (char c : v)
      if (std::isalpha((unsigned char)c)) code += (char)std::toupper((unsigned char)c);
    if (code.size() >= 3) s.driver = code.substr(0, 3);   // too short: keep current
  }

  auto num = [&](const char* name, int lo, int hi, int& out) {
    std::string x;
    if (field(name, x) && !x.empty()) {
      char* end = nullptr;
      long k = std::strtol(x.c_str(), &end, 10);
      if (end != x.c_str()) {                              // parsed at least one digit
        if (k < lo) k = lo;
        if (k > hi) k = hi;
        out = (int)k;
      }
    }
  };
  num("bd", 0, 255, s.brightDay);
  num("bn", 0, 255, s.brightNight);
  num("ns", 0, 23,  s.nightStart);
  num("ne", 0, 23,  s.nightEnd);
  num("fs", 3, 30,  s.faceSeconds);

  // Checkboxes only arrive when ticked; absent means off.
  uint8_t mask = 0;
  for (int i = 0; i < N_SETTABLE_FACES; i++) {
    char name[8];
    snprintf(name, sizeof name, "f%d", i);
    std::string x;
    if (field(name, x)) mask |= (uint8_t)(1u << i);
  }
  if (mask != 0) s.faceMask = mask;                        // never blank the screen

  return s;
}
