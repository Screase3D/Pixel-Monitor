// PixelMon – Sensor-Abfrage
//
//  Quellen (alle ohne Installation):
//   - Windows-Leistungsindikatoren (PDH): CPU-/GPU-Last, VRAM, Netzwerk, Datentraeger, CPU-Takt
//   - nvml.dll aus dem NVIDIA-Treiber: GPU-Leistung, -Temperatur, -Takt, -Luefter, VRAM
//   - optional LibreHardwareMonitor (WMI) oder HWiNFO (Shared Memory): CPU-Leistung, CPU-Temperatur
//   - optional Windows "Energy Meter" (RAPL, v. a. Intel): CPU-Leistung
#include "sensors.h"
#include <pdhmsg.h>
#include <wbemidl.h>
#include <dxgi.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <vector>
#include <cwchar>
#include <cstring>
#include <cstdio>

// ------------------------------------------------------------------ PDH
static PDH_HCOUNTER addCounter(PDH_HQUERY q, const wchar_t* path) {
  PDH_HCOUNTER c = nullptr;
  if (PdhAddEnglishCounterW(q, path, 0, &c) != ERROR_SUCCESS) return nullptr;
  return c;
}

static bool validStatus(DWORD s) { return s == PDH_CSTATUS_VALID_DATA || s == PDH_CSTATUS_NEW_DATA; }

static double pdhSingle(PDH_HCOUNTER c) {
  if (!c) return NAN;
  PDH_FMT_COUNTERVALUE v{};
  DWORD type = 0;
  if (PdhGetFormattedCounterValue(c, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &type, &v) != ERROR_SUCCESS) return NAN;
  if (!validStatus(v.CStatus)) return NAN;
  return v.doubleValue;
}

enum class Agg { Sum, Max };

// Wildcard-Zaehler auswerten. filter: Instanzname muss diesen Text enthalten (optional)
static double pdhArray(PDH_HCOUNTER c, Agg agg, const wchar_t* filter = nullptr) {
  if (!c) return NAN;
  DWORD size = 0, count = 0;
  PDH_STATUS s = PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &size, &count, nullptr);
  if (s != (PDH_STATUS)PDH_MORE_DATA || size == 0) return NAN;
  std::vector<BYTE> buf(size);
  auto items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
  if (PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &size, &count, items) != ERROR_SUCCESS) return NAN;
  double r = 0;
  bool any = false;
  for (DWORD i = 0; i < count; i++) {
    if (!validStatus(items[i].FmtValue.CStatus)) continue;
    if (filter && (!items[i].szName || !wcsstr(_wcsupr(items[i].szName), filter))) continue;
    double v = items[i].FmtValue.doubleValue;
    if (agg == Agg::Sum) r += v;
    else if (!any || v > r) r = v;
    any = true;
  }
  return any ? r : NAN;
}

static double readBaseMHz() {
  HKEY k;
  DWORD mhz = 0, sz = sizeof mhz;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ, &k) == ERROR_SUCCESS) {
    RegQueryValueExW(k, L"~MHz", nullptr, nullptr, reinterpret_cast<BYTE*>(&mhz), &sz);
    RegCloseKey(k);
  }
  return mhz;
}

static double dxgiDedicatedGB() {
  IDXGIFactory1* f = nullptr;
  if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&f)))) return NAN;
  double best = 0;
  IDXGIAdapter1* a = nullptr;
  for (UINT i = 0; f->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; i++) {
    DXGI_ADAPTER_DESC1 d{};
    if (SUCCEEDED(a->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
      double gb = d.DedicatedVideoMemory / 1073741824.0;
      if (gb > best) best = gb;
    }
    a->Release();
  }
  f->Release();
  return best > 0 ? best : NAN;
}

