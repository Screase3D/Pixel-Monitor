# Pixel Monitor (PixelMon)

A tiny ESP32-C3 board with a 0.42" OLED becomes a desktop companion and a PC hardware monitor.
Without a PC it is **Pixel**, a little creature with animated eyes. Plugged into a Windows PC via USB,
it shows GPU and CPU power, temperatures, load, RAM, network and more. You switch pages with the
board's BOOT button.

*Deutsche Kurzfassung weiter unten.*

![Settings window](docs/screenshots/pages-en.png)

## Features

**On the device**
- Pages with a big value, a label and a trend graph (area, line or off; fixed or auto scale)
- BOOT button: short press = next page; long press is configurable (auto switching, display on/off, jump to Pixel, previous page)
- LED: blinks or pulses on warnings and critical values; otherwise off, brightness = load, heartbeat (gets faster with load) or glow
- Display rotation (0°/180°), brightness, night mode, off or clock-only while Windows is locked, off when the monitor is off
- Pixel lives on the Pixel page and reacts to load and warnings, and it takes over the display when no PC is connected (tap, double tap, triple tap, hold to tickle …)
- German and English

**On the PC (`PixelMon.exe`)**
- One portable exe, no installer, no .NET; settings in `%APPDATA%\PixelMon\PixelMon.ini`
- Own window with an embedded WebView2 (the Edge engine shipped with Windows 10/11), live mirror of the OLED and a clickable BOOT button
- Pages: GPU/CPU power, CPU+GPU power, CPU/GPU load, GPU/CPU temperature, RAM, VRAM, CPU/GPU clock, GPU fan, network, ping, disk, uptime, clock, Pixel
- **Custom sensor pages:** pick any sensor from LibreHardwareMonitor or HWiNFO (fan RPM, hot spot, water temperature, …)
- Warning and critical thresholds per page, Windows notification on critical values
- Custom labels, drag-and-drop page order, "show on display now", messages to Pixel, a greeting
- Idle when the ESP is unplugged: no timers and no sensor polling, it only waits for Windows' device notifications

![OLED pages](docs/screenshots/oled-pages.png) ![Pixel](docs/screenshots/pixel.gif)

## Hardware

ESP32-C3 "0.42 inch OLED" board (SSD1306 72×40, I²C SDA = GPIO5, SCL = GPIO6, LED = GPIO8 active low, BOOT button = GPIO9).
It connects over the chip's native USB (USB Serial/JTAG, VID 303A).

## Quick start

