// PixelMon – eigenes Programmfenster mit eingebetteter WebView2 (Edge-Engine von Windows)
#pragma once
#include <windows.h>
#include <string>

namespace uiwin {

struct Callbacks {
  void (*closed)(const RECT& placement);   // Fenster geschlossen (Position zum Merken)
  void (*failed)();                        // WebView2 nicht verfuegbar -> Fallback
};

// rect: gespeicherte Position (left/top/right/bottom), oder alle 0 fuer Standard
bool open(HINSTANCE inst, const std::wstring& url, HICON bigIcon, HICON smallIcon, const RECT& rect, Callbacks cb);
bool isOpen();
void focus();
void close();

}  // namespace uiwin
