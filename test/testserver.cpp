// Linux-Testserver: echter App-Kern (Engine, HTTP, API) + emulierter ESP mit echtem Firmware-Code
extern "C" {
#include "u8g2.h"
}
#include <cstdio>
#include <cmath>
#include <string>
#include <thread>
#include <chrono>
#include <deque>
#include "../windows/src/core/model.h"
#include "../windows/src/core/http.h"
#include "../windows/src/core/api.h"
#include "../firmware/src/companion.h"
#include "../firmware/src/monitor.h"
#include "ui_html.h"

struct U8G2 {
  u8g2_t u;
  U8G2() { u8g2_Setup_ssd1306_72x40_er_f(&u, U8G2_R0, u8x8_byte_empty, u8x8_dummy_cb); u8g2_InitDisplay(&u); }
  void clearBuffer() { u8g2_ClearBuffer(&u); }
  void drawBox(int x,int y,int w,int h){ u8g2_DrawBox(&u,x,y,w,h); }
  void drawPixel(int x,int y){ u8g2_DrawPixel(&u,x,y); }
  void drawLine(int a,int b,int c,int d){ u8g2_DrawLine(&u,a,b,c,d); }
  void setDrawColor(int c){ u8g2_SetDrawColor(&u,c); }
  void setFont(const uint8_t* f){ u8g2_SetFont(&u,f); }
  void drawStr(int x,int y,const char*s){ u8g2_DrawStr(&u,x,y,s); }
  void drawUTF8(int x,int y,const char*s){ u8g2_DrawUTF8(&u,x,y,s); }
  int getStrWidth(const char*s){ return u8g2_GetStrWidth(&u,s); }
  int getUTF8Width(const char*s){ return u8g2_GetUTF8Width(&u,s); }
  uint8_t* getBufferPtr(){ return u8g2_GetBufferPtr(&u); }
  void setRot(int r){ u8g2_SetDisplayRotation(&u, r==2 ? U8G2_R2 : U8G2_R0); }
};

static uint64_t ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// ---- emulierter ESP (vereinfachte Kopie der loop() aus firmware/src/main.cpp)
struct Esp {
  U8G2 d; Monitor mon; Brain brain; uint8_t led = 0; bool displayOn = true, localOff = false, lastPc = false;
  uint32_t pcChangeT = 0; int rot = 0; std::string lastFb;
  std::deque<std::string> inbox;
  void begin(uint32_t now) { brain.begin(now, 42); }
  void frame(uint32_t now) {
    while (!inbox.empty()) { std::string l = inbox.front(); inbox.pop_front(); std::vector<char> b(l.begin(), l.end()); b.push_back(0);
      mon.handleLine(b.data(), now); }
    if (mon.cfg.rotation != rot) { rot = mon.cfg.rotation; d.setRot(rot); }
    brain.setTalk(mon.cfg.pixelTalk);
    mon.tick(now);
    bool pc = mon.pcOn;
    if (pc != lastPc) { brain.setPc(pc); lastPc = pc; pcChangeT = now; localOff = false; }
    int8_t vp = mon.virtPress; mon.virtPress = -1;
    if (vp >= 0) { if (localOff) localOff = false; else if (vp == 0) mon.nextPage(now);
      else switch (mon.cfg.longPress) { case 1: localOff = true; break; case 2: mon.gotoPixel(now); break; case 3: mon.prevPage(now); break; default: mon.toggleAuto(now); } }
    displayOn = true;
    if (pc) {
      if (mon.msgNew) { mon.msgNew = false; brain.message(mon.msg, mon.msgUntil - now); }
      brain.pcData(mon.load, mon.alert); brain.update(now, false);
      bool face = now - pcChangeT < 1600 || mon.active(mon.msgUntil, now);
      if (face || !mon.draw(d, now)) drawFace(d, brain.f, u8g2_font_5x7_tf);
      led = mon.ledLevel(now);
      if (mon.active(mon.identifyUntil, now)) { if ((now / 250) & 1) { d.setDrawColor(2); d.drawBox(0,0,72,40); d.setDrawColor(1);} led = 255; }
      if (localOff || mon.powerMode == 2) { displayOn = false; led = 0; }
    } else { brain.update(now, false); drawFace(d, brain.f, u8g2_font_5x7_tf); led = brain.led; }
    led = (uint8_t)((uint16_t)led * mon.cfg.ledMax / 255);
    if (!displayOn) d.clearBuffer();
    static const char* hx = "0123456789abcdef"; std::string h; const uint8_t* b = d.getBufferPtr();
    for (int i = 0; i < 360; i++) { h += hx[b[i] >> 4]; h += hx[b[i] & 15]; }
    lastFb = h;
  }
};

Engine eng; Esp esp; std::string token = "testtoken123";
uint64_t t0 = ms();
std::vector<std::string> sentLog;