Download the files from the [latest release](https://github.com/Screase3D/Pixel-Monitor/releases/latest) (also in `dist/`).

1. Flash `PixelMon-ESP32C3.bin` with [ESPHome Web](https://web.esphome.io) (Chrome/Edge):
   Connect → Install → choose the file. It is a merged image written at address 0x0.
   If the board is not detected, hold BOOT while plugging it in.
2. Start `PixelMon.exe`. The settings window opens and PixelMon stays in the notification area.
   Windows SmartScreen may warn because the exe is not signed.
3. Plug in the ESP. It is found automatically.

### Data sources

| Value | Source |
|---|---|
| GPU power, temperature, clock, fan, VRAM (NVIDIA) | `nvml.dll` from the NVIDIA driver |
| CPU/GPU load, RAM, network, disk, CPU clock | Windows performance counters |
| CPU power and temperature, custom sensors | [LibreHardwareMonitor](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor) (WMI, run as admin) or HWiNFO (Shared Memory Support) |
| Ping | ICMP from the PC |

Windows does not expose CPU power or temperature without a kernel driver (for AMD Ryzen at all), which is why those two
values need LibreHardwareMonitor or HWiNFO.

## Building

**Firmware** (PlatformIO, Arduino-ESP32 via [pioarduino](https://github.com/pioarduino/platform-espressif32)):
```
cd firmware
pio run            # .pio/build/c3oled/firmware.factory.bin
```

**Windows app** (cross-compiled with mingw-w64; MSYS2 on Windows works the same way):
```
cd windows
./build.sh         # build/PixelMon.exe, embeds ui/index.html
```

**Test server** (Linux): the real PC core (engine, HTTP server, API) plus an emulated ESP that runs the real firmware code
on a virtual OLED. Handy for working on the UI without hardware.
```
cd test
./build.sh && ./testserver      # open http://127.0.0.1:PORT/?t=testtoken123
python3 ui_test.py PORT         # Playwright smoke test (German/English, custom sensors, lock mode)
```

## Layout

```
firmware/src/main.cpp        hardware, button, LED, serial
firmware/src/monitor.h       pages, protocol, LED patterns (portable)
firmware/src/companion.h     Pixel: eyes, moods, gestures (portable)
windows/src/core/            portable: metrics, settings, HTTP server, API
windows/src/win/             Windows: tray, sensors, serial port, WebView2 window, INI
windows/ui/index.html        settings UI (embedded into the exe)
windows/third_party/webview2 WebView2.h (Microsoft, BSD) and OpenWebView2Loader (ISC), statically linked
test/                        Linux test server and UI test
dist/                        prebuilt binaries (see SHA256SUMS.txt)
```

## Serial protocol (USB CDC, text, tab-separated, one line per message)

| PC → ESP | Meaning |
|---|---|
| `?` | handshake, reply `PIXELMON 1 <fw>` |
| `C contrast autoSec ledWarn ledCrit ledIdle jump offNoPc rotation graph graphScale ledMax longPress pixelTalk lang` | settings (stored in NVS) |
| `D load alert alertPage n {id label value unit bar lvl}×n` | page data, about once per second |
| `P mode contrast` | 0 normal, 1 dimmed, 2 display and LED off |
| `M text seconds` | message from Pixel |
| `G index` / `K 0\|1` | show page / virtual button press (short/long) |
| `L` / `I` | LED test / identify (display blinks) |
| `F` | reply `F <720 hex chars framebuffer> <led>` for the live mirror |

The ESP falls back to Pixel when no `D` line arrives for 4 seconds.

## Privacy and security

The settings UI is served by a small HTTP server inside PixelMon that only binds to `127.0.0.1`, uses a random token per
session, checks the `Host` header and runs only while the settings window is open.

## License

MIT, see [LICENSE](LICENSE). The files in `windows/third_party/webview2` keep their own licenses
(WebView2 SDK header: Microsoft, BSD-style; OpenWebView2Loader: ISC).

---

## Deutsch

Ein kleines ESP32-C3-Board mit 0,42"-OLED wird zum Desktop-Begleiter und PC-Monitor. Ohne PC lebt dort **Pixel**
mit animierten Augen; am Windows-PC zeigt es GPU-/CPU-Leistung, Temperaturen, Auslastung, RAM, Netzwerk und mehr.
Die Seiten wechselst du mit dem BOOT-Taster.

**Einrichten:** Die Dateien gibt es im [neuesten Release](https://github.com/Screase3D/Pixel-Monitor/releases/latest)
(und in `dist/`). `PixelMon-ESP32C3.bin` über [ESPHome Web](https://web.esphome.io) flashen (Connect → Install → Datei),
dann `PixelMon.exe` starten und den ESP einstecken. Die Sprache stellst du oben rechts im Einstellungsfenster um.

**CPU-Watt und CPU-Temperatur** brauchen LibreHardwareMonitor (als Administrator) oder HWiNFO mit „Shared Memory Support“.
Damit lassen sich auch beliebige weitere Sensoren als eigene Seiten anzeigen.

**Ohne ESP** wartet PixelMon nur im Infobereich, ohne Timer und ohne Sensorabfragen. Mit „Beenden, wenn ESP getrennt“
läuft es dann gar nicht mehr.

Lizenz: MIT (siehe [LICENSE](LICENSE)).
