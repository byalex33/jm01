// James's runtime settings: the things he can change from the web page at
// http://jm01.local without reflashing. No hardware code here, so this file
// also builds in the PC check (test_native).
#pragma once
#include <cstdint>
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
                               bool saved, const std::string& photoBase = "");

// Validate and apply a submitted form onto `cur`, returning the new settings.
// `field(name, out)` returns true and sets `out` when the field was submitted.
// Every value is clamped to a safe range; anything missing or invalid keeps its
// current value, and the face mask is never allowed to turn every face off.
Settings parseSettingsForm(const Settings& cur,
                           const std::function<bool(const char*, std::string&)>& field);
