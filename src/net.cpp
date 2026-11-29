#include "net.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WiFiManager.h>
#include <WebServer.h>
#include <ArduinoJson.h>
#include <esp_ota_ops.h>
#include <esp_heap_caps.h>
#include "config.h"
#include "parse.h"
#include "settings.h"
#include "ca_roots.h"

static AppData* D;
static UiState* S;
static SemaphoreHandle_t lock;
static Preferences prefs;
static WiFiManager wm;

static bool portalOpen = false, lanPortal = false, timeStarted = false;
static uint32_t portalSince = 0;
static volatile bool healthy = false;       // set after the first successful download
static bool pendingVerify = false;          // running a freshly installed update

void dataLock()   { if (!lock) lock = xSemaphoreCreateMutex(); xSemaphoreTake(lock, portMAX_DELAY); }
void dataUnlock() { xSemaphoreGive(lock); }

// Arduino would mark a new update as good straight away; we confirm it ourselves
// once it has connected and downloaded data (see netLoop).
extern "C" bool verifyRollbackLater() { return true; }

// ---------------------------------------------------------------------
//  Settings: stored in NVS, edited from the web page at http://jm01.local
// ---------------------------------------------------------------------
static void loadSettings() {
  Settings c;
  c.driver      = prefs.getString("driver", DEFAULT_DRIVER).c_str();
  c.brightDay   = prefs.getInt("brightDay",   BRIGHTNESS_DAY);
  c.brightNight = prefs.getInt("brightNight", BRIGHTNESS_NIGHT);
  c.nightStart  = prefs.getInt("nightStart",  NIGHT_START_HOUR);
  c.nightEnd    = prefs.getInt("nightEnd",    NIGHT_END_HOUR);
  c.faceSeconds = prefs.getInt("faceSeconds", FACE_SECONDS);
  c.faceMask    = (uint8_t)prefs.getInt("faceMask", 0x7F);
  c.rotation    = prefs.getInt("rotation", 0) & 3;
  dataLock(); S->cfg = c; dataUnlock();
}

static void saveSettings(const Settings& c) {
  prefs.putString("driver", c.driver.c_str());
  prefs.putInt("brightDay",   c.brightDay);
  prefs.putInt("brightNight", c.brightNight);
  prefs.putInt("nightStart",  c.nightStart);
  prefs.putInt("nightEnd",    c.nightEnd);
  prefs.putInt("faceSeconds", c.faceSeconds);
  prefs.putInt("faceMask",    c.faceMask);
  prefs.putInt("rotation",    c.rotation);
  dataLock(); S->cfg = c; dataUnlock();
  Serial.printf("[settings] driver=%s bright=%d/%d night=%02d-%02d sec=%d faces=0x%02X rot=%d\n",
                c.driver.c_str(), c.brightDay, c.brightNight, c.nightStart, c.nightEnd,
                c.faceSeconds, c.faceMask, c.rotation * 90);
}

// GET /settings - the page, with the current F1 field for the driver dropdown
static void handleSettingsGet() {
  dataLock();
  Settings c = S->cfg;
  std::vector<DriverRow> drivers = sortByConstructor(D->drivers, D->teams);
  dataUnlock();
  bool saved = wm.server->hasArg("saved");
  std::string html = renderSettingsPage(c, drivers, saved, PHOTO_BASE, "/face.bmp?i=%d");
  wm.server->sendHeader("Cache-Control", "no-store");
  wm.server->send(200, "text/html; charset=utf-8", html.c_str());
}

// GET /face.bmp?i=N - face N drawn right now by the display's own code, as a
// 16-bit BMP (no encoder needed: the pixels go out as they are).
static void handleFaceImage() {
  static uint16_t* px = nullptr;                       // 115 KB in PSRAM, kept for next time
  if (!px) px = (uint16_t*)heap_caps_malloc(240 * 240 * 2, MALLOC_CAP_SPIRAM);
  int i = wm.server->hasArg("i") ? wm.server->arg("i").toInt() : -1;
  if (!px || !uiRenderFace(i, px)) { wm.server->send(404, "text/plain", "no such face"); return; }
  // BITMAPFILEHEADER + BITMAPINFOHEADER (BI_BITFIELDS, top-down rows) + RGB565 masks
  uint8_t hd[66] = {0};
  auto u16 = [&](int o, uint32_t v) { hd[o] = (uint8_t)v; hd[o + 1] = (uint8_t)(v >> 8); };
  auto u32 = [&](int o, uint32_t v) { u16(o, v & 0xFFFF); u16(o + 2, v >> 16); };
  const uint32_t bytes = 240 * 240 * 2;
  hd[0] = 'B'; hd[1] = 'M'; u32(2, sizeof hd + bytes); u32(10, sizeof hd);
  u32(14, 40); u32(18, 240); u32(22, (uint32_t)-240); u16(26, 1); u16(28, 16); u32(30, 3); u32(34, bytes);
  u32(54, 0xF800); u32(58, 0x07E0); u32(62, 0x001F);
  wm.server->sendHeader("Cache-Control", "no-store");
  wm.server->setContentLength(sizeof hd + bytes);
  wm.server->send(200, "image/bmp", "");
  wm.server->sendContent((const char*)hd, sizeof hd);
  for (uint32_t off = 0; off < bytes; off += 4800)
    wm.server->sendContent((const char*)px + off, std::min<uint32_t>(4800, bytes - off));
}

