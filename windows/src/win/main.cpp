// ---------------------------------------------------------------------------
//  PixelMon.exe v2 – schickt PC-Messwerte an das ESP32-C3-OLED
//
//  - eine einzelne .exe, keine Installation, Einstellungen in %APPDATA%\PixelMon
//  - Oberflaeche: lokale Webseite (nur 127.0.0.1, mit Zufalls-Token), geoeffnet als
//    Edge-App-Fenster. Der Mini-Server laeuft nur, solange das Fenster offen ist.
//  - ohne ESP: wartet ereignisgesteuert im Infobereich (keine Timer, keine Sensoren)
// ---------------------------------------------------------------------------
#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>
#include <dbt.h>
#include <wtsapi32.h>
#include <bcrypt.h>
#include <objbase.h>
#include <string>
#include <vector>
#include <set>
#include <map>
#include <cstdio>
#include <algorithm>
#include <cstring>

#include "../core/model.h"
#include "../core/http.h"
#include "../core/api.h"
#include "resource.h"
#include "config.h"
#include "sensors.h"
#include "device.h"
#include "ui_window.h"
#include "ui_html.h"

// GUID_CONSOLE_DISPLAY_STATE {6FE69556-704A-47A0-8F24-C28D936FDA47}
static const GUID kDisplayState = {0x6FE69556, 0x704A, 0x47A0, {0x8F, 0x24, 0xC2, 0x8D, 0x93, 0x6F, 0xDA, 0x47}};

enum { TM_SCAN = 1, TM_HS = 2, TM_TICK = 3, TM_CHECK = 4, TM_HTTP = 5 };
enum { WM_APP_TRAY = WM_APP + 1, WM_APP_SHOW = WM_APP + 2 };
enum class St { Idle, Handshake, Connected };

static HINSTANCE g_inst;
static HWND g_wnd;
static Engine g_eng;
static Sensors g_sens;
static SerialPort g_port;
static HttpServer g_http;
static St g_state = St::Idle;
static std::set<std::wstring> g_rejected, g_busy;
static std::wstring g_noReplyPort, g_busyPort;
static ULONGLONG g_hsStart;
static int g_hsTries, g_writeFails;
static std::string g_rx, g_fw;
static UINT g_msgTaskbarCreated;
static HICON g_icoOn, g_icoIdle;
static bool g_trayAdded;
static std::string g_html;

// Oberflaeche
static std::string g_token;
static ULONGLONG g_uiLast, g_byeAt;
static bool g_uiWasActive;

// Live-Spiegel
static std::string g_fb;
static int g_fbLed = -1;
static ULONGLONG g_fbTime, g_fbAsked;

// Benachrichtigungen bei kritischen Werten
static std::map<int, int> g_prevLevel;
static std::map<int, ULONGLONG> g_lastNotify;

// Ruhezeiten
static bool g_locked, g_monitorOff;
static int g_powerSent = -1, g_powerContrastSent = -1;

static void setStatus();
static void openUi();
static const wchar_t* T(const wchar_t* de, const wchar_t* en) { return g_eng.cfg.lang ? en : de; }
static void updateCustomKeys() {
  std::vector<std::string> k;
  for (int id = M_CUSTOM1; id <= M_CUSTOM4; id++) k.push_back(g_eng.cfg.sensorKey[id]);
  g_sens.setCustomKeys(k);
}

// ------------------------------------------------------------------ Hilfen
static bool uiActive() { return g_http.running() && GetTickCount64() - g_uiLast < 15000; }
static bool needSensors() { return g_state == St::Connected || uiActive(); }

static void ensureSensors() {
  if (needSensors() && !g_sens.running()) g_sens.start();
  if (!needSensors() && g_sens.running()) g_sens.stop();
  bool pingWanted = g_eng.cfg.on[M_PING] || !std::isnan(g_eng.cfg.warn[M_PING]) || !std::isnan(g_eng.cfg.crit[M_PING]);
  g_sens.setPing(g_sens.running() && pingWanted, g_eng.cfg.pingHost);
}

static void updateTickTimer() {
  if (needSensors()) SetTimer(g_wnd, TM_TICK, g_eng.cfg.intervalMs, nullptr);
  else KillTimer(g_wnd, TM_TICK);
}