// ------------------------------------------------------------------ NVML
namespace {
typedef int nvmlReturn_t;
typedef void* nvmlDevice_t;
struct nvmlUtilization_t { unsigned int gpu, memory; };
struct nvmlMemory_t { unsigned long long total, free, used; };
typedef nvmlReturn_t (*fnInit)();
typedef nvmlReturn_t (*fnShutdown)();
typedef nvmlReturn_t (*fnHandle)(unsigned int, nvmlDevice_t*);
typedef nvmlReturn_t (*fnName)(nvmlDevice_t, char*, unsigned int);
typedef nvmlReturn_t (*fnUInt)(nvmlDevice_t, unsigned int*);
typedef nvmlReturn_t (*fnIntUInt)(nvmlDevice_t, int, unsigned int*);
typedef nvmlReturn_t (*fnUtil)(nvmlDevice_t, nvmlUtilization_t*);
typedef nvmlReturn_t (*fnMem)(nvmlDevice_t, nvmlMemory_t*);
struct {
  fnInit init; fnShutdown shutdown; fnHandle handle; fnName name;
  fnUInt power, limit, fan; fnIntUInt temp, clock; fnUtil util; fnMem mem;
} nv;
}

bool Sensors::nvInit() {
  nvml_ = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!nvml_) {
    wchar_t pf[MAX_PATH];
    if (GetEnvironmentVariableW(L"ProgramW6432", pf, MAX_PATH)) {
      std::wstring p = std::wstring(pf) + L"\\NVIDIA Corporation\\NVSMI\\nvml.dll";
      nvml_ = LoadLibraryExW(p.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    }
  }
  if (!nvml_) return false;
  auto P = [&](const char* n) { return reinterpret_cast<void*>(GetProcAddress(nvml_, n)); };
  nv.init = (fnInit)P("nvmlInit_v2");
  nv.shutdown = (fnShutdown)P("nvmlShutdown");
  nv.handle = (fnHandle)P("nvmlDeviceGetHandleByIndex_v2");
  nv.name = (fnName)P("nvmlDeviceGetName");
  nv.power = (fnUInt)P("nvmlDeviceGetPowerUsage");
  nv.limit = (fnUInt)P("nvmlDeviceGetEnforcedPowerLimit");
  nv.fan = (fnUInt)P("nvmlDeviceGetFanSpeed");
  nv.temp = (fnIntUInt)P("nvmlDeviceGetTemperature");
  nv.clock = (fnIntUInt)P("nvmlDeviceGetClockInfo");
  nv.util = (fnUtil)P("nvmlDeviceGetUtilizationRates");
  nv.mem = (fnMem)P("nvmlDeviceGetMemoryInfo");
  if (!nv.init || !nv.shutdown || !nv.handle || nv.init() != 0) {
    FreeLibrary(nvml_); nvml_ = nullptr; return false;
  }
  nvmlDevice_t d = nullptr;
  if (nv.handle(0, &d) != 0) { nv.shutdown(); FreeLibrary(nvml_); nvml_ = nullptr; return false; }
  nvDev_ = d;
  char name[96] = "";
  if (nv.name && nv.name(d, name, sizeof name) == 0) {
    wchar_t w[96];
    MultiByteToWideChar(CP_UTF8, 0, name, -1, w, 96);
    gpuName_ = w;
  }
  return true;
}

void Sensors::nvShutdown() {
  if (nvml_) { nv.shutdown(); FreeLibrary(nvml_); }
  nvml_ = nullptr; nvDev_ = nullptr;
}

void Sensors::nvSample(Readings& r) {
  if (!nvml_) return;
  nvmlDevice_t d = nvDev_;
  unsigned int u = 0;
  if (nv.power && nv.power(d, &u) == 0) r.gpuW = u / 1000.0;
  if (nv.limit && nv.limit(d, &u) == 0) r.gpuWmax = u / 1000.0;
  if (nv.temp && nv.temp(d, 0, &u) == 0) r.gpuTemp = u;
  if (nv.fan && nv.fan(d, &u) == 0) r.gpuFan = u;
  if (nv.clock && nv.clock(d, 0, &u) == 0) r.gpuMHz = u;
  nvmlUtilization_t ut{};
  if (nv.util && nv.util(d, &ut) == 0) r.gpuLoad = ut.gpu;
  nvmlMemory_t m{};
  if (nv.mem && nv.mem(d, &m) == 0 && m.total) {
    r.vramTotGB = m.total / 1073741824.0;
    r.vramUsedGB = m.used / 1073741824.0;
    r.vramPct = 100.0 * m.used / m.total;
  }
}

