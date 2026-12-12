#!/bin/sh
# Cross-Build unter Linux (mingw-w64). Unter Windows geht's genauso mit MSYS2/MinGW.
set -e
cd "$(dirname "$0")"
mkdir -p build
python3 tools_embed.py
# WebView2-Loader (OpenWebView2Loader, ISC) ohne Warnungen fremden Codes bauen
x86_64-w64-mingw32-g++ -std=c++17 -O2 -w -c -I third_party/webview2 -I third_party/webview2/shim \
  third_party/webview2/WebView2Loader.cpp -o build/WebView2Loader.o
x86_64-w64-mingw32-windres -I src src/app.rc -O coff -o build/app.res
x86_64-w64-mingw32-g++ -std=c++17 -O2 -s -municode -mwindows -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 \
  -Wall -Wno-missing-field-initializers -Wno-unknown-pragmas -I src -I build -I third_party/webview2 -I third_party/webview2/shim \
  src/win/main.cpp src/win/sensors.cpp src/win/device.cpp src/win/config.cpp src/win/ui_window.cpp \
  build/WebView2Loader.o \
  src/core/model.cpp src/core/http.cpp src/core/api.cpp build/app.res \
  -o build/PixelMon.exe \
  -static -lpdh -lsetupapi -ldxgi -lole32 -loleaut32 -lwbemuuid -luuid -lshell32 -ladvapi32 -lgdi32 -luser32 \
  -lws2_32 -liphlpapi -lwtsapi32 -lbcrypt -ldwmapi -lversion
ls -la build/PixelMon.exe