static bool send(const std::string& s) {
  if (g_state != St::Connected) return false;
  bool ok = g_port.write(s);
  g_writeFails = ok ? 0 : g_writeFails + 1;
  return ok;
}

// Display-Zustand: 0 normal, 1 gedimmt (Nacht), 2 aus
static int desiredPower(int& contrast) {
  const Config& c = g_eng.cfg;
  contrast = 0;
  bool night = false;
  if (c.nightOn && c.nightFrom != c.nightTo) {
    LocalTime t = nowLocal();
    int m = t.hour * 60 + t.min;
    night = c.nightFrom < c.nightTo ? (m >= c.nightFrom && m < c.nightTo) : (m >= c.nightFrom || m < c.nightTo);
  }
  if ((g_locked && c.offLocked == 1) || (g_monitorOff && c.offMonitor) || (night && c.nightContrast == 0)) return 2;
  if (night) { contrast = c.nightContrast; return 1; }
  return 0;
}

static void syncPower(bool force) {
  if (g_state != St::Connected) return;
  int contrast;
  int mode = desiredPower(contrast);
  if (force || mode != g_powerSent || contrast != g_powerContrastSent) {
    send(g_eng.powerLine(mode, contrast));
    g_powerSent = mode;
    g_powerContrastSent = contrast;
  }
}

// ------------------------------------------------------------------ ESP-Verbindung
static void disconnect(bool removed) {
  KillTimer(g_wnd, TM_HS);
  g_port.close();
  g_state = St::Idle;
  g_fb.clear();
  ensureSensors();
  updateTickTimer();
  setStatus();
  if (removed && g_eng.cfg.exitOnDisconnect && !uiActive()) PostQuitMessage(0);
}

static void onConnected() {
  KillTimer(g_wnd, TM_HS);
  // "PIXELMON\t1\t2.0" -> Firmware-Version merken
  g_fw.clear();
  size_t p = g_rx.find("PIXELMON");
  if (p != std::string::npos) {
    size_t e = g_rx.find('\n', p);
    std::string l = g_rx.substr(p, e == std::string::npos ? std::string::npos : e - p);
    size_t t2 = l.rfind('\t');
    if (t2 != std::string::npos) g_fw = l.substr(t2 + 1);
    while (!g_fw.empty() && (g_fw.back() == '\r' || g_fw.back() == ' ')) g_fw.pop_back();
  }
  g_rx.clear();
  g_state = St::Connected;
  g_writeFails = 0;
  g_noReplyPort.clear();
  send(g_eng.configLine());
  if (!g_eng.cfg.greeting.empty()) send("M\t" + g_eng.cfg.greeting + "\t3\n");
  ensureSensors();
  syncPower(true);
  updateTickTimer();
  setStatus();
}

static void tryNext(const std::vector<std::wstring>& cands) {
  for (auto& p : cands) {
    if (g_port.open(p)) {
      g_busy.erase(p);
      g_state = St::Handshake;
      g_hsTries = 1;
      g_hsStart = GetTickCount64();
      g_rx.clear();
      g_port.write("\n?\n");
      SetTimer(g_wnd, TM_HS, 100, nullptr);
      setStatus();
      return;
    }
    g_busyPort = p;            // z. B. von einem seriellen Monitor belegt
    g_busy.insert(p);
  }
  if (!cands.empty()) SetTimer(g_wnd, TM_SCAN, 5000, nullptr);
  setStatus();
}

static void doScan() {
  KillTimer(g_wnd, TM_SCAN);
  if (g_state != St::Idle) return;
  std::wstring want = fromUtf8(g_eng.cfg.port);
  std::vector<std::wstring> cands;
  for (auto& p : listPorts()) {
    if (g_rejected.count(p.port)) continue;
    if (want == L"auto" ? p.esp : p.port == want) cands.push_back(p.port);
  }
  tryNext(cands);
}

static void rescan() {
  g_rejected.clear();
  g_noReplyPort.clear();
  if (g_state != St::Idle) disconnect(false);
  doScan();
}

static void onHandshakeTimer() {
  g_rx += g_port.readAvailable();
  if (g_rx.find("PIXELMON") != std::string::npos) { onConnected(); return; }
  if (GetTickCount64() - g_hsStart < 1200) return;
  if (g_hsTries < 3) {
    g_hsTries++;
    g_hsStart = GetTickCount64();
    g_port.write("?\n");
    return;
  }
  g_noReplyPort = g_port.port();   // nicht unsere Firmware: bis zum Neu-Einstecken ignorieren
  g_rejected.insert(g_port.port());
  KillTimer(g_wnd, TM_HS);
  g_port.close();
  g_state = St::Idle;
  doScan();
}