static std::string toUtf8w(const wchar_t* w) {
  if (!w) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  std::string s(n > 0 ? n - 1 : 0, 0);
  if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
  return s;
}

static std::string ansiToUtf8(const char* a) {   // HWiNFO liefert Texte in der ANSI-Codepage
  wchar_t w[256];
  MultiByteToWideChar(CP_ACP, 0, a, -1, w, 256);
  w[255] = 0;
  return toUtf8w(w);
}

bool Sensors::wantAll() const {
  if (GetTickCount64() < listUntil_) return true;
  for (auto& k : customKeys_) if (!k.empty()) return true;
  return false;
}

// ------------------------------------------------------------------ LibreHardwareMonitor (WMI)
static bool startsWithI(const wchar_t* s, const wchar_t* p) { return s && _wcsnicmp(s, p, wcslen(p)) == 0; }
static bool containsI(const wchar_t* s, const wchar_t* p) {
  if (!s) return false;
  std::wstring a(s), b(p);
  for (auto& c : a) c = towlower(c);
  for (auto& c : b) c = towlower(c);
  return a.find(b) != std::wstring::npos;
}

bool Sensors::lhmRead(double& w, double& t) {
  ULONGLONG now = GetTickCount64();
  if (!wbem_) {
    if (now < lhmRetryAt_) return false;
    lhmRetryAt_ = now + 10000;
    IWbemLocator* loc = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator, reinterpret_cast<void**>(&loc))))
      return false;
    BSTR ns = SysAllocString(L"ROOT\\LibreHardwareMonitor");
    HRESULT hr = loc->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &wbem_);
    SysFreeString(ns);
    loc->Release();
    if (FAILED(hr)) { wbem_ = nullptr; return false; }
    CoSetProxyBlanket(wbem_, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                      RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
  }
  bool all = wantAll();
  if (all && GetTickCount64() >= lhmHwAt_) {   // Hardware-Namen fuer die Sensorliste
    lhmHwAt_ = GetTickCount64() + 30000;
    lhmHw_.clear();
    BSTR l2 = SysAllocString(L"WQL"), q2 = SysAllocString(L"SELECT Identifier, Name FROM Hardware");
    IEnumWbemClassObject* e2 = nullptr;
    if (SUCCEEDED(wbem_->ExecQuery(l2, q2, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &e2)) && e2) {
      for (;;) {
        IWbemClassObject* o = nullptr;
        ULONG got = 0;
        if (e2->Next(2000, 1, &o, &got) != WBEM_S_NO_ERROR || !got) break;
        VARIANT vi, vn;
        VariantInit(&vi); VariantInit(&vn);
        o->Get(L"Identifier", 0, &vi, nullptr, nullptr);
        o->Get(L"Name", 0, &vn, nullptr, nullptr);
        if (vi.vt == VT_BSTR && vn.vt == VT_BSTR) lhmHw_[toUtf8w(vi.bstrVal)] = toUtf8w(vn.bstrVal);
        VariantClear(&vi); VariantClear(&vn);
        o->Release();
      }
      e2->Release();
    }
    SysFreeString(l2); SysFreeString(q2);
  }
  BSTR lang = SysAllocString(L"WQL");
  BSTR query = SysAllocString(all ? L"SELECT Identifier, Name, SensorType, Value, Parent FROM Sensor"
                                  : L"SELECT Identifier, Name, SensorType, Value FROM Sensor "
                                    L"WHERE SensorType='Power' OR SensorType='Temperature'");
  IEnumWbemClassObject* en = nullptr;
  HRESULT hr = wbem_->ExecQuery(lang, query, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en);
  SysFreeString(lang); SysFreeString(query);
  if (FAILED(hr) || !en) { wbem_->Release(); wbem_ = nullptr; return false; }

  int bestT = 99;
  bool any = false;
  std::vector<Entry> newList;
  for (;;) {
    IWbemClassObject* o = nullptr;
    ULONG got = 0;
    if (en->Next(2000, 1, &o, &got) != WBEM_S_NO_ERROR || !got) break;
    VARIANT vid, vname, vtype, vval, vpar;
    VariantInit(&vid); VariantInit(&vname); VariantInit(&vtype); VariantInit(&vval); VariantInit(&vpar);
    o->Get(L"Identifier", 0, &vid, nullptr, nullptr);
    o->Get(L"Name", 0, &vname, nullptr, nullptr);
    o->Get(L"SensorType", 0, &vtype, nullptr, nullptr);
    o->Get(L"Value", 0, &vval, nullptr, nullptr);
    if (all) o->Get(L"Parent", 0, &vpar, nullptr, nullptr);
    if (all && vid.vt == VT_BSTR && vname.vt == VT_BSTR && vtype.vt == VT_BSTR) {
      VARIANT d; VariantInit(&d);
      if (SUCCEEDED(VariantChangeType(&d, &vval, 0, VT_R8))) {
        std::string type = toUtf8w(vtype.bstrVal), unit;
        double val = d.dblVal;
        static const char* map[][2] = {{"Temperature", "°C"}, {"Power", "W"}, {"Load", "%"}, {"Clock", "MHz"},
          {"Fan", "RPM"}, {"Voltage", "V"}, {"Current", "A"}, {"Control", "%"}, {"Level", "%"}, {"Data", "GB"},
          {"SmallData", "MB"}, {"Frequency", "Hz"}, {"Energy", "mWh"}, {"Noise", "dBA"}, {"Flow", "L/h"},
          {"Humidity", "%"}, {"Throughput", "MB/s"}};
        for (auto& m : map) if (type == m[0]) unit = m[1];
        if (type == "Throughput") val /= 1e6;
        std::string par = vpar.vt == VT_BSTR ? toUtf8w(vpar.bstrVal) : "";
        std::string hw = lhmHw_.count(par) ? lhmHw_[par] : par;
        newList.push_back({"lhm:" + toUtf8w(vid.bstrVal), toUtf8w(vname.bstrVal) + " (" + type + ")", hw, unit, val});
      }
      VariantClear(&d);
    }
    VariantClear(&vpar);
    if (vid.vt == VT_BSTR && vname.vt == VT_BSTR && vtype.vt == VT_BSTR &&
        (startsWithI(vid.bstrVal, L"/amdcpu") || startsWithI(vid.bstrVal, L"/intelcpu"))) {
      VARIANT d; VariantInit(&d);
      if (SUCCEEDED(VariantChangeType(&d, &vval, 0, VT_R8))) {
        any = true;
        if (!wcscmp(vtype.bstrVal, L"Power") && containsI(vname.bstrVal, L"package")) w = d.dblVal;
        if (!wcscmp(vtype.bstrVal, L"Temperature")) {
          static const wchar_t* prio[] = {L"tctl/tdie", L"cpu package", L"tdie", L"tctl", L"package", L"core max", L"core average"};
          for (int i = 0; i < 7 && i < bestT; i++)
            if (containsI(vname.bstrVal, prio[i])) { t = d.dblVal; bestT = i; break; }
        }
      }
    }
    VariantClear(&vid); VariantClear(&vname); VariantClear(&vtype); VariantClear(&vval);
    o->Release();
  }
  en->Release();
  if (all) list_.swap(newList);
  return any;
}

