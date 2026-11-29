// James's runtime settings: the things he can change from the web page at
// http://jm01.local without reflashing. No hardware code here, so this file
// also builds in the PC check (test_native).
#pragma once
#include <cstdint>
#include <ctime>
#include <functional>
#include <string>
#include <vector>
#include "model.h"

// The toggleable faces, in the SAME order as ROTATION[] in ui.cpp.
// Bit i of Settings::faceMask is face i.
static const int N_SETTABLE_FACES = 7;

struct Settings {
  std::string driver = "VER";     // the F1 driver James follows (3-letter code)
  int  brightDay   = 200;         // backlight 0-255 by day
  int  brightNight = 40;          // backlight 0-255 at night
  int  nightStart  = 23;          // hour (0-23) the screen dims
  int  nightEnd    = 7;           // hour (0-23) it brightens again
  int  faceSeconds = 8;           // seconds each face shows
  uint8_t faceMask = 0x7F;        // which faces are shown (all 7 on)
  int  rotation    = 0;           // screen turned clockwise in quarter turns
                                  // (0-3) from LCD_ROTATION in config.h
};

// Human names for each face, same order as the mask bits / ROTATION[].
extern const char* const kFaceNames[N_SETTABLE_FACES];

// Is a date/time within the night window? Handles a window that wraps midnight
// (start > end, e.g. 23->7) and one that does not (start < end). start == end
// means no night dimming.
bool inNightWindow(int hour, int start, int end);

// Drivers grouped by team, teams in constructor-championship order (the order
// of `teams`), teammates by their own championship position. Drivers whose team
// isn't in the table go last.
std::vector<DriverRow> sortByConstructor(std::vector<DriverRow> drivers,
                                         const std::vector<TeamRow>& teams);

// The full settings page as a self-contained HTML document (inline CSS/JS, no
// external assets, UTF-8). `drivers` is the current F1 field; when empty (first
// setup, before any download) the driver control falls back to a text box.
// `saved` shows a "saved" confirmation banner. `photoBase` is the URL folder of
// the driver photos (<photoBase><CODE>.png), loaded by the phone; "" = no photos.
std::string renderSettingsPage(const Settings& s,
                               const std::vector<DriverRow>& drivers,
                               bool saved, const std::string& photoBase = "",
                               const std::string& faceImgFmt = "");
// faceImgFmt: URL of a picture of face N with %d for N (e.g. "/face.bmp?i=%d");
// when set, each face toggle shows what that face looks like right now.

// Validate and apply a submitted form onto `cur`, returning the new settings.
// `field(name, out)` returns true and sets `out` when the field was submitted.
// Every value is clamped to a safe range; anything missing or invalid keeps its
// current value, and the face mask is never allowed to turn every face off.
Settings parseSettingsForm(const Settings& cur,
                           const std::function<bool(const char*, std::string&)>& field);

// What the home page at http://jm01.local shows. Filled by net.cpp from the
// live data; rendering is a pure function so the PC check can preview it.
struct HomeInfo {
  bool online = false;            // joined his home Wi-Fi (false = setup network)
  std::string ssid, ip, fw;
  int rssi = 0;                   // Wi-Fi signal, dBm
  uint32_t uptimeS = 0;
  time_t now = 0;
  std::string driverCode;         // his saved choice, even before F1 data arrives
  bool haveDriver = false;        // driver found in the standings
  DriverRow driver;
  float leaderPoints = 0, secondPoints = 0;
  std::string raceName, raceWhere;   // next F1 race, "" = none known
  time_t raceStart = 0;
  std::string eventName, eventCity, eventTour;   // next/current pickleball event
  time_t eventStart = 0, eventEnd = 0;           // end exclusive (UK midnight after)
};

std::string renderHomePage(const HomeInfo& i, const std::string& photoBase = "");

// Extra <head> for WiFiManager's own pages (Wi-Fi setup, info): the same dark
// theme and a bar linking back to the home page. Must outlive the portal.
extern const char kWmHeadElement[];