// Antworten vom ESP lesen (Framebuffer fuer den Live-Spiegel)
static void readEsp() {
  if (g_state != St::Connected) return;
  g_rx += g_port.readAvailable();
  size_t nl;
  while ((nl = g_rx.find('\n')) != std::string::npos) {
    std::string l = g_rx.substr(0, nl);
    g_rx.erase(0, nl + 1);
    if (l.size() >= 722 && l[0] == 'F' && l[1] == '\t') {
      g_fb = l.substr(2, 720);
      size_t t = l.find('\t', 2);
      g_fbLed = t != std::string::npos ? atoi(l.c_str() + t + 1) : -1;
      g_fbTime = GetTickCount64();
    }
  }
  if (g_rx.size() > 8192) g_rx.clear();
}

static void checkPresence() {
  KillTimer(g_wnd, TM_CHECK);
  std::set<std::wstring> present;
  for (auto& p : listPorts()) present.insert(p.port);
  for (auto it = g_rejected.begin(); it != g_rejected.end();) it = present.count(*it) ? std::next(it) : g_rejected.erase(it);
  for (auto it = g_busy.begin(); it != g_busy.end();) it = present.count(*it) ? std::next(it) : g_busy.erase(it);
  if (g_state != St::Idle && !present.count(g_port.port())) disconnect(true);
  if (g_state == St::Idle) SetTimer(g_wnd, TM_SCAN, 700, nullptr);
}

static std::string fmtVal(int id) {
  double v = metricValue(id, g_eng.rd);
  if (std::isnan(v)) return "";
  char b[32];
  snprintf(b, sizeof b, "%.0f", v);
  return b;
}

static void notifyCritical() {
  ULONGLONG now = GetTickCount64();
  for (int i = 0; i < kNumMetrics; i++) {
    int id = kMetrics[i].id, lvl = g_eng.level[id];
    if (lvl == 2 && g_prevLevel[id] < 2 && g_eng.cfg.notifyCrit && g_trayAdded &&
        (!g_lastNotify.count(id) || now - g_lastNotify[id] > 10 * 60 * 1000)) {
      g_lastNotify[id] = now;
      NOTIFYICONDATAW n{};
      n.cbSize = sizeof n;
      n.hWnd = g_wnd;
      n.uID = 1;
      n.uFlags = NIF_INFO;
      n.dwInfoFlags = NIIF_WARNING;
      bool en = g_eng.cfg.lang == 1;
      std::string name = isCustom(id) && !g_eng.cfg.sensorName[id].empty() ? g_eng.cfg.sensorName[id]
                         : en ? kMetrics[i].labelEn : kMetrics[i].name;
      std::string unit = isCustom(id) ? g_eng.cfg.sensorUnit[id] : kMetrics[i].unit;
      std::wstring title = fromUtf8(name + (en ? " is critical" : " ist kritisch"));
      char b[128];
      snprintf(b, sizeof b, en ? "%s %s (critical from %g %s)" : "%s %s (kritisch ab %g %s)", fmtVal(id).c_str(),
               unit.c_str(), g_eng.cfg.crit[id], unit.c_str());
      wcsncpy(n.szInfoTitle, title.c_str(), 63);
      wcsncpy(n.szInfo, fromUtf8(b).c_str(), 255);
      Shell_NotifyIconW(NIM_MODIFY, &n);
    }
    g_prevLevel[id] = lvl;
  }
}

static void onTick() {
  Readings r;
  g_sens.sample(r);
  g_eng.update(r);
  notifyCritical();
  if (g_state == St::Connected) {
    readEsp();
    syncPower(false);
    // Gesperrter PC: je nach Einstellung nur Uhr oder nur Pixel zeigen
    std::vector<int> only;
    if (g_locked && g_eng.cfg.offLocked == 2) only = {M_CLOCK};
    if (g_locked && g_eng.cfg.offLocked == 3) only = {M_PIXEL};
    send(g_eng.dataLine(nowLocal(), only.empty() ? nullptr : &only));
    if (g_writeFails >= 3) disconnect(true);
  }
  setStatus();   // Tooltip mit aktuellen Werten
}

