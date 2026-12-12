// PixelMon – HTTP-API fuer die Oberflaeche
#include "api.h"

static std::string param(const HttpRequest& r, const char* k) {
  auto it = r.params.find(k);
  return it == r.params.end() ? std::string() : it->second;
}

void handleApi(Engine& eng, UiHost& host, const std::string& html, const HttpRequest& r, HttpResponse& out) {
  if (param(r, "t") != host.token()) {
    out.status = 403;
    out.type = "text/html; charset=utf-8";
    out.body = "<!doctype html><meta charset=utf-8><body style='font:16px system-ui;background:#111;color:#ddd;padding:40px'>"
               "<h2>PixelMon</h2><p>Diese Sitzung ist abgelaufen. Bitte die Einstellungen erneut "
               "&uuml;ber das PixelMon-Symbol im Infobereich &ouml;ffnen.</p>"
               "<p>This session has expired. Please open the settings again from the PixelMon icon "
               "in the notification area.</p>";
    return;
  }
  host.touched();
  if (r.path == "/" || r.path == "/index.html") {
    out.type = "text/html; charset=utf-8";
    out.body = html;
    return;
  }
  if (r.path == "/api/state") {
    LocalTime t = nowLocal();
    out.body = "{\"version\":\"2.2\",\"status\":" + host.statusJson() + ",\"sources\":" + host.sourcesJson() +
               ",\"autostart\":" + (host.autostart() ? "true" : "false") + ",\"alert\":" + std::to_string(eng.alert()) +
               ",\"load\":" + std::to_string(eng.load()) + ",\"cfg\":" + eng.configJson() +
               ",\"metrics\":" + eng.metricsJson(t) + "}";
    return;
  }
  if (r.path == "/api/fb") { out.body = host.framebufferJson(); return; }
  if (r.path == "/api/ports") { out.body = host.portsJson(); return; }
  if (r.path == "/api/sensors") { out.body = host.sensorsJson(); return; }
  if (r.path == "/api/set" && r.method == "POST") {
    std::string k = param(r, "k"), v = param(r, "v");
    if (k == "autostart") { host.setAutostart(v == "1"); out.body = "{\"ok\":true}"; return; }
    int ch = applySetting(eng.cfg, k, v);
    if (ch) host.settingsChanged(ch);
    out.body = std::string("{\"ok\":true,\"changed\":") + (ch ? "true" : "false") + "}";
    return;
  }
  if (r.path == "/api/action" && r.method == "POST") {
    host.action(param(r, "a"), r);
    out.body = "{\"ok\":true}";
    return;
  }
  out.status = 404;
  out.body = "{\"error\":\"not found\"}";
}