// ------------------------------------------------------------------ HWiNFO Shared Memory
#pragma pack(push, 1)
struct HwiHeader {
  DWORD sig, ver, rev;
  long long pollTime;
  DWORD offSensor, sizeSensor, numSensor;
  DWORD offReading, sizeReading, numReading;
};
struct HwiSensor {
  DWORD id, inst;
  char nameOrig[128], nameUser[128];
};
struct HwiReading {
  DWORD type, sensorIdx, id;
  char labelOrig[128], labelUser[128], unit[16];
  double value, vmin, vmax, vavg;
};
#pragma pack(pop)

void Sensors::hwiClose() {
  if (hwiView_) UnmapViewOfFile(hwiView_);
  if (hwiMap_) CloseHandle(hwiMap_);
  hwiView_ = nullptr; hwiMap_ = nullptr; hwiSize_ = 0;
}

static bool icontainsA(const char* s, const char* p) {
  std::string a(s), b(p);
  for (auto& c : a) c = (char)tolower((unsigned char)c);
  for (auto& c : b) c = (char)tolower((unsigned char)c);
  return a.find(b) != std::string::npos;
}

bool Sensors::hwiRead(double& w, double& t) {
  ULONGLONG now = GetTickCount64();
  if (!hwiView_) {
    if (now < hwiRetryAt_) return false;
    hwiRetryAt_ = now + 10000;
    hwiMap_ = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Global\\HWiNFO_SENS_SM2");
    if (!hwiMap_) return false;
    hwiView_ = static_cast<const BYTE*>(MapViewOfFile(hwiMap_, FILE_MAP_READ, 0, 0, 0));
    if (!hwiView_) { hwiClose(); return false; }
    MEMORY_BASIC_INFORMATION mbi{};
    VirtualQuery(hwiView_, &mbi, sizeof mbi);
    hwiSize_ = mbi.RegionSize;
    hwiLastPoll_ = 0; hwiLastChange_ = now;
  }
  auto h = reinterpret_cast<const HwiHeader*>(hwiView_);
  if (hwiSize_ < sizeof(HwiHeader) || h->sig != 0x53695748 /* "HWiS" */) { hwiClose(); return false; }
  if (h->pollTime != hwiLastPoll_) { hwiLastPoll_ = h->pollTime; hwiLastChange_ = now; }
  else if (now - hwiLastChange_ > 6000) { hwiClose(); return false; }   // HWiNFO beendet
  if (h->sizeReading < sizeof(HwiReading) - 32) return false;
  int bestW = 99, bestT = 99;
  bool all = wantAll();
  std::vector<Entry> newList;
  for (DWORD i = 0; i < h->numReading; i++) {
    SIZE_T off = (SIZE_T)h->offReading + (SIZE_T)i * h->sizeReading;
    if (off + sizeof(HwiReading) > hwiSize_) break;
    auto rd = reinterpret_cast<const HwiReading*>(hwiView_ + off);
    char lbl[129];
    memcpy(lbl, rd->labelOrig, 128); lbl[128] = 0;
    if (all && rd->sensorIdx < h->numSensor) {
      SIZE_T so = (SIZE_T)h->offSensor + (SIZE_T)rd->sensorIdx * h->sizeSensor;
      if (so + sizeof(HwiSensor) <= hwiSize_) {
        auto sn = reinterpret_cast<const HwiSensor*>(hwiView_ + so);
        char nm[129], un[17];
        memcpy(nm, sn->nameOrig, 128); nm[128] = 0;
        memcpy(un, rd->unit, 16); un[16] = 0;
        char key[64];
        snprintf(key, sizeof key, "hwi:%lu:%lu:%lu", (unsigned long)sn->id, (unsigned long)sn->inst, (unsigned long)rd->id);
        newList.push_back({key, ansiToUtf8(lbl), ansiToUtf8(nm), ansiToUtf8(un), rd->value});
      }
    }
    if (rd->type == 5) {  // Leistung
      static const char* prio[] = {"cpu package power", "cpu ppt"};
      for (int k = 0; k < 2 && k < bestW; k++)
        if (icontainsA(lbl, prio[k])) { w = rd->value; bestW = k; break; }
    } else if (rd->type == 1) {  // Temperatur
      static const char* prio[] = {"cpu (tctl/tdie)", "cpu package", "cpu die (average)", "cpu (tctl)"};
      for (int k = 0; k < 4 && k < bestT; k++)
        if (icontainsA(lbl, prio[k])) { t = rd->value; bestT = k; break; }
    }
  }
  if (all) list_.swap(newList);
  return bestW < 99 || bestT < 99 || all;
}

