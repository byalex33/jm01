// Small HTML helpers shared by the device's web pages (settings.cpp, home.cpp).
// No hardware code, so the pages also build in the PC check.
#pragma once
#include <string>

void webEsc(std::string& out, const std::string& in);          // HTML-escape and append
void webAppendf(std::string& out, const char* fmt, ...);       // printf-append (512 bytes max)
// <!doctype> .. <style> plus the shared dark theme; the caller adds its own CSS
// and then "</style></head>".
void webPageStart(std::string& h, const char* title);