// ------------------------------------------------------------------ Status / Infobereich
static std::wstring statusText() {
  switch (g_state) {
    case St::Connected: return T(L"Verbunden mit ", L"Connected to ") + g_port.port();
    case St::Handshake: return T(L"Verbinde mit ", L"Connecting to ") + g_port.port() + L" …";
    default:
      if (!g_noReplyPort.empty())
        return T(L"ESP an ", L"ESP on ") + g_noReplyPort +
               T(L" antwortet nicht – PixelMon-Firmware geflasht?", L" does not respond – is the PixelMon firmware flashed?");
      if (!g_busyPort.empty() && g_busy.count(g_busyPort))
        return g_busyPort + T(L" ist belegt (serieller Monitor offen?)", L" is busy (serial monitor open?)");
      return T(L"Warte auf den ESP32-C3 …", L"Waiting for the ESP32-C3 …");
  }
}

static void setStatus() {
  if (!g_trayAdded) return;
  NOTIFYICONDATAW n{};
  n.cbSize = sizeof n;
  n.hWnd = g_wnd;
  n.uID = 1;
  n.uFlags = NIF_ICON | NIF_TIP;
  n.hIcon = g_state == St::Connected ? g_icoOn : g_icoIdle;
  std::wstring tip = L"PixelMon – " + statusText();
  if (g_state == St::Connected) {
    auto line = [](const char* name, int w, int t) {
      std::string a = fmtVal(w), b = fmtVal(t), s;
      if (a.empty() && b.empty()) return std::string();
      s = std::string("\n") + name + ":";
      if (!a.empty()) s += " " + a + " W";
      if (!b.empty()) s += (a.empty() ? " " : ", ") + b + " °C";
      return s;
    };
    tip += fromUtf8(line("GPU", M_GPU_W, M_GPU_TEMP) + line("CPU", M_CPU_W, M_CPU_TEMP));
  }
  wcsncpy(n.szTip, tip.c_str(), 127);
  n.szTip[127] = 0;
  Shell_NotifyIconW(NIM_MODIFY, &n);
}

static void addTray() {
  NOTIFYICONDATAW n{};
  n.cbSize = sizeof n;
  n.hWnd = g_wnd;
  n.uID = 1;
  n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
  n.uCallbackMessage = WM_APP_TRAY;
  n.hIcon = g_icoIdle;
  wcscpy(n.szTip, L"PixelMon");
  g_trayAdded = Shell_NotifyIconW(NIM_ADD, &n);
  setStatus();
}

static void trayMenu() {
  HMENU m = CreatePopupMenu();
  AppendMenuW(m, MF_STRING, 1, T(L"Einstellungen öffnen", L"Open settings"));
  AppendMenuW(m, MF_STRING | MF_GRAYED, 0, statusText().c_str());
  AppendMenuW(m, MF_STRING, 2, T(L"ESP neu suchen", L"Search for ESP again"));
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, 3, T(L"Beenden", L"Exit"));
  SetMenuDefaultItem(m, 1, FALSE);
  POINT pt;
  GetCursorPos(&pt);
  SetForegroundWindow(g_wnd);
  int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_wnd, nullptr);
  PostMessageW(g_wnd, WM_NULL, 0, 0);
  DestroyMenu(m);
  if (cmd == 1) openUi();
  if (cmd == 2) rescan();
  if (cmd == 3) PostQuitMessage(0);
}