// GET / - the home page (replaces WiFiManager's button menu)
static void handleHome() {
  HomeInfo i;
  i.online = WiFi.status() == WL_CONNECTED;
  i.ssid = WiFi.SSID().c_str();
  i.rssi = WiFi.RSSI();
  i.ip = (i.online ? WiFi.localIP() : WiFi.softAPIP()).toString().c_str();
  i.fw = FW_VERSION;
  i.uptimeS = millis() / 1000;
  i.now = time(nullptr);
  dataLock();
  i.driverCode = S->cfg.driver;
  for (auto& r : D->drivers) if (r.code == i.driverCode) { i.haveDriver = true; i.driver = r; }
  if (D->drivers.size() > 1) { i.leaderPoints = D->drivers[0].points; i.secondPoints = D->drivers[1].points; }
  if (i.now > 1700000000) {   // clock synced: work out what's next
    for (auto& r : D->races)
      if (!r.sessions.empty() && r.sessions.back().start + 3 * 3600 > i.now) {
        i.raceName = r.shortName; i.raceWhere = r.locality; i.raceStart = r.sessions.back().start; break;
      }
    for (auto& e : D->events)
      if (e.end > i.now) {
        i.eventName = e.name; i.eventCity = e.city; i.eventTour = e.tour;
        i.eventStart = e.start; i.eventEnd = e.end; break;
      }
  }
  dataUnlock();
  std::string html = renderHomePage(i, PHOTO_BASE);
  wm.server->sendHeader("Cache-Control", "no-store");
  wm.server->send(200, "text/html; charset=utf-8", html.c_str());
}

// POST /settings - validate, store, then redirect back to the page (PRG)
static void handleSettingsPost() {
  auto field = [](const char* name, std::string& out) -> bool {
    if (!wm.server->hasArg(name)) return false;
    out = wm.server->arg(name).c_str();
    return true;
  };
  dataLock(); Settings cur = S->cfg; dataUnlock();
  Settings next = parseSettingsForm(cur, field);
  saveSettings(next);
  wm.server->sendHeader("Location", "/settings?saved=1");
  wm.server->send(303, "text/plain", "");
}

// registered on WiFiManager's own port-80 server, so the page works on both
// the home network and the JM-01-SETUP network
static void bindSettingsRoutes() {
  // registered before WiFiManager's own routes, so this "/" wins over its menu
  wm.server->on("/",         HTTP_GET,  handleHome);
  wm.server->on("/settings", HTTP_GET,  handleSettingsGet);
  wm.server->on("/face.bmp", HTTP_GET,  handleFaceImage);
  wm.server->on("/settings", HTTP_POST, handleSettingsPost);
}

static void startPortal() {
  Serial.println("[wifi] opening setup network " SETUP_AP_NAME);
  wm.setConfigPortalBlocking(false);
  wm.startConfigPortal(SETUP_AP_NAME);
  portalOpen = true; portalSince = millis();
  S->mode = Mode::Setup;
}

static void onConnected() {
  Serial.printf("[wifi] connected, IP %s\n", WiFi.localIP().toString().c_str());
  if (S->mode == Mode::Setup) S->mode = Mode::Faces;
  if (!timeStarted) { configTzTime(TIMEZONE, "pool.ntp.org", "time.google.com"); timeStarted = true; }
  if (!lanPortal) {
    MDNS.begin(MDNS_NAME);
    wm.startWebPortal();                     // settings page on his network: http://jm01.local
    MDNS.addService("http", "tcp", 80);
    lanPortal = true;
  }
}

