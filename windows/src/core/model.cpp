// PixelMon – plattformunabhaengiger Kern
#include "model.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <sstream>

const MetricDef kMetrics[] = {
  {M_GPU_W,    "GPU-Leistung",        "GPU",        "GPU",        "W",    NAN, NAN, true,  true,  "gpu"},
  {M_CPU_W,    "CPU-Leistung",        "CPU",        "CPU",        "W",    NAN, NAN, true,  true,  "cpu"},
  {M_CPU_LOAD, "CPU-Auslastung",      "CPU Last",   "CPU Load",   "%",    NAN, NAN, true,  true,  "cpu"},
  {M_GPU_LOAD, "GPU-Auslastung",      "GPU Last",   "GPU Load",   "%",    NAN, NAN, true,  true,  "gpu"},
  {M_GPU_TEMP, "GPU-Temperatur",      "GPU Temp",   "GPU Temp",   "°C",   78,  85,  true,  true,  "gpu"},
  {M_CPU_TEMP, "CPU-Temperatur",      "CPU Temp",   "CPU Temp",   "°C",   80,  90,  true,  true,  "cpu"},
  {M_RAM,      "Arbeitsspeicher",     "RAM",        "RAM",        "%",    85,  95,  true,  true,  "sys"},
  {M_VRAM,     "Grafikspeicher",      "VRAM",       "VRAM",       "%",    92,  NAN, true,  true,  "gpu"},
  {M_CLOCK,    "Uhrzeit",             "",           "",           "",     NAN, NAN, true,  false, "misc"},
  {M_PIXEL,    "Pixel (Gesicht)",     "Pixel",      "Pixel",      "",     NAN, NAN, true,  false, "misc"},
  {M_SUM_W,    "CPU+GPU-Leistung",    "CPU+GPU",    "CPU+GPU",    "W",    NAN, NAN, false, true,  "sys"},
  {M_CPU_CLK,  "CPU-Takt",            "CPU Takt",   "CPU Clock",  "GHz",  NAN, NAN, false, true,  "cpu"},
  {M_GPU_CLK,  "GPU-Takt",            "GPU Takt",   "GPU Clock",  "MHz",  NAN, NAN, false, true,  "gpu"},
  {M_GPU_FAN,  "GPU-Lüfter",          "GPU Lüfter", "GPU Fan",    "%",    NAN, NAN, false, true,  "gpu"},
  {M_NET,      "Netzwerk (Download)", "Netz",       "Net",        "Mb/s", NAN, NAN, false, true,  "net"},
  {M_PING,     "Ping",                "Ping",       "Ping",       "ms",   80,  250, false, true,  "net"},
  {M_DISK,     "Datenträger",         "Disk",       "Disk",       "MB/s", NAN, NAN, false, true,  "sys"},
  {M_UPTIME,   "Laufzeit (Uptime)",   "Uptime",     "Uptime",     "",     NAN, NAN, false, false, "misc"},
  {M_CUSTOM1,  "Eigener Sensor 1",    "Sensor 1",   "Sensor 1",   "",     NAN, NAN, false, true,  "custom"},
  {M_CUSTOM2,  "Eigener Sensor 2",    "Sensor 2",   "Sensor 2",   "",     NAN, NAN, false, true,  "custom"},
  {M_CUSTOM3,  "Eigener Sensor 3",    "Sensor 3",   "Sensor 3",   "",     NAN, NAN, false, true,  "custom"},
  {M_CUSTOM4,  "Eigener Sensor 4",    "Sensor 4",   "Sensor 4",   "",     NAN, NAN, false, true,  "custom"},
};
const int kNumMetrics = sizeof(kMetrics) / sizeof(kMetrics[0]);

const MetricDef* metricById(int id) {
  for (int i = 0; i < kNumMetrics; i++)
    if (kMetrics[i].id == id) return &kMetrics[i];
  return nullptr;
}