// ------------------------------------------------------------------ Oberflaeche (lokaler Webserver)
struct Host : UiHost {
  std::string token() override { return g_token; }
  std::string statusJson() override {
    const char* st = g_state == St::Connected ? "connected" : g_state == St::Handshake ? "handshake" : "idle";
    const char* reason = !g_noReplyPort.empty() ? "noreply" : (!g_busyPort.empty() && g_busy.count(g_busyPort)) ? "busy" : "wait";
    std::wstring rp = !g_noReplyPort.empty() ? g_noReplyPort : g_busyPort;
    return std::string("{\"state\":\"") + st + "\",\"text\":" + jsonStr(toUtf8(statusText())) +
           ",\"reason\":\"" + reason + "\",\"rport\":" + jsonStr(toUtf8(rp)) +
           ",\"port\":" + jsonStr(toUtf8(g_port.port())) + ",\"fw\":" + jsonStr(g_state == St::Connected ? g_fw : "") +
           ",\"ini\":" + jsonStr(toUtf8(iniPath())) + "}";
  }
  std::string sourcesJson() override {
    std::string gpu = g_sens.running() ? toUtf8(g_sens.gpuSource()) : "–";
    std::string cpu = g_sens.running() ? toUtf8(g_sens.cpuSource()) : "–";
    return "{\"gpu\":" + jsonStr(gpu) + ",\"cpu\":" + jsonStr(cpu) + ",\"cpuOk\":" + (g_sens.cpuOk() ? "true" : "false") +
           ",\"running\":" + (g_sens.running() ? "true" : "false") + ",\"nvml\":" + (g_sens.nvmlOk() ? "true" : "false") +
           ",\"gpuName\":" + jsonStr(toUtf8(g_sens.gpuName())) + ",\"cpuSrc\":\"" + g_sens.cpuCode() + "\"}";
  }
  std::string sensorsJson() override {
    g_sens.wantSensorList();
    const auto& l = g_sens.sensorList();
    bool none = g_sens.running() && !strcmp(g_sens.cpuCode(), "none") ;
    std::string o = std::string("{\"ready\":") + (!l.empty() || none ? "true" : "false") + ",\"source\":\"" +
                    g_sens.cpuCode() + "\",\"list\":[";
    for (size_t i = 0; i < l.size(); i++) {
      if (i) o += ",";
      o += "{\"key\":" + jsonStr(l[i].key) + ",\"name\":" + jsonStr(l[i].name) + ",\"hw\":" + jsonStr(l[i].hw) +
           ",\"unit\":" + jsonStr(l[i].unit) + ",\"value\":" + jsonNum(l[i].value) + "}";
    }
    return o + "]}";
  }
  std::string portsJson() override {
    std::string o = "[";
    bool first = true;
    for (auto& p : listPorts()) {
      if (!first) o += ",";
      first = false;
      o += "{\"port\":" + jsonStr(toUtf8(p.port)) + ",\"name\":" + jsonStr(toUtf8(p.name)) + ",\"esp\":" + (p.esp ? "true" : "false") + "}";
    }
    return o + "]";
  }
  std::string framebufferJson() override {
    ULONGLONG now = GetTickCount64();
    if (g_state == St::Connected && now - g_fbAsked > 150) { send("F\n"); g_fbAsked = now; }
    bool ok = g_state == St::Connected && !g_fb.empty() && now - g_fbTime < 2500;
    return std::string("{\"fb\":") + (ok ? jsonStr(g_fb) : "null") + ",\"rot\":" + std::to_string(g_eng.cfg.rotation) +
           ",\"led\":" + (ok && g_fbLed >= 0 ? std::to_string(g_fbLed) : "null") + "}";
  }
  bool autostart() override { return autostartEnabled(); }
  void setAutostart(bool on) override { ::setAutostart(on); }
  void settingsChanged(int ch) override {
    saveConfig(g_eng.cfg);
    if (ch & CH_ESP) send(g_eng.configLine());
    if (ch & CH_POWER) syncPower(true);
    if (ch & CH_INTERVAL) updateTickTimer();
    if (ch & CH_PORT) rescan();
    if (ch & CH_SENSORS) updateCustomKeys();
    if (ch & CH_LANG) setStatus();
    ensureSensors();
  }
  void action(const std::string& a, const HttpRequest& r) override {
    auto p = [&](const char* k) { auto it = r.params.find(k); return it == r.params.end() ? std::string() : it->second; };
    if (a == "rescan") rescan();
    else if (a == "ledtest") send("L\n");
    else if (a == "identify") send("I\n");
    else if (a == "goto") {
      int idx = g_eng.pageIndex(atoi(p("v").c_str()));
      if (idx >= 0) send("G\t" + std::to_string(idx) + "\n");
    } else if (a == "press") send(std::string("K\t") + (p("v") == "1" ? "1" : "0") + "\n");
    else if (a == "msg") {
      std::string t = p("v");
      for (auto& c : t) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
      if (t.size() > 90) t.resize(90);
      int s = atoi(p("s").c_str());
      send("M\t" + t + "\t" + std::to_string(s > 0 ? s : 8) + "\n");
    } else if (a == "bye") g_byeAt = GetTickCount64();
  }
  void touched() override {
    g_uiLast = GetTickCount64();
    if (!g_uiWasActive) { g_uiWasActive = true; ensureSensors(); updateTickTimer(); onTick(); }
  }
} g_host;

