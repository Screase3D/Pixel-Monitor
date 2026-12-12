// PixelMon – Sensor-Abfrage (nur Bordmittel + optionale Quellen)
#pragma once
#include <winsock2.h>
#include <windows.h>
#include <pdh.h>
#include <string>
#include <vector>
#include <map>
#include <cmath>

#include "../core/model.h"

struct IWbemServices;

class Sensors {
 public:
  ~Sensors() { stop(); }
  bool running() const { return running_; }
  void start();
  void stop();
  void sample(Readings& r);

  // fuer die Statuszeile im Einstellungsfenster
  std::wstring gpuSource() const;
  std::wstring cpuSource() const;
  bool cpuOk() const { return lhmOk_ || hwiOk_; }
  const char* cpuCode() const { return lhmOk_ ? "lhm" : hwiOk_ ? "hwinfo" : energyOk_ ? "energy" : "none"; }
  bool nvmlOk() const { return nvml_ != nullptr; }
  const std::wstring& gpuName() const { return gpuName_; }

  // Ping laeuft in einem eigenen Thread, nur wenn eingeschaltet
  void setPing(bool on, const std::string& host);

  // Eigene Sensor-Seiten: beliebige Werte aus LibreHardwareMonitor / HWiNFO
  struct Entry { std::string key, name, hw, unit; double value; };
  void setCustomKeys(const std::vector<std::string>& keys) { customKeys_ = keys; }
  void wantSensorList() { listUntil_ = GetTickCount64() + 15000; }
  const std::vector<Entry>& sensorList() const { return list_; }

 private:
  bool running_ = false;

  // --- PDH (Leistungsindikatoren von Windows)
  PDH_HQUERY q_ = nullptr;
  PDH_HCOUNTER cCpu_ = nullptr, cPerf_ = nullptr, cGpuEng_ = nullptr, cVram_ = nullptr;
  PDH_HCOUNTER cNetRx_ = nullptr, cNetTx_ = nullptr, cDisk_ = nullptr, cEnergy_ = nullptr;
  double baseMHz_ = 0;
  double dxgiVramGB_ = NAN;

  // --- NVML (kommt mit dem NVIDIA-Treiber)
  HMODULE nvml_ = nullptr;
  void* nvDev_ = nullptr;
  std::wstring gpuName_;
  bool nvInit();
  void nvShutdown();
  void nvSample(Readings& r);

  // --- LibreHardwareMonitor (WMI), optional
  IWbemServices* wbem_ = nullptr;
  ULONGLONG lhmRetryAt_ = 0;
  bool lhmOk_ = false;
  bool lhmRead(double& w, double& t);

  // --- HWiNFO Shared Memory, optional
  HANDLE hwiMap_ = nullptr;
  const BYTE* hwiView_ = nullptr;
  SIZE_T hwiSize_ = 0;
  long long hwiLastPoll_ = 0;
  ULONGLONG hwiLastChange_ = 0, hwiRetryAt_ = 0;
  bool hwiOk_ = false;
  bool hwiRead(double& w, double& t);
  void hwiClose();

  bool energyOk_ = false;

  std::vector<std::string> customKeys_;
  std::vector<Entry> list_;
  std::map<std::string, std::string> lhmHw_;   // Hardware-Identifier -> Name
  ULONGLONG listUntil_ = 0, lhmHwAt_ = 0;
  bool wantAll() const;

  // --- Ping
  HANDLE pingThread_ = nullptr, pingStop_ = nullptr;
  CRITICAL_SECTION pingLock_;
  bool pingLockInit_ = false;
  std::string pingHost_;
  double pingMs_ = NAN;
  static DWORD WINAPI pingMain(LPVOID self);
  void pingStopThread();
};