// ---------------------------------------------------------------------
//  HTTPS downloads (background task)
// ---------------------------------------------------------------------
static bool repoConfigured() { return strcmp(GH_OWNER, "YOUR-GITHUB-NAME") != 0; }

static bool getJson(const char* url, JsonDocument& doc, JsonDocument* filter = nullptr) {
  WiFiClientSecure client;
  client.setCACert(CA_ROOTS);
  HTTPClient http;
  http.setTimeout(15000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(client, url)) return false;
  http.addHeader("User-Agent", DEVICE_NAME "/" FW_VERSION);
  http.addHeader("Accept", "application/json");
  int code = http.GET();
  bool ok = false;
  if (code == 200) {
    String body = http.getString();
    DeserializationError e = filter ? deserializeJson(doc, body, DeserializationOption::Filter(*filter))
                                    : deserializeJson(doc, body);
    ok = !e;
    if (e) Serial.printf("[net] JSON error %s for %s\n", e.c_str(), url);
  } else {
    Serial.printf("[net] HTTP %d for %s\n", code, url);
  }
  http.end();
  return ok;
}

static bool fetchSchedule() {
  if (!repoConfigured()) { Serial.println("[net] set GH_OWNER in config.h to load schedule.json"); return false; }
  JsonDocument doc;
  if (!getJson(SCHEDULE_URL, doc)) return false;
  dataLock(); AppData tmp = *D; dataUnlock();
  if (!parseSchedule(doc.as<JsonVariantConst>(), tmp)) return false;
  dataLock(); D->events = tmp.events; D->seeds = tmp.seeds; D->scheduleOk = true; dataUnlock();
  Serial.printf("[net] schedule: %u events\n", (unsigned)tmp.events.size());
  return true;
}

static bool fetchF1() {
  dataLock(); AppData tmp = *D; dataUnlock();
  bool ok = true;
  {
    JsonDocument doc;
    ok &= getJson(F1_BASE "/driverStandings.json", doc) && parseDriverStandings(doc.as<JsonVariantConst>(), tmp);
  }
  {
    JsonDocument doc;
    ok &= getJson(F1_BASE "/constructorStandings.json", doc) && parseConstructorStandings(doc.as<JsonVariantConst>(), tmp);
  }
  {
    // keep only what the faces use: the full season file is ~15 KB
    JsonDocument filter;
    JsonObject r = filter["MRData"]["RaceTable"]["Races"].add<JsonObject>();
    r["round"] = true; r["raceName"] = true; r["date"] = true; r["time"] = true;
    r["Circuit"]["Location"]["locality"] = true; r["Qualifying"] = true; r["Sprint"] = true;
    JsonDocument doc;
    ok &= getJson(F1_BASE ".json", doc, &filter) && parseRaces(doc.as<JsonVariantConst>(), tmp);
  }
  {
    JsonDocument filter;
    JsonObject res = filter["MRData"]["RaceTable"]["Races"][0]["Results"].add<JsonObject>();
    res["position"] = true; res["Driver"]["code"] = true;
    JsonDocument doc;
    ok &= getJson(F1_BASE "/last/results.json", doc, &filter) && parseLastResults(doc.as<JsonVariantConst>(), tmp);
  }
  dataLock();
  D->drivers = tmp.drivers; D->teams = tmp.teams; D->standingsRound = tmp.standingsRound;
  D->standingsOk = tmp.standingsOk; D->races = tmp.races; D->racesOk = tmp.racesOk; D->lastResults = tmp.lastResults;
  dataUnlock();
  Serial.printf("[net] F1: %u races, %u drivers, %u teams\n", (unsigned)tmp.races.size(), (unsigned)tmp.drivers.size(), (unsigned)tmp.teams.size());
  return ok;
}