// ------------------------------------------------------------------ Start/Stop
void Sensors::start() {
  if (running_) return;
  running_ = true;
  if (PdhOpenQueryW(nullptr, 0, &q_) == ERROR_SUCCESS) {
    cCpu_ = addCounter(q_, L"\\Processor Information(_Total)\\% Processor Utility");
    if (!cCpu_) cCpu_ = addCounter(q_, L"\\Processor(_Total)\\% Processor Time");
    cPerf_ = addCounter(q_, L"\\Processor Information(_Total)\\% Processor Performance");
    cGpuEng_ = addCounter(q_, L"\\GPU Engine(*engtype_3D)\\Utilization Percentage");
    cVram_ = addCounter(q_, L"\\GPU Adapter Memory(*)\\Dedicated Usage");
    cNetRx_ = addCounter(q_, L"\\Network Interface(*)\\Bytes Received/sec");
    cNetTx_ = addCounter(q_, L"\\Network Interface(*)\\Bytes Sent/sec");
    cDisk_ = addCounter(q_, L"\\PhysicalDisk(_Total)\\Disk Bytes/sec");
    cEnergy_ = addCounter(q_, L"\\Energy Meter(*)\\Power");
    PdhCollectQueryData(q_);
  }
  baseMHz_ = readBaseMHz();
  dxgiVramGB_ = dxgiDedicatedGB();
  nvInit();
  lhmRetryAt_ = hwiRetryAt_ = 0;
}