static std::string randomToken() {
  unsigned char b[16];
  BCryptGenRandom(nullptr, b, sizeof b, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
  static const char* hx = "0123456789abcdef";
  std::string s;
  for (unsigned char c : b) { s += hx[c >> 4]; s += hx[c & 15]; }
  return s;
}

static BOOL CALLBACK findUi(HWND h, LPARAM out) {
  wchar_t t[128];
  if (GetWindowTextW(h, t, 128) && wcsstr(t, L"PixelMon – ") && IsWindowVisible(h)) {
    *reinterpret_cast<HWND*>(out) = h;
    return FALSE;
  }
  return TRUE;
}

static std::wstring uiUrl() {
  return L"http://127.0.0.1:" + std::to_wstring(g_http.port()) + L"/?t=" + fromUtf8(g_token);
}

// Fallback, falls WebView2 fehlt: Edge als App-Fenster, sonst Standardbrowser
static void openEdgeApp() {
  std::wstring url = uiUrl();
  std::wstring args = L"--app=" + url + L" --window-size=1120,800";
  if ((INT_PTR)ShellExecuteW(nullptr, L"open", L"msedge.exe", args.c_str(), nullptr, SW_SHOWNORMAL) <= 32)
    ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

static void onUiClosed(const RECT& r) {
  g_eng.cfg.winX = r.left;
  g_eng.cfg.winY = r.top;
  g_eng.cfg.winW = r.right - r.left;
  g_eng.cfg.winH = r.bottom - r.top;
  saveConfig(g_eng.cfg);
  g_byeAt = GetTickCount64();   // Server laeuft noch kurz nach und beendet sich dann
}

static void onUiFailed() { openEdgeApp(); }

static void openUi() {
  if (uiwin::isOpen()) { uiwin::focus(); return; }
  if (g_http.running()) {
    HWND w = nullptr;                     // evtl. ist das Edge-Fallback-Fenster offen
    EnumWindows(findUi, (LPARAM)&w);
    if (w) {
      if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
      SetForegroundWindow(w);
      return;
    }
  } else {
    g_token = randomToken();
    if (!g_http.start([](const HttpRequest& r, HttpResponse& o) { handleApi(g_eng, g_host, g_html, r, o); })) {
      MessageBoxW(nullptr, T(L"Die Oberfläche konnte nicht gestartet werden (lokaler Port blockiert?).",
                             L"The user interface could not be started (local port blocked?)."), L"PixelMon", MB_ICONERROR);
      return;
    }
    SetTimer(g_wnd, TM_HTTP, 25, nullptr);
  }
  g_uiLast = GetTickCount64();
  g_byeAt = 0;
  const Config& c = g_eng.cfg;
  RECT r{c.winX, c.winY, c.winX + c.winW, c.winY + c.winH};
  HICON big = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
                                GetSystemMetrics(SM_CYICON), 0);
  uiwin::open(g_inst, uiUrl(), big, g_icoOn, r, {onUiClosed, onUiFailed});
}

static void onHttpTimer() {
  g_http.poll();
  readEsp();
  ULONGLONG now = GetTickCount64();
  bool active = uiActive();
  if (active != g_uiWasActive) { g_uiWasActive = active; ensureSensors(); updateTickTimer(); }
  // Fenster geschlossen (bye) oder lange nichts gehoert -> Server beenden
  bool bye = g_byeAt && now - g_byeAt > 3000 && now - g_uiLast > 2500;
  if (!uiwin::isOpen() && (bye || now - g_uiLast > 5 * 60 * 1000)) {
    g_http.stop();
    KillTimer(g_wnd, TM_HTTP);
    g_uiWasActive = false;
    ensureSensors();
    updateTickTimer();
    if (g_eng.cfg.exitOnDisconnect && g_state == St::Idle) PostQuitMessage(0);
  }
}

// ------------------------------------------------------------------ Hauptfenster (unsichtbar)
static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == g_msgTaskbarCreated && m) { addTray(); return 0; }
  switch (m) {
    case WM_TIMER:
      if (w == TM_SCAN) doScan();
      else if (w == TM_HS) onHandshakeTimer();
      else if (w == TM_TICK) onTick();
      else if (w == TM_CHECK) checkPresence();
      else if (w == TM_HTTP) onHttpTimer();
      return 0;
    case WM_DEVICECHANGE:
      if (w == DBT_DEVICEARRIVAL || w == DBT_DEVICEREMOVECOMPLETE || w == DBT_DEVNODES_CHANGED)
        SetTimer(h, TM_CHECK, 400, nullptr);
      return TRUE;
    case WM_WTSSESSION_CHANGE:
      if (w == WTS_SESSION_LOCK) g_locked = true;
      if (w == WTS_SESSION_UNLOCK) g_locked = false;
      syncPower(false);
      return 0;
    case WM_POWERBROADCAST:
      if (w == PBT_POWERSETTINGCHANGE) {
        auto s = reinterpret_cast<POWERBROADCAST_SETTING*>(l);
        if (IsEqualGUID(s->PowerSetting, kDisplayState) && s->DataLength >= sizeof(DWORD)) {
          g_monitorOff = *reinterpret_cast<const DWORD*>(s->Data) == 0;
          syncPower(false);
        }
      } else if (w == PBT_APMRESUMEAUTOMATIC || w == PBT_APMRESUMESUSPEND) {
        if (g_state != St::Idle) disconnect(false);
        g_rejected.clear();
        SetTimer(h, TM_SCAN, 2000, nullptr);
      }
      return TRUE;
    case WM_APP_TRAY:
      if (LOWORD(l) == WM_LBUTTONUP || LOWORD(l) == WM_LBUTTONDBLCLK) openUi();
      else if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_CONTEXTMENU) trayMenu();
      return 0;
    case WM_APP_SHOW:
      openUi();
      return 0;
    case WM_ENDSESSION:
      if (w) { g_port.close(); g_sens.stop(); }
      return 0;
  }
  return DefWindowProcW(h, m, w, l);
}