// ------------------------------------------------------------------ Config
void Config::defaults() {
  order.clear();
  for (int i = 0; i < kNumMetrics; i++) {
    const MetricDef& m = kMetrics[i];
    order.push_back(m.id);
    on[m.id] = m.on;
    warn[m.id] = m.warn;
    crit[m.id] = m.crit;
    label[m.id] = "";
    if (isCustom(m.id)) { sensorKey[m.id] = ""; sensorUnit[m.id] = ""; sensorName[m.id] = ""; }
  }
}

void Config::normalize() {
  std::vector<int> o;
  for (int id : order)
    if (metricById(id) && std::find(o.begin(), o.end(), id) == o.end()) o.push_back(id);
  for (int i = 0; i < kNumMetrics; i++) {
    const MetricDef& m = kMetrics[i];
    if (std::find(o.begin(), o.end(), m.id) == o.end()) o.push_back(m.id);
    if (!on.count(m.id)) on[m.id] = m.on;
    if (!warn.count(m.id)) warn[m.id] = m.warn;
    if (!crit.count(m.id)) crit[m.id] = m.crit;
    if (!label.count(m.id)) label[m.id] = "";
    if (isCustom(m.id)) {
      if (!sensorKey.count(m.id)) sensorKey[m.id] = "";
      if (!sensorUnit.count(m.id)) sensorUnit[m.id] = "";
      if (!sensorName.count(m.id)) sensorName[m.id] = "";
    }
  }
  order = o;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static double parseNum(const std::string& s) {
  if (s.empty()) return NAN;
  std::string t = s;
  for (auto& c : t) if (c == ',') c = '.';
  char* end = nullptr;
  double v = strtod(t.c_str(), &end);
  return (end && end != t.c_str()) ? v : NAN;
}

// UTF-8 auf max. n Bytes kuerzen, ohne Zeichen zu zerschneiden; Steuerzeichen raus
static std::string cut(const std::string& s, size_t n) {
  std::string t;
  for (char c : s) t += (c == '\t' || c == '\n' || c == '\r') ? ' ' : c;
  if (t.size() <= n) return t;
  size_t len = n;
  while (len > 0 && ((unsigned char)t[len] & 0xC0) == 0x80) len--;
  return t.substr(0, len);
}

int applySetting(Config& c, const std::string& k, const std::string& v) {
  int iv = atoi(v.c_str());
  struct IntKey { const char* key; int* ptr; int lo, hi, flags; };
  IntKey keys[] = {
    {"contrast", &c.contrast, 1, 255, CH_ESP},
    {"autoSec", &c.autoSec, 0, 255, CH_ESP},
    {"ledWarn", &c.ledWarn, 0, 3, CH_ESP},
    {"ledCrit", &c.ledCrit, 0, 3, CH_ESP},
    {"ledIdle", &c.ledIdle, 0, 3, CH_ESP},
    {"ledMax", &c.ledMax, 0, 255, CH_ESP},
    {"jump", &c.jump, 0, 1, CH_ESP},
    {"offNoPc", &c.offNoPc, 0, 1, CH_ESP},
    {"rotation", &c.rotation, 0, 2, CH_ESP},
    {"graph", &c.graph, 0, 2, CH_ESP},
    {"graphScale", &c.graphScale, 0, 1, CH_ESP},
    {"longPress", &c.longPress, 0, 3, CH_ESP},
    {"pixelTalk", &c.pixelTalk, 0, 1, CH_ESP},
    {"intervalMs", &c.intervalMs, 250, 5000, CH_INTERVAL},
    {"exitOnDisconnect", &c.exitOnDisconnect, 0, 1, 0},
    {"netUnit", &c.netUnit, 0, 1, 0},
    {"nightOn", &c.nightOn, 0, 1, CH_POWER},
    {"nightFrom", &c.nightFrom, 0, 1439, CH_POWER},
    {"nightTo", &c.nightTo, 0, 1439, CH_POWER},
    {"nightContrast", &c.nightContrast, 0, 255, CH_POWER},
    {"offLocked", &c.offLocked, 0, 3, CH_POWER},
    {"lang", &c.lang, 0, 1, CH_ESP | CH_LANG},
    {"offMonitor", &c.offMonitor, 0, 1, CH_POWER},
    {"notifyCrit", &c.notifyCrit, 0, 1, 0},
  };
  for (auto& e : keys)
    if (k == e.key) {
      int nv = clampi(iv, e.lo, e.hi);
      if (k == "rotation") nv = nv ? 2 : 0;
      if (*e.ptr == nv) return 0;
      *e.ptr = nv;
      return CH_SAVE | e.flags;
    }
  if (k == "port") { if (c.port == v) return 0; c.port = v.empty() ? "auto" : cut(v, 32); return CH_SAVE | CH_PORT; }
  if (k == "greeting") { if (c.greeting == v) return 0; c.greeting = cut(v, 40); return CH_SAVE; }
  if (k == "pingHost") { if (c.pingHost == v) return 0; c.pingHost = cut(v, 128); return CH_SAVE | CH_PING; }
  if (k == "order") {
    std::vector<int> o;
    std::stringstream ss(v);
    std::string tok;
    while (std::getline(ss, tok, ',')) if (!tok.empty()) o.push_back(atoi(tok.c_str()));
    c.order = o;
    c.normalize();
    return CH_SAVE;
  }
  size_t dot = k.find('.');
  if (dot != std::string::npos) {
    std::string what = k.substr(0, dot);
    int id = atoi(k.c_str() + dot + 1);
    if (!metricById(id)) return 0;
    if (what == "on") { c.on[id] = iv != 0; return CH_SAVE; }
    if (what == "warn") { c.warn[id] = parseNum(v); return CH_SAVE; }
    if (what == "crit") { c.crit[id] = parseNum(v); return CH_SAVE; }
    if (what == "label") { c.label[id] = cut(v, 31); return CH_SAVE; }
    if (what == "sensor" && isCustom(id)) {   // "schluessel|einheit|name"
      size_t a1 = v.find('|'), a2 = a1 == std::string::npos ? std::string::npos : v.find('|', a1 + 1);
      c.sensorKey[id] = cut(v.substr(0, a1), 120);
      c.sensorUnit[id] = a1 == std::string::npos ? "" : cut(v.substr(a1 + 1, a2 == std::string::npos ? std::string::npos : a2 - a1 - 1), 11);
      c.sensorName[id] = a2 == std::string::npos ? "" : cut(v.substr(a2 + 1), 60);
      return CH_SAVE | CH_SENSORS;
    }
  }
  return 0;
}

LocalTime nowLocal() {
  time_t t = time(nullptr);
  struct tm lt;
#ifdef _WIN32
  localtime_s(&lt, &t);
#else
  localtime_r(&t, &lt);
#endif
  return {lt.tm_wday, lt.tm_mday, lt.tm_mon + 1, lt.tm_year + 1900, lt.tm_hour, lt.tm_min, lt.tm_sec};
}

// ------------------------------------------------------------------ Werte
double metricValue(int id, const Readings& r) {
  switch (id) {
    case M_GPU_W: return r.gpuW;
    case M_CPU_W: return r.cpuW;
    case M_CPU_LOAD: return r.cpuLoad;
    case M_GPU_LOAD: return r.gpuLoad;
    case M_RAM: return r.ramPct;
    case M_VRAM: return r.vramPct;
    case M_GPU_TEMP: return r.gpuTemp;
    case M_CPU_TEMP: return r.cpuTemp;
    case M_CPU_CLK: return r.cpuGHz;
    case M_GPU_CLK: return r.gpuMHz;
    case M_GPU_FAN: return r.gpuFan;
    case M_NET: return r.netDownMbit;
    case M_DISK: return r.diskMBs;
    case M_PING: return r.pingMs;
    case M_UPTIME: return r.uptimeSec;
    case M_SUM_W: return (std::isnan(r.cpuW) || std::isnan(r.gpuW)) ? NAN : r.cpuW + r.gpuW;
    case M_CUSTOM1: case M_CUSTOM2: case M_CUSTOM3: case M_CUSTOM4: return r.custom[id - M_CUSTOM1];
    default: return NAN;
  }
}

static std::string fmt(const char* f, double v) {
  char b[48];
  snprintf(b, sizeof b, f, v);
  return b;
}

static int pct(double v) {
  if (std::isnan(v)) return -1;
  int i = (int)lround(v * 100);
  return i < 0 ? 0 : i > 100 ? 100 : i;
}

bool Engine::available(int id) const {
  if (id == M_PIXEL || id == M_CLOCK) return true;
  return !std::isnan(metricValue(id, rd));
}

void Engine::update(const Readings& r) {
  rd = r;
  for (int i = 0; i < kNumMetrics; i++) {
    int id = kMetrics[i].id;
    double v = metricValue(id, r), w = cfg.warn[id], c = cfg.crit[id];
    int lvl = level[id];
    if (std::isnan(v) || !kMetrics[i].thresholds) { level[id] = 0; continue; }
    auto above = [&](double thr, bool active) {
      if (std::isnan(thr)) return false;
      double hyst = std::max(1.0, std::fabs(thr) * 0.03);   // Hysterese gegen Flackern
      return active ? v >= thr - hyst : v >= thr;
    };
    level[id] = above(c, lvl >= 2) ? 2 : above(w, lvl >= 1) ? 1 : 0;
  }
}

int Engine::alert() const {
  int a = 0;
  for (auto& kv : level) a = std::max(a, kv.second);
  return a;
}

int Engine::pageIndex(int id) const {
  int i = 0;
  for (int x : cfg.order) {
    auto it = cfg.on.find(x);
    if (it == cfg.on.end() || !it->second) continue;
    if (x == id) return i < 16 ? i : -1;
    i++;
  }
  return -1;
}

int Engine::load() const {
  double l = 0;
  if (!std::isnan(rd.cpuLoad)) l = std::max(l, rd.cpuLoad);
  if (!std::isnan(rd.gpuLoad)) l = std::max(l, rd.gpuLoad);
  return (int)lround(l);
}

Engine::Page Engine::makePage(int id, const LocalTime& t) {
  const MetricDef* d = metricById(id);
  bool en = cfg.lang == 1;
  Page p{id, d ? (en ? d->labelEn : d->label) : "", "", d ? d->unit : "", -1, level[id]};
  const std::string& custom = cfg.label[id];
  if (id == M_PIXEL) { p.label = "Pixel"; return p; }
  char b[48];
  if (isCustom(id)) {
    p.unit = cfg.sensorUnit[id];
    if (!cfg.sensorName[id].empty()) p.label = cut(cfg.sensorName[id], 14);
  }
  if (id == M_CLOCK) {
    static const char* wd[] = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
    static const char* wdEn[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char* mo[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    if (en) snprintf(b, sizeof b, "%s, %d %s %d", wdEn[t.wday % 7], t.day, mo[(t.mon + 11) % 12], t.year);
    else snprintf(b, sizeof b, "%s %02d.%02d.%04d", wd[t.wday % 7], t.day, t.mon, t.year);
    p.label = custom.empty() ? b : custom;
    snprintf(b, sizeof b, "%02d:%02d", t.hour, t.min);
    p.value = b;
    p.bar = t.sec * 100 / 60;
    return p;
  }
  double v = metricValue(id, rd);
  if (id == M_NET && cfg.netUnit == 1) p.unit = "MB/s";
  if (std::isnan(v)) {
    p.value = "--";
    if (!custom.empty()) p.label = custom;
    return p;
  }
  switch (id) {
    case M_GPU_W: case M_CPU_W: case M_SUM_W: case M_DISK:
      p.value = fmt(v < 10 ? "%.1f" : "%.0f", v); break;
    case M_CUSTOM1: case M_CUSTOM2: case M_CUSTOM3: case M_CUSTOM4:
      p.value = fmt(std::fabs(v) < 10 && v != (long)v ? "%.2f" : std::fabs(v) < 100 ? "%.1f" : "%.0f", v);
      if (p.value.size() > 6) p.value = fmt("%.0f", v);
      break;
    case M_NET: {
      double x = cfg.netUnit == 1 ? v / 8 : v;
      p.value = fmt(x < 10 ? "%.1f" : "%.0f", x); break;
    }
    case M_CPU_CLK: p.value = fmt("%.2f", v); break;
    case M_UPTIME: {
      long s = (long)v;
      if (s >= 86400) snprintf(b, sizeof b, "%ldd %ldh", s / 86400, (s % 86400) / 3600);
      else snprintf(b, sizeof b, "%ld:%02ld", s / 3600, (s % 3600) / 60);
      p.value = b; break;
    }
    default: p.value = fmt("%.0f", v); break;
  }
  double gmax = std::isnan(rd.gpuWmax) ? 170 : rd.gpuWmax;
  switch (id) {
    case M_GPU_W: p.bar = pct(v / gmax); break;
    case M_CPU_W: cpuWpeak_ = std::max(cpuWpeak_, v); p.bar = pct(v / cpuWpeak_); break;
    case M_SUM_W: sumPeak_ = std::max({sumPeak_, v, gmax + 80}); p.bar = pct(v / sumPeak_); break;
    case M_GPU_TEMP: case M_CPU_TEMP: p.bar = pct((v - 25) / 75); break;
    case M_CPU_CLK: p.bar = pct(v / 5.0); break;
    case M_GPU_CLK: p.bar = pct(v / 2200); break;
    case M_NET: netPeak_ = std::max(netPeak_, v); p.bar = pct(v / netPeak_); break;
    case M_DISK: diskPeak_ = std::max(diskPeak_, v); p.bar = pct(v / diskPeak_); break;
    case M_PING: p.bar = pct(v / 150); break;
    case M_UPTIME: p.bar = -1; break;
    case M_CUSTOM1: case M_CUSTOM2: case M_CUSTOM3: case M_CUSTOM4: {
      const std::string& u = cfg.sensorUnit[id];
      double& pk = customPeak_[id - M_CUSTOM1];
      pk = std::max(pk, std::fabs(v));
      if (u == "%") p.bar = pct(v / 100);
      else if (u == "°C") p.bar = pct((v - 25) / 75);
      else p.bar = pk > 0 ? pct(v / pk) : 0;
      break;
    }
    default: p.bar = pct(v / 100); break;
  }
  if (!custom.empty()) {
    p.label = custom;
  } else if (id == M_RAM && !std::isnan(rd.ramTotGB)) {
    snprintf(b, sizeof b, "RAM %.1f/%.0fG", rd.ramUsedGB, rd.ramTotGB); p.label = b;
  } else if (id == M_VRAM && !std::isnan(rd.vramTotGB)) {
    snprintf(b, sizeof b, "VRAM %.1f/%.0fG", rd.vramUsedGB, rd.vramTotGB); p.label = b;
  } else if (id == M_NET && !std::isnan(rd.netUpMbit)) {
    snprintf(b, sizeof b, en ? "Net (Up %.1f)" : "Netz (Up %.1f)", cfg.netUnit == 1 ? rd.netUpMbit / 8 : rd.netUpMbit); p.label = b;
  }
  return p;
}

std::string Engine::configLine() const {
  char b[160];
  snprintf(b, sizeof b, "C\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n", cfg.contrast, cfg.autoSec,
           cfg.ledWarn, cfg.ledCrit, cfg.ledIdle, cfg.jump, cfg.offNoPc, cfg.rotation, cfg.graph, cfg.graphScale,
           cfg.ledMax, cfg.longPress, cfg.pixelTalk, cfg.lang);
  return b;
}

std::string Engine::powerLine(int mode, int contrast) const {
  return "P\t" + std::to_string(mode) + "\t" + std::to_string(contrast) + "\n";
}

std::string Engine::dataLine(const LocalTime& t, const std::vector<int>* only) {
  std::vector<Page> pages;
  if (only) {
    for (int id : *only) pages.push_back(makePage(id, t));
  } else {
    for (int id : cfg.order)
      if (cfg.on[id] && pages.size() < 16) pages.push_back(makePage(id, t));
  }
  int a = alert(), ap = -1;
  if (a)
    for (size_t i = 0; i < pages.size(); i++)
      if (pages[i].lvl == a) { ap = (int)i; break; }
  std::string s = "D\t" + std::to_string(load()) + "\t" + std::to_string(a) + "\t" + std::to_string(ap) + "\t" +
                  std::to_string(pages.size());
  for (auto& p : pages)
    s += "\t" + std::to_string(p.id) + "\t" + cut(p.label, 31) + "\t" + cut(p.value, 15) + "\t" + cut(p.unit, 11) +
         "\t" + std::to_string(p.bar) + "\t" + std::to_string(p.lvl);
  return s + "\n";
}

// ------------------------------------------------------------------ JSON
std::string jsonStr(const std::string& s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    switch (c) {
      case '"': o += "\\\""; break;
      case '\\': o += "\\\\"; break;
      case '\n': o += "\\n"; break;
      case '\r': o += "\\r"; break;
      case '\t': o += "\\t"; break;
      default:
        if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += (char)c;
    }
  }
  return o + "\"";
}

std::string jsonNum(double v) {
  if (std::isnan(v) || std::isinf(v)) return "null";
  char b[32];
  snprintf(b, sizeof b, "%.10g", v);
  return b;
}

std::string Engine::metricsJson(const LocalTime& t) {
  std::string o = "[";
  bool first = true;
  for (int id : cfg.order) {
    const MetricDef* d = metricById(id);
    if (!d) continue;
    Page p = makePage(id, t);
    double v = metricValue(id, rd);
    if (!first) o += ",";
    first = false;
    o += "{\"id\":" + std::to_string(id) + ",\"name\":" + jsonStr(d->name) + ",\"group\":" + jsonStr(d->group) +
         ",\"defLabel\":" + jsonStr(cfg.lang ? d->labelEn : d->label) + ",\"label\":" + jsonStr(cfg.label[id]) +
         ",\"shown\":" + jsonStr(p.label) + ",\"unit\":" + jsonStr(p.unit) +
         ",\"on\":" + (cfg.on[id] ? "true" : "false") + ",\"thr\":" + (d->thresholds ? "true" : "false") +
         ",\"warn\":" + jsonNum(cfg.warn[id]) + ",\"crit\":" + jsonNum(cfg.crit[id]) +
         ",\"value\":" + jsonStr(p.value) + ",\"raw\":" + jsonNum(v) + ",\"bar\":" + std::to_string(p.bar) +
         ",\"lvl\":" + std::to_string(level[id]) + ",\"avail\":" + (available(id) ? "true" : "false");
    if (isCustom(id))
      o += ",\"sensor\":{\"key\":" + jsonStr(cfg.sensorKey[id]) + ",\"unit\":" + jsonStr(cfg.sensorUnit[id]) +
           ",\"name\":" + jsonStr(cfg.sensorName[id]) + "}";
    o += "}";
  }
  return o + "]";
}

std::string Engine::configJson() const {
  auto I = [](const char* k, int v) { return std::string("\"") + k + "\":" + std::to_string(v) + ","; };
  std::string o = "{";
  o += I("contrast", cfg.contrast) + I("autoSec", cfg.autoSec) + I("ledWarn", cfg.ledWarn) + I("ledCrit", cfg.ledCrit) +
       I("ledIdle", cfg.ledIdle) + I("ledMax", cfg.ledMax) + I("jump", cfg.jump) + I("offNoPc", cfg.offNoPc) +
       I("rotation", cfg.rotation) + I("graph", cfg.graph) + I("graphScale", cfg.graphScale) +
       I("longPress", cfg.longPress) + I("pixelTalk", cfg.pixelTalk) + I("intervalMs", cfg.intervalMs) +
       I("exitOnDisconnect", cfg.exitOnDisconnect) + I("netUnit", cfg.netUnit) + I("nightOn", cfg.nightOn) +
       I("nightFrom", cfg.nightFrom) + I("nightTo", cfg.nightTo) + I("nightContrast", cfg.nightContrast) +
       I("offLocked", cfg.offLocked) + I("offMonitor", cfg.offMonitor) + I("notifyCrit", cfg.notifyCrit) + I("lang", cfg.lang);
  o += "\"port\":" + jsonStr(cfg.port) + ",\"pingHost\":" + jsonStr(cfg.pingHost) +
       ",\"greeting\":" + jsonStr(cfg.greeting) + "}";
  return o;
}
