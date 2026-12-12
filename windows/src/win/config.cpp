// PixelMon – Einstellungen als INI in %APPDATA%\PixelMon (Windows)
#include "config.h"
#include <windows.h>
#include <shlobj.h>
#include <cstdio>
#include <sstream>

std::string toUtf8(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n, 0);
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
  return s;
}
std::wstring fromUtf8(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
  std::wstring w(n, 0);
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
  return w;
}

std::wstring iniPath() {
  PWSTR app = nullptr;
  std::wstring dir = L".";
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &app))) {
    dir = std::wstring(app) + L"\\PixelMon";
    CoTaskMemFree(app);
  }
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir + L"\\PixelMon.ini";
}

// Texte werden prozent-kodiert gespeichert, damit Umlaute unabhaengig von der Codepage ueberleben
static std::string enc(const std::string& s) {
  std::string o;
  for (unsigned char c : s) {
    if (isalnum(c) || c == '.' || c == '-' || c == '_' || c == ' ') o += (char)c;
    else { char b[4]; snprintf(b, sizeof b, "%%%02X", c); o += b; }
  }
  return o;
}
static std::string dec(const std::string& s) {
  std::string o;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '%' && i + 2 < s.size()) { o += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
    else o += s[i];
  }
  return o;
}

static std::string get(const std::wstring& f, const char* sec, const char* key, const char* def) {
  wchar_t buf[1024];
  GetPrivateProfileStringW(fromUtf8(sec).c_str(), fromUtf8(key).c_str(), fromUtf8(def).c_str(), buf, 1024, f.c_str());
  return toUtf8(buf);
}
static void put(const std::wstring& f, const char* sec, const char* key, const std::string& v) {
  WritePrivateProfileStringW(fromUtf8(sec).c_str(), fromUtf8(key).c_str(), fromUtf8(v).c_str(), f.c_str());
}
static double num(const std::string& s) {
  if (s.empty()) return NAN;
  char* e = nullptr;
  double v = strtod(s.c_str(), &e);
  return e != s.c_str() ? v : NAN;
}
static std::string numStr(double v) {
  if (std::isnan(v)) return "";
  char b[32];
  snprintf(b, sizeof b, "%g", v);
  return b;
}

struct IntField { const char* sec; const char* key; int Config::*ptr; };
static const IntField kInts[] = {
  {"Display", "Brightness", &Config::contrast}, {"Display", "AutoSeconds", &Config::autoSec},
  {"Display", "OffWithoutPc", &Config::offNoPc}, {"Display", "Rotation", &Config::rotation},
  {"Display", "Graph", &Config::graph}, {"Display", "GraphScale", &Config::graphScale},
  {"Display", "NightOn", &Config::nightOn}, {"Display", "NightFrom", &Config::nightFrom},
  {"Display", "NightTo", &Config::nightTo}, {"Display", "NightBrightness", &Config::nightContrast},
  {"Display", "OffWhenLocked", &Config::offLocked}, {"Display", "OffWhenMonitorOff", &Config::offMonitor},
  {"LED", "Warning", &Config::ledWarn}, {"LED", "Critical", &Config::ledCrit}, {"LED", "Normal", &Config::ledIdle},
  {"LED", "MaxBrightness", &Config::ledMax}, {"LED", "JumpToPage", &Config::jump},
  {"Button", "LongPress", &Config::longPress}, {"Button", "PixelTalk", &Config::pixelTalk},
  {"General", "IntervalMs", &Config::intervalMs}, {"General", "ExitOnDisconnect", &Config::exitOnDisconnect},
  {"General", "NetUnit", &Config::netUnit},
  {"General", "NotifyCritical", &Config::notifyCrit},
  {"General", "Language", &Config::lang},
};

