// The home page at http://jm01.local/ and the theme for WiFiManager's own pages.
#include <algorithm>
#include <cstdio>
#include "settings.h"
#include "web.h"

uint32_t teamColour(const std::string& constructorId);   // parse.cpp

// Feather-style line icons (inline SVG, colour from currentColor)
static const char* I_WIFI    = "<path d='M5 12.55a11 11 0 0 1 14.08 0M1.42 9a16 16 0 0 1 21.16 0M8.53 16.11a6 6 0 0 1 6.95 0'/><circle cx='12' cy='20' r='1'/>";
static const char* I_SLIDERS = "<path d='M4 21v-7M4 10V3M12 21v-9M12 8V3M20 21v-5M20 12V3M1 14h6M9 8h6M17 16h6'/>";
static const char* I_INFO    = "<circle cx='12' cy='12' r='9'/><path d='M12 16v-4M12 8h.01'/>";
static const char* I_RESTART = "<path d='M23 4v6h-6'/><path d='M20.49 15a9 9 0 1 1-2.12-9.36L23 10'/>";
static const char* I_FLAG    = "<path d='M4 15s1-1 4-1 5 2 8 2 4-1 4-1V3s-1 1-4 1-5-2-8-2-4 1-4 1z'/><line x1='4' y1='22' x2='4' y2='14'/>";
static const char* I_BALL    = "<circle cx='12' cy='12' r='9'/><circle cx='9' cy='8.5' r='.9'/><circle cx='14.5' cy='9.5' r='.9'/>"
                               "<circle cx='8.5' cy='14' r='.9'/><circle cx='13' cy='15' r='.9'/><circle cx='16.5' cy='13' r='.9'/>";
static const char* I_CHEV    = "<path d='m9 18 6-6-6-6'/>";

static void svg(std::string& h, const char* paths, const char* cls = "", const char* sw = "1.9") {
  webAppendf(h, "<svg class='%s' viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='%s' "
                "stroke-linecap='round' stroke-linejoin='round'>", cls, sw);
  h += paths;
  h += "</svg>";
}