static std::string loadHtml() {
  std::string h = kUiHtml;
  return h;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmd, int) {
  g_inst = inst;
  HANDLE mtx = CreateMutexW(nullptr, TRUE, L"Local\\PixelMon_SingleInstance");
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    HWND other = FindWindowW(L"PixelMonHidden", nullptr);
    if (other) PostMessageW(other, WM_APP_SHOW, 0, 0);
    return 0;
  }
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE,
                       nullptr, EOAC_NONE, nullptr);
  g_html = loadHtml();
  bool firstRun = !loadConfig(g_eng.cfg);
  if (firstRun) saveConfig(g_eng.cfg);
  updateCustomKeys();

  int cx = GetSystemMetrics(SM_CXSMICON), cy = GetSystemMetrics(SM_CYSMICON);
  g_icoOn = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, cx, cy, 0);
  g_icoIdle = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_IDLE), IMAGE_ICON, cx, cy, 0);

  WNDCLASSEXW wc{sizeof wc};
  wc.lpfnWndProc = WndProc;
  wc.hInstance = inst;
  wc.lpszClassName = L"PixelMonHidden";
  wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP));
  RegisterClassExW(&wc);
  // normales (unsichtbares) Top-Level-Fenster: bekommt die WM_DEVICECHANGE-Broadcasts
  g_wnd = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"PixelMon", WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
  g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
  addTray();
  WTSRegisterSessionNotification(g_wnd, NOTIFY_FOR_THIS_SESSION);
  HPOWERNOTIFY pn = RegisterPowerSettingNotification(g_wnd, &kDisplayState, DEVICE_NOTIFY_WINDOW_HANDLE);

  bool tray = cmd && wcsstr(cmd, L"/tray");
  if (!tray || firstRun) openUi();
  SetTimer(g_wnd, TM_SCAN, 100, nullptr);

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }

  if (g_trayAdded) {
    NOTIFYICONDATAW n{};
    n.cbSize = sizeof n;
    n.hWnd = g_wnd;
    n.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &n);
  }
  if (pn) UnregisterPowerSettingNotification(pn);
  WTSUnRegisterSessionNotification(g_wnd);
  g_http.stop();
  g_port.close();
  g_sens.stop();
  saveConfig(g_eng.cfg);
  CoUninitialize();
  ReleaseMutex(mtx);
  CloseHandle(mtx);
  return 0;
}