bool loadConfig(Config& c) {
  std::wstring f = iniPath();
  bool exists = GetFileAttributesW(f.c_str()) != INVALID_FILE_ATTRIBUTES;
  c.defaults();
  c.lang = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_GERMAN ? 0 : 1;   // Standard: Windows-Sprache
  if (!exists) return false;
  for (auto& e : kInts) {
    std::string v = get(f, e.sec, e.key, "");
    if (!v.empty()) c.*e.ptr = atoi(v.c_str());
  }
  c.port = get(f, "General", "Port", "auto");
  c.pingHost = dec(get(f, "General", "PingHost", "1.1.1.1"));
  c.greeting = dec(get(f, "General", "Greeting", ""));
  c.winX = atoi(get(f, "Window", "X", "0").c_str());
  c.winY = atoi(get(f, "Window", "Y", "0").c_str());
  c.winW = atoi(get(f, "Window", "W", "0").c_str());
  c.winH = atoi(get(f, "Window", "H", "0").c_str());
  std::string ord = get(f, "Pages", "Order", "");
  if (!ord.empty()) {
    c.order.clear();
    std::stringstream ss(ord);
    std::string tok;
    while (std::getline(ss, tok, ',')) if (!tok.empty()) c.order.push_back(atoi(tok.c_str()));
  }
  for (int i = 0; i < kNumMetrics; i++) {
    const MetricDef& m = kMetrics[i];
    char k[32];
    snprintf(k, sizeof k, "On_%d", m.id);
    std::string v = get(f, "Pages", k, "");
    if (!v.empty()) c.on[m.id] = atoi(v.c_str()) != 0;
    snprintf(k, sizeof k, "Warn_%d", m.id);
    v = get(f, "Thresholds", k, "\x01");
    if (v != "\x01") c.warn[m.id] = num(v);
    snprintf(k, sizeof k, "Crit_%d", m.id);
    v = get(f, "Thresholds", k, "\x01");
    if (v != "\x01") c.crit[m.id] = num(v);
    snprintf(k, sizeof k, "Label_%d", m.id);
    c.label[m.id] = dec(get(f, "Labels", k, ""));
    if (isCustom(m.id)) {
      snprintf(k, sizeof k, "Sensor_%d", m.id);
      std::string v = dec(get(f, "Sensors", k, ""));
      if (!v.empty()) applySetting(c, "sensor." + std::to_string(m.id), v);
    }
  }
  c.normalize();
  // Werte in gueltige Bereiche bringen (gleiche Grenzen wie in der Oberflaeche)
  static const char* keys[] = {"contrast", "autoSec", "offNoPc", "rotation", "graph", "graphScale", "nightOn",
                               "nightFrom", "nightTo", "nightContrast", "offLocked", "offMonitor", "ledWarn",
                               "ledCrit", "ledIdle", "ledMax", "jump", "longPress", "pixelTalk", "intervalMs",
                               "exitOnDisconnect", "netUnit", "notifyCrit", "lang"};
  for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
    int v = kInts[i].ptr ? c.*kInts[i].ptr : 0;
    c.*kInts[i].ptr = v + 1;                      // erzwingt eine Aenderung ...
    applySetting(c, keys[i], std::to_string(v));  // ... damit applySetting klemmt
  }
  return true;
}

void saveConfig(const Config& c) {
  std::wstring f = iniPath();
  for (auto& e : kInts) put(f, e.sec, e.key, std::to_string(c.*e.ptr));
  put(f, "General", "Port", c.port);
  put(f, "General", "PingHost", enc(c.pingHost));
  put(f, "General", "Greeting", enc(c.greeting));
  put(f, "Window", "X", std::to_string(c.winX));
  put(f, "Window", "Y", std::to_string(c.winY));
  put(f, "Window", "W", std::to_string(c.winW));
  put(f, "Window", "H", std::to_string(c.winH));
  std::string ord;
  for (size_t i = 0; i < c.order.size(); i++) ord += (i ? "," : "") + std::to_string(c.order[i]);
  put(f, "Pages", "Order", ord);
  for (int i = 0; i < kNumMetrics; i++) {
    int id = kMetrics[i].id;
    char k[32];
    snprintf(k, sizeof k, "On_%d", id);
    put(f, "Pages", k, c.on.at(id) ? "1" : "0");
    snprintf(k, sizeof k, "Warn_%d", id);
    put(f, "Thresholds", k, numStr(c.warn.at(id)));
    snprintf(k, sizeof k, "Crit_%d", id);
    put(f, "Thresholds", k, numStr(c.crit.at(id)));
    snprintf(k, sizeof k, "Label_%d", id);
    put(f, "Labels", k, enc(c.label.at(id)));
    if (isCustom(id)) {
      snprintf(k, sizeof k, "Sensor_%d", id);
      std::string v = c.sensorKey.at(id).empty() ? "" : c.sensorKey.at(id) + "|" + c.sensorUnit.at(id) + "|" + c.sensorName.at(id);
      put(f, "Sensors", k, enc(v));
    }
  }
}

static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

bool autostartEnabled() {
  HKEY k;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
  bool ok = RegQueryValueExW(k, L"PixelMon", nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
  RegCloseKey(k);
  return ok;
}

void setAutostart(bool on) {
  HKEY k;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
  if (on) {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\" /tray";
    RegSetValueExW(k, L"PixelMon", 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()), (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
  } else {
    RegDeleteValueW(k, L"PixelMon");
  }
  RegCloseKey(k);
}
