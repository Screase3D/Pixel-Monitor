// PixelMon – plattformunabhaengiger Kern: Metriken, Einstellungen, Seitenaufbau, JSON
#pragma once
#include <string>
#include <vector>
#include <map>
#include <cmath>
#include <cstdint>

enum MetricId {
  M_GPU_W = 0, M_CPU_W = 1, M_CPU_LOAD = 2, M_GPU_LOAD = 3, M_RAM = 4, M_VRAM = 5,
  M_GPU_TEMP = 6, M_CPU_TEMP = 7, M_CPU_CLK = 8, M_GPU_CLK = 9, M_GPU_FAN = 10,
  M_NET = 11, M_DISK = 12, M_CLOCK = 13, M_SUM_W = 14, M_PING = 15, M_UPTIME = 16,
  M_CUSTOM1 = 20, M_CUSTOM2 = 21, M_CUSTOM3 = 22, M_CUSTOM4 = 23,   // eigene Sensoren (LHM/HWiNFO)
  M_PIXEL = 99
};

struct MetricDef {
  int id;
  const char* name;     // im Einstellungsfenster (UTF-8)
  const char* label;    // Standardbeschriftung auf dem Display (Deutsch)
  const char* labelEn;  // ... und Englisch
  const char* unit;
  double warn, crit;    // Standard-Schwellen (NAN = aus)
  bool on;              // standardmaessig sichtbar
  bool thresholds;      // Schwellen sinnvoll?
  const char* group;    // gpu, cpu, sys, net, misc
};

extern const MetricDef kMetrics[];
extern const int kNumMetrics;
const MetricDef* metricById(int id);

struct Readings {
  double gpuW = NAN, gpuWmax = NAN, cpuW = NAN;
  double cpuLoad = NAN, gpuLoad = NAN;
  double ramPct = NAN, ramUsedGB = NAN, ramTotGB = NAN;
  double vramPct = NAN, vramUsedGB = NAN, vramTotGB = NAN;
  double gpuTemp = NAN, cpuTemp = NAN;
  double cpuGHz = NAN, gpuMHz = NAN, gpuFan = NAN;
  double netDownMbit = NAN, netUpMbit = NAN, diskMBs = NAN;
  double pingMs = NAN, uptimeSec = NAN;
  double custom[4] = {NAN, NAN, NAN, NAN};
};

inline bool isCustom(int id) { return id >= M_CUSTOM1 && id <= M_CUSTOM4; }

struct Config {
  std::vector<int> order;
  std::map<int, bool> on;
  std::map<int, double> warn, crit;
  std::map<int, std::string> label;   // eigene Beschriftung (leer = Standard)
  std::map<int, std::string> sensorKey, sensorUnit, sensorName;   // eigene Sensor-Seiten

  // -> ESP (persistiert dort)
  int contrast = 200, autoSec = 0;
  int ledWarn = 1, ledCrit = 1, ledIdle = 0, ledMax = 255;
  int jump = 1, offNoPc = 0;
  int rotation = 0, graph = 0, graphScale = 0, longPress = 0, pixelTalk = 1;
  // nur PC
  int intervalMs = 1000, exitOnDisconnect = 0, netUnit = 0;
  int nightOn = 0, nightFrom = 22 * 60, nightTo = 7 * 60, nightContrast = 0;
  int offLocked = 0, offMonitor = 0, notifyCrit = 1;   // offLocked: 0 normal, 1 aus, 2 nur Uhr, 3 nur Pixel
  int lang = 0;                                       // 0 Deutsch, 1 Englisch
  std::string port = "auto", pingHost = "1.1.1.1", greeting;
  int winX = 0, winY = 0, winW = 0, winH = 0;   // Fensterposition (0 = Standard)

  void defaults();
  void normalize();   // fehlende Metriken ergaenzen
};

// Was hat sich durch eine Einstellung geaendert?
enum : int { CH_SAVE = 1, CH_ESP = 2, CH_POWER = 4, CH_INTERVAL = 8, CH_PORT = 16, CH_PING = 32, CH_LANG = 64, CH_SENSORS = 128 };
int applySetting(Config& c, const std::string& key, const std::string& value);

struct LocalTime { int wday, day, mon, year, hour, min, sec; };
LocalTime nowLocal();

class Engine {
 public:
  Config cfg;
  Readings rd;
  std::map<int, int> level;

  void update(const Readings& r);              // neue Messwerte + Warnstufen
  std::string configLine() const;              // "C ..." fuer den ESP
  std::string dataLine(const LocalTime& t, const std::vector<int>* only = nullptr);   // "D ..." fuer den ESP
  std::string powerLine(int mode, int contrast) const;
  int alert() const;
  int load() const;
  int pageIndex(int id) const;                 // Position auf dem Display (-1 = nicht sichtbar)

  // Fuer die Oberflaeche
  std::string metricsJson(const LocalTime& t);
  std::string configJson() const;

  struct Page { int id; std::string label, value, unit; int bar, lvl; };
  Page makePage(int id, const LocalTime& t);
  bool available(int id) const;

 private:
  double cpuWpeak_ = 80, netPeak_ = 100, diskPeak_ = 200, sumPeak_ = 0;
  double customPeak_[4] = {0, 0, 0, 0};
};

double metricValue(int id, const Readings& r);

// JSON-Helfer
std::string jsonStr(const std::string& s);
std::string jsonNum(double v);