static const char* WD3[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
static const char* MO3[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

static struct tm local(time_t t) { struct tm r; localtime_r(&t, &r); return r; }
static long dayNum(time_t t) { struct tm r = local(t); return (r.tm_year + 1900) * 400L + r.tm_yday; }

// "Today", "Tomorrow", "Sun 7 Dec"
static std::string dayName(time_t t, time_t now) {
  long d = dayNum(t) - dayNum(now);
  if (d == 0) return "Today";
  if (d == 1) return "Tomorrow";
  struct tm r = local(t);
  char b[24]; snprintf(b, sizeof b, "%s %d %s", WD3[r.tm_wday], r.tm_mday, MO3[r.tm_mon]);
  return b;
}
// "in 20 min", "in 5 h", "in 3 days"
static std::string until(time_t t, time_t now) {
  long s = (long)(t - now);
  char b[24];
  if (s < 3600) snprintf(b, sizeof b, "in %ld min", std::max(1L, s / 60));
  else if (s < 36 * 3600) snprintf(b, sizeof b, "in %ld h", s / 3600);
  else snprintf(b, sizeof b, "in %ld days", (s + 43200) / 86400);
  return b;
}
static std::string pts(float p) {
  char b[16];
  if (p == (float)(long)p) snprintf(b, sizeof b, "%ld", (long)p); else snprintf(b, sizeof b, "%.1f", p);
  return b;
}

static void menuItem(std::string& h, const char* href, const char* icon, const char* title,
                     const std::string& sub, bool red = false, const char* extra = "") {
  webAppendf(h, "<a class='item%s' href='%s'%s><span class='mi'>", red ? " red" : "", href, extra);
  svg(h, icon);
  h += "</span><span class='mt'><b>";
  h += title;
  h += "</b><em>";
  webEsc(h, sub);
  h += "</em></span>";
  svg(h, I_CHEV, "chev", "2.2");
  h += "</a>";
}

static const char* HOME_CSS =
  ".hdr{display:flex;align-items:center;justify-content:space-between;margin:2px 0 18px}"
  ".st{display:flex;align-items:center;gap:7px;font-size:12px;font-weight:700;color:var(--dim);"
  "background:#12151a;border:1px solid var(--line);padding:5px 11px 5px 9px;border-radius:999px}"
  ".st i{width:8px;height:8px;border-radius:50%;background:#3ddc84;box-shadow:0 0 0 3px rgba(61,220,132,.18)}"
  ".st.off i{background:#ff9f43;box-shadow:0 0 0 3px rgba(255,159,67,.18)}"
  // his driver
  ".hero{position:relative;display:flex;align-items:center;gap:16px;text-decoration:none;color:inherit;"
  "overflow:hidden;padding:18px 16px}"
  ".hero::before{content:'';position:absolute;inset:0;pointer-events:none;"
  "background:radial-gradient(120% 140% at 0% 0%,var(--tcb),transparent 60%)}"
  ".av{position:relative;flex:0 0 auto;width:88px;height:88px;border-radius:50%;"
  "background:radial-gradient(circle at 50% 30%,var(--tcp),var(--tcb) 70%);box-shadow:0 0 0 3px var(--tc)}"
  ".av img{position:absolute;inset:0;width:100%;height:100%;border-radius:50%;object-fit:cover}"
  ".av .cd{position:absolute;inset:0;display:grid;place-items:center;font-weight:800;font-size:20px;color:var(--tc)}"
  ".av img+.cd{display:none}"
  ".hv{position:relative;min-width:0;flex:1}"
  ".lbl{font-size:11px;font-weight:700;letter-spacing:1.4px;text-transform:uppercase;color:var(--dim)}"
  ".nm{font-size:22px;font-weight:800;line-height:1.15;margin:3px 0 1px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}"
  ".tm{font-size:13px;font-weight:700;color:var(--tc)}"
  ".pos{display:flex;align-items:center;gap:10px;margin-top:9px}"
  ".pos b{font-size:30px;font-weight:800;line-height:1;letter-spacing:-.5px}"
  ".pos b small{font-size:17px;color:var(--dim);margin-right:1px}"
  ".pos span{font-size:13px;color:var(--dim);line-height:1.3}.pos span strong{color:var(--ink)}"
  ".chg{position:absolute;top:14px;right:14px;font-size:11.5px;font-weight:700;color:var(--dim);"
  "background:rgba(255,255,255,.05);border:1px solid var(--line);padding:3px 10px;border-radius:999px}"
  // what's next
  ".duo{display:grid;grid-template-columns:1fr 1fr;gap:11px;margin:0 0 13px}"
  ".duo .card{margin:0;padding:15px 14px;display:flex;flex-direction:column;gap:3px;min-width:0}"
  ".k{display:flex;align-items:center;gap:7px;margin:0 0 6px}.k svg{width:16px;height:16px}"
  ".k.f1{color:#ff5a47}.k.pb{color:#5b9bff}"
  ".nt{font-weight:700;font-size:15px;line-height:1.25;overflow:hidden;display:-webkit-box;"
  "-webkit-line-clamp:2;-webkit-box-orient:vertical}"
  ".ns{font-size:12.5px;color:var(--dim)}"
  ".in{align-self:flex-start;margin-top:auto;padding:2px 9px;font-size:11.5px;font-weight:700;color:var(--acc);"
  "background:rgba(245,211,64,.1);border-radius:999px}"
  ".live{align-self:flex-start;margin-top:auto;display:flex;align-items:center;gap:6px;font-size:11px;"
  "font-weight:800;letter-spacing:1px;color:#ff6b5a;background:rgba(255,90,71,.12);padding:3px 9px;border-radius:999px}"
  ".live i{width:7px;height:7px;border-radius:50%;background:#ff5a47;animation:p 1.4s infinite}"
  "@keyframes p{50%{opacity:.25}}"
  ".gap{height:8px}.none{color:var(--faint);font-size:13px}"
  // menu
  ".menu{padding:6px}"
  ".item{display:flex;align-items:center;gap:13px;padding:12px 10px;border-radius:13px;"
  "text-decoration:none;color:inherit;transition:background .15s}"
  ".item:active,.item:hover{background:rgba(255,255,255,.04)}"
  ".item+.item{border-top:1px solid var(--line);border-top-left-radius:0;border-top-right-radius:0}"
  ".mi{display:grid;place-items:center;flex:0 0 auto;width:38px;height:38px;border-radius:11px;"
  "color:var(--acc);background:rgba(245,211,64,.1);border:1px solid rgba(245,211,64,.16)}"
  ".mi svg{width:19px;height:19px}"
  ".mt{display:flex;flex-direction:column;min-width:0;flex:1;line-height:1.3}"
  ".mt b{font-weight:600;font-size:15.5px}"
  ".mt em{font-style:normal;font-size:12.5px;color:var(--dim);white-space:nowrap;overflow:hidden;text-overflow:ellipsis}"
  ".chev{width:18px;height:18px;color:var(--faint);flex:0 0 auto}"
  ".item.red .mi{color:#ff7a6b;background:rgba(255,90,71,.1);border-color:rgba(255,90,71,.2)}"
  // setup call to action
  ".cta{text-align:center;padding:26px 18px}"
  ".big{display:grid;place-items:center;width:58px;height:58px;margin:0 auto 12px;border-radius:18px;"
  "color:var(--acc);background:rgba(245,211,64,.1);border:1px solid rgba(245,211,64,.2)}"
  ".big svg{width:28px;height:28px}"
  ".cta h1{font-size:21px;margin:0 0 6px}.cta p{color:var(--dim);font-size:14px;margin:0 0 18px}"
  ".btn{display:block;padding:15px;border-radius:14px;font-weight:800;font-size:16px;text-decoration:none;"
  "color:#1a1407;background:linear-gradient(180deg,#ffe25c,var(--acc-d));box-shadow:0 8px 20px -6px rgba(243,198,35,.45)}"
  // footer
  ".foot{display:flex;flex-wrap:wrap;justify-content:center;gap:6px 14px;margin:18px 0 26px;"
  "font-size:12px;color:var(--faint)}"
  ".foot>span{display:flex;align-items:center;gap:6px}"
  ".bars{display:inline-flex;align-items:flex-end;gap:2px;height:11px}"
  ".bars i{width:3px;border-radius:1px;background:#2c323c}.bars i.on{background:var(--dim)}";

std::string renderHomePage(const HomeInfo& i, const std::string& photoBase) {
  std::string h;
  h.reserve(10000);
  webPageStart(h, "JM-01");
  h += HOME_CSS;
  h += "</style></head><body><div class='wrap'>";

  // ---- header ----
  h += "<div class='hdr'><div class='mark'>JM<i>-</i>01</div>";
  h += i.online ? "<div class='st'><i></i>Online</div>" : "<div class='st off'><i></i>Setup mode</div>";
  h += "</div>";

  // ---- not on his Wi-Fi yet: one clear next step ----
  if (!i.online) {
    h += "<div class='card cta'><div class='big'>";
    svg(h, I_WIFI);
    h += "</div><h1>Connect to Wi-Fi</h1>"
         "<p>Pick your home network so the display can fetch race times, standings and events.</p>"
         "<a class='btn' href='/wifi'>Choose Wi-Fi network</a></div>";
  }

  // ---- his driver ----
  if (i.haveDriver) {
    const DriverRow& d = i.driver;
    uint32_t c = teamColour(d.teamId);
    int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
    webAppendf(h, "<a class='card hero' href='/settings' style='--tc:#%06X;--tcb:rgba(%d,%d,%d,.16);"
                  "--tcp:rgba(%d,%d,%d,.3)'><span class='av'>", (unsigned)(c & 0xFFFFFF), r, g, b, r, g, b);
    if (!photoBase.empty() && i.online) {   // the phone loads it; on the setup network there's no internet
      h += "<img alt='' decoding='async' onerror='this.remove()' src='";
      webEsc(h, photoBase); webEsc(h, d.code);
      h += ".png'>";
    }
    h += "<span class='cd'>"; webEsc(h, d.code);
    h += "</span></span><span class='hv'><span class='lbl'>Your driver</span><div class='nm'>";
    webEsc(h, d.first + " " + d.last);
    h += "</div><div class='tm'>"; webEsc(h, d.teamName); h += "</div>";
    std::string gap = d.pos == 1 ? "+" + pts(d.points - i.secondPoints) + " ahead"
                                 : pts(i.leaderPoints - d.points) + " behind";
    webAppendf(h, "<div class='pos'><b><small>P</small>%d</b><span><strong>", d.pos);
    h += pts(d.points) + " pts</strong><br>" + gap + "</span></div></span><span class='chg'>Change</span></a>";
  } else if (i.online) {
    h += "<a class='card hero' href='/settings' style='--tc:#8B95A5;--tcb:rgba(139,149,165,.12);"
         "--tcp:rgba(139,149,165,.2)'><span class='av'><span class='cd'>";
    webEsc(h, i.driverCode);
    h += "</span></span><span class='hv'><span class='lbl'>Your driver</span><div class='nm'>";
    webEsc(h, i.driverCode);
    h += "</div><div class='tm'>Waiting for F1 standings</div></span><span class='chg'>Change</span></a>";
  }

  // ---- what's next ----
  if (i.online) {
    h += "<div class='duo'><div class='card'><div class='k f1'>";
    svg(h, I_FLAG);
    h += "<span class='lbl'>Next race</span></div>";
    if (!i.raceName.empty()) {
      struct tm t = local(i.raceStart);
      char hm[8]; snprintf(hm, sizeof hm, "%02d:%02d", t.tm_hour, t.tm_min);
      h += "<div class='nt'>"; webEsc(h, i.raceName); h += "</div><div class='ns'>";
      webEsc(h, dayName(i.raceStart, i.now) + " \xC2\xB7 " + hm);
      h += "</div><div class='gap'></div>";
      if (i.raceStart > i.now) { h += "<span class='in'>"; h += until(i.raceStart, i.now); h += "</span>"; }
      else h += "<span class='live'><i></i>LIVE</span>";
    } else h += "<div class='none'>No race scheduled</div>";

    h += "</div><div class='card'><div class='k pb'>";
    svg(h, I_BALL);
    h += "<span class='lbl'>Pickleball</span></div>";
    if (!i.eventName.empty()) {
      bool live = i.eventStart <= i.now && i.now < i.eventEnd;
      struct tm a = local(i.eventStart), z = local(i.eventEnd - 12 * 3600);   // end = midnight after the last day
      char b[48];
      if (a.tm_mon == z.tm_mon) snprintf(b, sizeof b, "%d\xE2\x80\x93%d %s", a.tm_mday, z.tm_mday, MO3[z.tm_mon]);
      else snprintf(b, sizeof b, "%d %s \xE2\x80\x93 %d %s", a.tm_mday, MO3[a.tm_mon], z.tm_mday, MO3[z.tm_mon]);
      h += "<div class='nt'>"; webEsc(h, i.eventName); h += "</div><div class='ns'>";
      webEsc(h, b);
      h += "</div><div class='gap'></div>";
      if (live) h += "<span class='live'><i></i>ON NOW</span>";
      else { h += "<span class='in'>"; h += until(i.eventStart, i.now); h += "</span>"; }
    } else h += "<div class='none'>No events yet</div>";
    h += "</div></div>";
  }

  // ---- menu ----
  h += "<div class='card menu'>";
  menuItem(h, "/settings", I_SLIDERS, "Settings", "Driver, brightness, faces, rotation");
  menuItem(h, "/wifi", I_WIFI, "Wi-Fi", i.online ? "Connected to " + i.ssid : std::string("Not connected yet"));
  menuItem(h, "/info", I_INFO, "Device info", "Firmware v" + i.fw + ", memory, network");
  menuItem(h, "/restart", I_RESTART, "Restart", "Turn the display off and on again", true,
           " onclick=\"return confirm('Restart JM-01? The screen goes dark for a few seconds.')\"");
  h += "</div>";

  // ---- status at a glance ----
  h += "<div class='foot'>";
  if (i.online) {
    int bars = i.rssi >= -55 ? 4 : i.rssi >= -65 ? 3 : i.rssi >= -72 ? 2 : i.rssi >= -80 ? 1 : 0;
    h += "<span><span class='bars'>";
    for (int k = 0; k < 4; k++) webAppendf(h, "<i class='%s' style='height:%dpx'></i>", k < bars ? "on" : "", 4 + k * 2 + (k == 3));
    h += "</span>"; webEsc(h, i.ssid); h += "</span>";
  }
  h += "<span>"; webEsc(h, i.ip); h += "</span>";
  unsigned up = i.uptimeS;
  if (up < 3600) webAppendf(h, "<span>Up %u min</span>", up / 60);
  else if (up < 86400) webAppendf(h, "<span>Up %u h %u min</span>", up / 3600, up / 60 % 60);
  else webAppendf(h, "<span>Up %u days</span>", up / 86400);
  h += "<span>v"; webEsc(h, i.fw); h += "</span></div>";

  h += "</div></body></html>";
  return h;
}

// WiFiManager prints its own CSS first and this after it, so these rules win.
const char kWmHeadElement[] =
  "<style>"
  "body,body.invert{margin:0;background:#0b0d10;color:#eef1f6;text-align:left;"
  "font:16px/1.5 -apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,Helvetica,Arial,sans-serif;"
  "-webkit-font-smoothing:antialiased}"
  "body.invert a,body.invert h1{background:none;color:#eef1f6}"
  ".wrap{display:block;max-width:480px;margin:0 auto;padding:6px 16px 28px;min-width:0}"
  ".jmtop{display:flex;align-items:center;gap:8px;max-width:480px;margin:0 auto;padding:18px 16px 4px;"
  "text-decoration:none!important;color:#eef1f6!important}"
  ".jmtop svg{width:20px;height:20px;color:#8b929e}"
  ".jmtop b{font-weight:800;font-size:19px;letter-spacing:2px}.jmtop b i{color:#f5d340;font-style:normal}"
  "h1{font-size:21px}h3{font-size:12px;text-transform:uppercase;letter-spacing:1.4px;color:#8b929e;margin:22px 0 8px}"
  "hr{border:0;border-top:1px solid #262b33;margin:0 0 12px}"
  "div,input,select{margin:6px 0}"
  "button,input[type=submit]{background:linear-gradient(180deg,#ffe25c,#f3c623)!important;color:#1a1407!important;"
  "font-weight:800;font-size:16px;line-height:3.1rem;border-radius:14px;opacity:1!important}"
  "button.D{background:#2a1214!important;color:#ff8a80!important;border:1px solid #6b2226}"
  "button[name=refresh]{background:#1a1e25!important;color:#eef1f6!important;border:1px solid #2c323c}"
  "input:not([type=checkbox]):not([type=radio]),select{background:#0e1116;color:#eef1f6;border:1px solid #2c323c;"
  "border-radius:12px;padding:13px 14px;font-size:16px}"
  "input:focus{outline:none;border-color:#f5d340}"
  "label{font-size:14px;color:#8b929e}"
  ".wrap>div:has(>a[onclick]){display:flex;align-items:center;background:#15181e;border:1px solid #262b33;"
  "border-radius:12px;padding:12px;margin:7px 0}"
  ".wrap>div>a[onclick]{flex:1;color:#eef1f6!important;font-weight:600}"
  "a{color:#f5d340}"
  "body.invert .msg{background:#15181e;color:#eef1f6;border:1px solid #262b33;border-left:4px solid #3ddc84;"
  "border-radius:14px;padding:14px 16px}"
  "dl{margin:0}dt{font-size:12px;font-weight:700;color:#8b929e;margin-top:8px}dd{font-size:15px;padding:0 0 4px}"
  "progress{width:100%;accent-color:#f5d340}"
  "table{width:100%;font-size:13px;border-collapse:collapse}"
  "td,th{padding:6px 4px;border-bottom:1px solid #262b33;text-align:left}"
  "</style>"
  "<script>document.addEventListener('DOMContentLoaded',function(){"
  "var a=document.createElement('a');a.href='/';a.className='jmtop';"
  "a.innerHTML=\"<svg viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='2.4' "
  "stroke-linecap='round' stroke-linejoin='round'><path d='m15 18-6-6 6-6'/></svg><b>JM<i>-</i>01</b>\";"
  "document.body.insertBefore(a,document.body.firstChild);});</script>";