// His driver's photo (drivers/v1/<CODE>.bin, ~19 KB). Optional: a failure only
// means the face shows without a photo, so it never counts towards `healthy`.
// Returns the HTTP code (200 = loaded), or -1 for a network/format error.
static int fetchPhoto(const std::string& code) {
  std::string url = std::string(PHOTO_BASE) + code + ".bin";
  WiFiClientSecure client;
  client.setCACert(CA_ROOTS);
  HTTPClient http;
  http.setTimeout(15000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(client, url.c_str())) return -1;
  http.addHeader("User-Agent", DEVICE_NAME "/" FW_VERSION);
  int status = http.GET();
  int result = status == 200 ? -1 : status;
  int len = http.getSize();
  if (status == 200 && len > 12 && (size_t)len <= PHOTO_MAX_BYTES) {
    std::vector<uint8_t> buf(len);
    WiFiClient* s = http.getStreamPtr();
    size_t got = 0;
    uint32_t t0 = millis();
    while (got < (size_t)len && http.connected() && millis() - t0 < 15000) {
      size_t n = s->available() ? s->readBytes(buf.data() + got, len - got) : 0;
      if (n) got += n; else delay(5);
    }
    auto photo = got == (size_t)len ? parseDriverPhoto(code, buf.data(), got) : nullptr;
    if (photo) {
      dataLock(); D->photo = photo; dataUnlock();
      Serial.printf("[net] photo %s %dx%d\n", code.c_str(), photo->w, photo->h);
      result = 200;
    } else {
      Serial.printf("[net] bad photo file for %s (%u of %d bytes)\n", code.c_str(), (unsigned)got, len);
    }
  } else {
    Serial.printf("[net] photo %s: HTTP %d, %d bytes\n", code.c_str(), status, len);
  }
  http.end();
  return result;
}

// ---------------------------------------------------------------------
//  Over-the-air update from GitHub releases
// ---------------------------------------------------------------------
static bool newer(const char* tag, const char* cur) {
  int a[3] = {0}, b[3] = {0};
  sscanf(tag[0] == 'v' || tag[0] == 'V' ? tag + 1 : tag, "%d.%d.%d", &a[0], &a[1], &a[2]);
  sscanf(cur, "%d.%d.%d", &b[0], &b[1], &b[2]);
  for (int i = 0; i < 3; i++) if (a[i] != b[i]) return a[i] > b[i];
  return false;
}

static void otaCheck() {
  if (!repoConfigured()) return;
  JsonDocument filter;
  filter["tag_name"] = true;
  JsonObject asset = filter["assets"].add<JsonObject>();
  asset["name"] = true; asset["browser_download_url"] = true;
  JsonDocument doc;
  if (!getJson(RELEASES_URL, doc, &filter)) return;
  const char* tag = doc["tag_name"] | "";
  String url;
  for (JsonVariantConst a : doc["assets"].as<JsonArrayConst>())
    if (strcmp(a["name"] | "", OTA_ASSET_NAME) == 0) url = a["browser_download_url"] | "";
  Serial.printf("[ota] latest release %s, running %s\n", tag, FW_VERSION);
  if (!*tag || url.isEmpty() || !newer(tag, FW_VERSION)) return;
  // a release that was installed and then rolled back is not tried again,
  // otherwise a bad release would install, fail, roll back and repeat forever
  if (prefs.getString("trying", "") == tag) { Serial.printf("[ota] %s was rolled back before, skipping\n", tag); return; }

  S->otaFrom = "v" FW_VERSION;
  S->otaTo = (tag[0] == 'v' || tag[0] == 'V') ? tag : (std::string("v") + tag);
  S->otaPct = 0; S->otaPhase = 0; S->mode = Mode::Updating;

  WiFiClientSecure client;
  client.setCACert(CA_ROOTS);
  httpUpdate.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);   // GitHub redirects assets to its CDN
  httpUpdate.rebootOnUpdate(false);
  httpUpdate.onProgress([](int cur, int total) {
    if (total > 0) S->otaPct = (int)((int64_t)cur * 100 / total);
    if (cur >= total) S->otaPhase = 1;
  });
  prefs.putString("trying", tag);
  t_httpUpdate_return r = httpUpdate.update(client, url);
  if (r == HTTP_UPDATE_OK) {
    Serial.println("[ota] installed, restarting");
    S->otaPct = 100; S->otaPhase = 2;
    delay(2000);
    ESP.restart();
  }
  prefs.remove("trying");                      // download failed: fine to try again later
  Serial.printf("[ota] failed: %s\n", httpUpdate.getLastErrorString().c_str());
  S->mode = Mode::Faces;
}

