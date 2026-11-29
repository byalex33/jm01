// JM-01: pickleball + F1 desk display for James.
// Board: Waveshare ESP32-S3-LCD-1.28 (round GC9A01, 240 x 240).
#include <Arduino.h>
#include <Preferences.h>
#include "config.h"
#include "display.h"
#include "ui.h"
#include "net.h"

static AppData data;
static UiState state;

static void applyBrightness() {
  static int last = -1;
  time_t now = time(nullptr);
  struct tm t; localtime_r(&now, &t);
  bool night = now > 1700000000 && inNightWindow(t.tm_hour, state.cfg.nightStart, state.cfg.nightEnd);
  int v = night ? state.cfg.brightNight : state.cfg.brightDay;
  if (v != last) { displayBrightness(v); last = v; }
}

// follows the settings page; also called before the splash so it's upright
static void applyRotation(int q) {
  static int last = -1;
  if (q != last) { displayRotation(q); last = q; }
}

void setup() {
  Serial.begin(115200);
  Serial.printf("\n%s firmware %s\n", DEVICE_NAME, FW_VERSION);
  setenv("TZ", TIMEZONE, 1);       // UK time for every date calculation
  tzset();

  displayBegin();
  {   // read the saved rotation now; netBegin (which loads the rest) runs after the splash
    Preferences p;
    if (p.begin("jm01", true)) { applyRotation(p.getInt("rotation", 0) & 3); p.end(); }
  }
  uiBegin(&data, &state);
  displayBrightness(state.cfg.brightDay);

  // startup splash (plays before netBegin, which can block during Wi-Fi connect)
  for (uint32_t t0 = millis();;) {
    uint32_t e = millis() - t0;
    uiDrawBoot(e);
    displayLoop();
    if (e >= uiBootMs()) break;
    delay(16);
  }

  netBegin(&data, &state);
}

void loop() {
  netLoop();
  uiLoop();
  displayLoop();
  applyBrightness();
  applyRotation(state.cfg.rotation);
  delay(5);
}
