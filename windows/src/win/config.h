// PixelMon – Einstellungen als INI in %APPDATA%\PixelMon (Windows)
#pragma once
#include "../core/model.h"
#include <string>

std::wstring iniPath();
bool loadConfig(Config& c);        // false = noch keine Datei (erster Start)
void saveConfig(const Config& c);
bool autostartEnabled();
void setAutostart(bool on);
std::string toUtf8(const std::wstring& w);
std::wstring fromUtf8(const std::string& s);