void Sensors::stop() {
  pingStopThread();
  if (!running_) return;
  running_ = false;
  if (q_) PdhCloseQuery(q_);
  q_ = nullptr;
  cCpu_ = cPerf_ = cGpuEng_ = cVram_ = cNetRx_ = cNetTx_ = cDisk_ = cEnergy_ = nullptr;
  nvShutdown();
  if (wbem_) wbem_->Release();
  wbem_ = nullptr;
  hwiClose();
  lhmOk_ = hwiOk_ = energyOk_ = false;
}

void Sensors::sample(Readings& r) {
  r = Readings();
  if (!running_) return;
  if (q_) {
    PdhCollectQueryData(q_);
    double c = pdhSingle(cCpu_);
    if (!std::isnan(c)) r.cpuLoad = c > 100 ? 100 : c;
    double perf = pdhSingle(cPerf_);
    if (!std::isnan(perf) && baseMHz_ > 0) r.cpuGHz = baseMHz_ * perf / 100.0 / 1000.0;
    double g = pdhArray(cGpuEng_, Agg::Sum);
    if (!std::isnan(g)) r.gpuLoad = g > 100 ? 100 : g;
    double vu = pdhArray(cVram_, Agg::Max);
    if (!std::isnan(vu)) {
      r.vramUsedGB = vu / 1073741824.0;
      if (!std::isnan(dxgiVramGB_)) { r.vramTotGB = dxgiVramGB_; r.vramPct = 100.0 * r.vramUsedGB / dxgiVramGB_; }
    }
    double rx = pdhArray(cNetRx_, Agg::Max), tx = pdhArray(cNetTx_, Agg::Max);
    if (!std::isnan(rx)) r.netDownMbit = rx * 8 / 1e6;
    if (!std::isnan(tx)) r.netUpMbit = tx * 8 / 1e6;
    double dk = pdhSingle(cDisk_);
    if (!std::isnan(dk)) r.diskMBs = dk / 1e6;
    double e = pdhArray(cEnergy_, Agg::Max, L"PKG");
    energyOk_ = !std::isnan(e);
    if (energyOk_) r.cpuW = e > 500 ? e / 1000.0 : e;   // Zaehler liefert mW
  }

  MEMORYSTATUSEX ms{sizeof ms};
  if (GlobalMemoryStatusEx(&ms)) {
    r.ramTotGB = ms.ullTotalPhys / 1073741824.0;
    r.ramUsedGB = (ms.ullTotalPhys - ms.ullAvailPhys) / 1073741824.0;
    r.ramPct = 100.0 * (ms.ullTotalPhys - ms.ullAvailPhys) / ms.ullTotalPhys;
  }

  nvSample(r);   // NVIDIA-Werte haben Vorrang vor PDH

  double w = NAN, t = NAN;
  lhmOk_ = lhmRead(w, t);
  if (!lhmOk_) { w = t = NAN; hwiOk_ = hwiRead(w, t); }
  else hwiOk_ = false;
  if (!std::isnan(w)) r.cpuW = w;
  if (!std::isnan(t)) r.cpuTemp = t;

  r.uptimeSec = GetTickCount64() / 1000.0;
  if (!lhmOk_ && !hwiOk_) list_.clear();
  for (size_t i = 0; i < customKeys_.size() && i < 4; i++) {
    if (customKeys_[i].empty()) continue;
    for (auto& e : list_) if (e.key == customKeys_[i]) { r.custom[i] = e.value; break; }
  }
  if (pingThread_) {
    EnterCriticalSection(&pingLock_);
    r.pingMs = pingMs_;
    LeaveCriticalSection(&pingLock_);
  }
}

