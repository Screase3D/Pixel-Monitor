// PixelMon – HTTP-API fuer die Oberflaeche (plattformunabhaengig)
#pragma once
#include "model.h"
#include "http.h"
#include <string>

// Wird von der Windows-App bzw. vom Test-Server implementiert
struct UiHost {
  virtual ~UiHost() {}
  virtual std::string token() = 0;
  virtual std::string statusJson() = 0;    // {"state":..., "text":..., ...}
  virtual std::string sourcesJson() = 0;   // {"gpu":..., "cpu":..., "cpuOk":...}
  virtual std::string portsJson() = 0;     // [{"port":..,"name":..,"esp":..}]
  virtual std::string framebufferJson() = 0;
  virtual std::string sensorsJson() = 0;   // {"ready":bool,"list":[{key,name,hw,unit,value}]}
  virtual bool autostart() = 0;
  virtual void setAutostart(bool on) = 0;
  virtual void settingsChanged(int changeFlags) = 0;
  virtual void action(const std::string& a, const HttpRequest& r) = 0;
  virtual void touched() = 0;              // jede API-Anfrage (Herzschlag)
};

void handleApi(Engine& eng, UiHost& host, const std::string& html, const HttpRequest& r, HttpResponse& out);