struct Host : UiHost {
  std::string token() override { return ::token; }
  bool off = false;
  struct F { std::string key, name, hw, unit; double v; };
  std::vector<F> fake = {
    {"lhm:/amdcpu/0/power/0", "Package (Power)", "AMD Ryzen 5 5600X", "W", 52.3},
    {"lhm:/amdcpu/0/temperature/2", "Core (Tctl/Tdie) (Temperature)", "AMD Ryzen 5 5600X", "°""C", 63.4},
    {"lhm:/lpc/nct6798d/fan/1", "Fan #2 (Fan)", "Nuvoton NCT6798D", "RPM", 1180},
    {"lhm:/lpc/nct6798d/temperature/0", "CPU Core (Temperature)", "Nuvoton NCT6798D", "°""C", 41},
    {"lhm:/gpu-nvidia/0/temperature/2", "GPU Hot Spot (Temperature)", "NVIDIA GeForce RTX 3060", "°""C", 79.5},
    {"lhm:/ram/load/0", "Memory (Load)", "Generic Memory", "%", 45.8}};
  std::string statusJson() override { if (off) return "{\"state\":\"idle\",\"text\":\"Warte auf den ESP32-C3 …\",\"reason\":\"wait\",\"rport\":\"\",\"port\":\"\",\"fw\":\"\",\"ini\":\"\"}"; return "{\"state\":\"connected\",\"text\":\"Verbunden mit COM7\",\"reason\":\"wait\",\"rport\":\"\",\"port\":\"COM7\",\"fw\":\"2.2\",\"ini\":\"C:\\\\Users\\\\Dennis\\\\AppData\\\\Roaming\\\\PixelMon\\\\PixelMon.ini\"}"; }
  std::string sourcesJson() override { return std::string("{\"gpu\":\"x\",\"cpu\":\"x\",\"cpuOk\":") + (off ? "false" : "true") + ",\"running\":true,\"nvml\":true,\"gpuName\":\"NVIDIA GeForce RTX 3060\",\"cpuSrc\":\"" + (off ? "none" : "lhm") + "\"}"; }
  std::string sensorsJson() override {
    if (off) return "{\"ready\":true,\"source\":\"none\",\"list\":[]}";
    std::string o = "{\"ready\":true,\"source\":\"lhm\",\"list\":[";
    for (size_t i = 0; i < fake.size(); i++) { if (i) o += ","; o += "{\"key\":" + jsonStr(fake[i].key) + ",\"name\":" + jsonStr(fake[i].name) + ",\"hw\":" + jsonStr(fake[i].hw) + ",\"unit\":" + jsonStr(fake[i].unit) + ",\"value\":" + jsonNum(fake[i].v) + "}"; }
    return o + "]}";
  }
  std::string portsJson() override { return "[{\"port\":\"COM7\",\"name\":\"USB Serial Device (COM7)\",\"esp\":true},{\"port\":\"COM3\",\"name\":\"CH340 (COM3)\",\"esp\":false}]"; }
  std::string framebufferJson() override { if (off) return "{\"fb\":null,\"rot\":0,\"led\":null}"; return "{\"fb\":\"" + esp.lastFb + "\",\"rot\":" + std::to_string(eng.cfg.rotation) + ",\"led\":" + std::to_string(esp.led) + "}"; }
  bool as = true;
  bool autostart() override { return as; }
  void setAutostart(bool on) override { as = on; }
  void settingsChanged(int ch) override { if (ch & CH_ESP) toEsp(eng.configLine()); }
  void action(const std::string& a, const HttpRequest& r) override {
    auto p = [&](const char* k) { auto it = r.params.find(k); return it == r.params.end() ? std::string() : it->second; };
    if (a == "simoff") off = !off; else if (a == "goto") { int i = eng.pageIndex(atoi(p("v").c_str())); if (i >= 0) toEsp("G\t" + std::to_string(i) + "\n"); } else if (a == "ledtest") toEsp("L\n"); else if (a == "identify") toEsp("I\n");
    else if (a == "press") toEsp(std::string("K\t") + (p("v") == "1" ? "1" : "0") + "\n");
    else if (a == "msg") toEsp("M\t" + p("v") + "\t8\n");
    fprintf(stderr, "ACTION %s %s\n", a.c_str(), p("v").c_str());
  }
  void touched() override {}
  void toEsp(const std::string& l) { sentLog.push_back(l); std::string x = l; if (!x.empty() && x.back() == '\n') x.pop_back(); esp.inbox.push_back(x); }
} host;

int main(int argc, char** argv) {
  eng.cfg.defaults();
  eng.cfg.warn[M_GPU_TEMP] = 70;   // damit eine Warnung sichtbar ist
  HttpServer srv;
  srv.start([](const HttpRequest& r, HttpResponse& o) { handleApi(eng, host, kUiHtml, r, o); });
  printf("PORT %d\n", srv.port()); fflush(stdout);
  esp.begin(0);
  host.toEsp(eng.configLine());
  uint64_t lastTick = 0, lastFrame = 0;
  int k = 0;
  for (;;) {
    uint64_t now = ms() - t0;
    srv.poll();
    if (now - lastTick >= 1000 || lastTick == 0) {
      lastTick = now ? now : 1; k++;
      Readings r;
      r.gpuW = 150 + 40 * sin(k * 0.3); r.gpuWmax = 170; r.cpuW = 52 + 10 * sin(k * 0.21);
      r.cpuLoad = 35 + 25 * sin(k * 0.17); r.gpuLoad = 72 + 20 * sin(k * 0.11);
      r.ramTotGB = 31.9; r.ramUsedGB = 14.6; r.ramPct = 45.8; r.vramTotGB = 12; r.vramUsedGB = 7.4; r.vramPct = 61.7;
      r.gpuTemp = 71 + 2 * sin(k * 0.2); r.cpuTemp = 63; r.cpuGHz = 4.42; r.gpuMHz = 1882; r.gpuFan = 54;
      for (int i = 0; i < 4; i++) { std::string key = eng.cfg.sensorKey[M_CUSTOM1 + i]; for (auto& f : host.fake) if (f.key == key) r.custom[i] = f.v + 3 * sin(k * 0.3 + i); }
      r.netDownMbit = 87.3; r.netUpMbit = 4.1; r.diskMBs = 12.5; r.pingMs = 14; r.uptimeSec = 3 * 3600 + 25 * 60;
      eng.update(r);
      host.toEsp(eng.dataLine(nowLocal()));
    }
    if (now - lastFrame >= 20) { lastFrame = now; esp.frame((uint32_t)now); }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
}