// ------------------------------------------------------------------ Ping
DWORD WINAPI Sensors::pingMain(LPVOID p) {
  Sensors* s = static_cast<Sensors*>(p);
  WSADATA wsa;
  WSAStartup(MAKEWORD(2, 2), &wsa);
  HANDLE icmp = IcmpCreateFile();
  char data[32] = "PixelMon";
  std::vector<char> reply(sizeof(ICMP_ECHO_REPLY) + sizeof data + 64);
  std::string resolvedFor;
  IPAddr addr = 0;
  do {
    EnterCriticalSection(&s->pingLock_);
    std::string host = s->pingHost_;
    LeaveCriticalSection(&s->pingLock_);
    if (host != resolvedFor) {
      addr = 0;
      addrinfo hints{}, *res = nullptr;
      hints.ai_family = AF_INET;
      if (getaddrinfo(host.c_str(), nullptr, &hints, &res) == 0 && res) {
        addr = reinterpret_cast<sockaddr_in*>(res->ai_addr)->sin_addr.s_addr;
        freeaddrinfo(res);
        resolvedFor = host;
      }
    }
    double ms = NAN;
    if (addr && icmp != INVALID_HANDLE_VALUE) {
      DWORD n = IcmpSendEcho(icmp, addr, data, sizeof data, nullptr, reply.data(), (DWORD)reply.size(), 1000);
      auto r = reinterpret_cast<ICMP_ECHO_REPLY*>(reply.data());
      if (n > 0 && r->Status == IP_SUCCESS) ms = r->RoundTripTime;
    }
    EnterCriticalSection(&s->pingLock_);
    s->pingMs_ = ms;
    LeaveCriticalSection(&s->pingLock_);
  } while (WaitForSingleObject(s->pingStop_, 2000) == WAIT_TIMEOUT);
  if (icmp != INVALID_HANDLE_VALUE) IcmpCloseHandle(icmp);
  WSACleanup();
  return 0;
}

void Sensors::setPing(bool on, const std::string& host) {
  if (!pingLockInit_) { InitializeCriticalSection(&pingLock_); pingLockInit_ = true; }
  if (!on || !running_) { pingStopThread(); return; }
  EnterCriticalSection(&pingLock_);
  pingHost_ = host;
  LeaveCriticalSection(&pingLock_);
  if (pingThread_) return;
  pingStop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  pingMs_ = NAN;
  pingThread_ = CreateThread(nullptr, 0, pingMain, this, 0, nullptr);
}

void Sensors::pingStopThread() {
  if (!pingThread_) return;
  SetEvent(pingStop_);
  WaitForSingleObject(pingThread_, 3000);
  CloseHandle(pingThread_);
  CloseHandle(pingStop_);
  pingThread_ = pingStop_ = nullptr;
}

std::wstring Sensors::gpuSource() const {
  if (nvml_) return (gpuName_.empty() ? L"NVIDIA" : gpuName_) + L" (NVIDIA-Treiber)";
  return L"nur Auslastung/VRAM (kein NVIDIA-Treiber gefunden)";
}

std::wstring Sensors::cpuSource() const {
  if (lhmOk_) return L"LibreHardwareMonitor";
  if (hwiOk_) return L"HWiNFO";
  if (energyOk_) return L"Windows Energy Meter (nur Watt)";
  return L"nicht verfügbar – LibreHardwareMonitor oder HWiNFO starten";
}