static void netTask(void*) {
  uint32_t nextSchedule = 0, nextF1 = 0, nextOta = millis() + 60000;   // first update check a minute after boot
  uint32_t nextPhoto = 0;
  std::string photoFor;          // driver the last photo attempt was for
  int lastOtaDay = -1;
  for (;;) {
    if (WiFi.status() == WL_CONNECTED) {
      uint32_t t = millis();
      if ((int32_t)(t - nextSchedule) >= 0) {
        bool ok = fetchSchedule();
        nextSchedule = t + (ok ? SCHEDULE_REFRESH_MIN * 60000UL : 120000UL);
        if (ok) healthy = true;
      }
      if ((int32_t)(t - nextF1) >= 0) {
        bool ok = fetchF1();
        nextF1 = t + (ok ? F1_REFRESH_MIN * 60000UL : 120000UL);
        if (ok) healthy = true;
      }
      // his driver's photo: at once when he picks someone new, then daily
      // (a team change brings a new photo); no photo yet = try again later
      dataLock(); std::string want = S->cfg.driver; dataUnlock();
      if (want != photoFor || (int32_t)(t - nextPhoto) >= 0) {
        if (want != photoFor) { dataLock(); D->photo.reset(); dataUnlock(); }
        photoFor = want;
        int r = repoConfigured() ? fetchPhoto(want) : 404;
        nextPhoto = t + (r == 200 ? 24 * 3600000UL : r == 404 ? 6 * 3600000UL : 600000UL);
      }
      // update check: once a minute after boot, then daily at 03:xx UK time
      time_t now = time(nullptr); struct tm tm; localtime_r(&now, &tm);
      bool nightly = now > 1700000000 && tm.tm_hour == OTA_CHECK_HOUR && tm.tm_yday != lastOtaDay;
      if (((nextOta && (int32_t)(t - nextOta) >= 0) || nightly) && !pendingVerify) {
        nextOta = 0;
        if (nightly) lastOtaDay = tm.tm_yday;
        otaCheck();
      }
    }
    vTaskDelay(pdMS_TO_TICKS(2000));
  }
}

// ---------------------------------------------------------------------
void netBegin(AppData* data, UiState* state) {
  D = data; S = state;
  if (!lock) lock = xSemaphoreCreateMutex();

  prefs.begin("jm01", false);
  loadSettings();

  // was this boot the first run of a new over-the-air update?
  esp_ota_img_states_t st;
  if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK)
    pendingVerify = (st == ESP_OTA_IMG_PENDING_VERIFY);
  if (pendingVerify) Serial.println("[ota] new version: waiting until it proves it works");

  WiFi.mode(WIFI_STA);
  WiFi.setHostname(MDNS_NAME);
  wm.setTitle(DEVICE_NAME);
  wm.setDarkMode(true);
  wm.setCustomHeadElement(kWmHeadElement);       // our theme + a home link on its Wi-Fi/info pages
  wm.setWebServerCallback(bindSettingsRoutes);   // add /settings to WiFiManager's server
  wm.setCustomMenuHTML("<form action='/settings' method='get'><button>Settings</button></form><br/>");
  static std::vector<const char*> menu = {"custom", "wifi", "info", "restart"};
  wm.setMenu(menu);
  wm.setConnectTimeout(20);
  wm.setConfigPortalTimeout(WIFI_RETRY_PORTAL_MIN * 60);
  wm.setConfigPortalBlocking(false);

  if (wm.autoConnect(SETUP_AP_NAME)) onConnected();     // saved Wi-Fi works
  else { portalOpen = true; portalSince = millis(); S->mode = Mode::Setup; }

  xTaskCreatePinnedToCore(netTask, "net", 16384, nullptr, 1, nullptr, 0);
}

void netLoop() {
  wm.process();                                 // setup portal or LAN settings page
  bool up = WiFi.status() == WL_CONNECTED;
  S->online = up;

  if (portalOpen) {
    if (up) { portalOpen = false; onConnected(); }
    else if (!wm.getConfigPortalActive()) {     // portal timed out: try saved Wi-Fi again
      portalOpen = false;
      Serial.println("[wifi] setup timed out, retrying saved Wi-Fi");
      WiFi.mode(WIFI_STA); WiFi.begin();
      portalSince = millis();
    }
  } else if (!up) {
    // Wi-Fi dropped (router reboot etc). The ESP32 reconnects by itself; if it is still
    // down after 2 minutes, open the setup network, which retries Wi-Fi after a few minutes.
    if (millis() - portalSince > 120000UL) {
      if (lanPortal) { wm.stopWebPortal(); lanPortal = false; }
      startPortal();
    }
  } else {
    portalSince = millis();
    if (!lanPortal) onConnected();
  }

  // a fresh update counts as good once it has downloaded data and run for a while
  if (pendingVerify) {
    if (healthy && millis() > HEALTHY_AFTER_SEC * 1000UL) {
      esp_ota_mark_app_valid_cancel_rollback();
      prefs.remove("trying");
      pendingVerify = false;
      Serial.println("[ota] new version confirmed");
    } else if (millis() > 10 * 60000UL) {
      Serial.println("[ota] new version never got online, rolling back");
      esp_ota_mark_app_invalid_rollback_and_reboot();
    }
  }
}
