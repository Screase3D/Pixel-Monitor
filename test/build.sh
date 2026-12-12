#!/bin/sh
# Linux test server: the real PC core (model, HTTP, API) + an emulated ESP
# running the real firmware code (monitor.h / companion.h) on a fake OLED.
# Usage: ./build.sh && ./testserver   (prints the port; open http://127.0.0.1:PORT/?t=testtoken123)
set -e
cd "$(dirname "$0")"
[ -d u8g2 ] || git clone --depth 1 https://github.com/olikraus/u8g2.git
python3 ../windows/tools_embed.py
cp ../windows/build/ui_html.h .
g++ -O1 -std=c++17 -Iu8g2/csrc testserver.cpp ../windows/src/core/model.cpp ../windows/src/core/http.cpp \
  ../windows/src/core/api.cpp u8g2/csrc/*.c -o testserver -lm
echo "built ./testserver"
