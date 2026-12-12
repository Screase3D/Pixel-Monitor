// ---------------------------------------------------------------------------
//  PixelMon – Seitenanzeige fuer PC-Messwerte (plattformunabhaengig)
//
//  Protokoll PC -> ESP (UTF-8, Felder mit TAB getrennt, Zeilenende \n):
//    ?                              -> Antwort "PIXELMON\t1\t<fw>\n"
//    C  contrast autoSec ledWarn ledCrit ledIdle jump offNoPc
//       [rotation graph graphScale ledMax longPress pixelTalk]   (ab v2)
//       [lang]                                                     (ab v2.2, 0 de / 1 en)
//    F                              -> Antwort "F\t<720 Hex-Zeichen Framebuffer>\n"
//    M  text sekunden               Nachricht anzeigen
//    P  mode contrast               0 normal, 1 Helligkeit uebersteuern, 2 Display+LED aus
//    L                              LED-Test
//    I                              Display identifizieren (blinkt)
//    K  0|1                         virtueller Tastendruck (kurz/lang)
//    G  index                       Seite direkt anzeigen (ab 2.1)
//    D  load alert alertPage n  { id label value unit bar lvl } * n
//         load      0..100 (max. von CPU/GPU-Last, fuer Pixel + LED)
//         alert     0 = ok, 1 = Warnung, 2 = kritisch
//         alertPage Index der Seite mit der schlimmsten Warnung (-1 = keine)
//         bar       0..100 fuer Verlaufsgrafik, -1 = keine
//         lvl       Warnstufe dieser Seite
//    Seiten-IDs: 13 = Uhr, 99 = Pixel-Gesicht, sonst Messwert
// ---------------------------------------------------------------------------
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define PIXELMON_FW "2.2"

namespace pm {
constexpr int MAX_PAGES = 16;
constexpr int HIST = 72;
constexpr int MAX_ID = 32;
constexpr uint8_t ID_CLOCK = 13;
constexpr uint8_t ID_PIXEL = 99;
constexpr uint32_t PC_TIMEOUT_MS = 4000;
}

struct Page {
  uint8_t id = 0;
  char label[32] = "";
  char value[16] = "";
  char unit[12] = "";
  int8_t bar = -1;
  uint8_t lvl = 0;
};

struct MonCfg {
  uint8_t ver = 3;
  uint8_t contrast = 200;
  uint8_t autoSec = 0;   // 0 = kein Auto-Wechsel
  uint8_t ledWarn = 1;   // 0 aus, 1 blinken, 2 pulsieren, 3 dauerlicht
  uint8_t ledCrit = 1;
  uint8_t ledIdle = 0;   // 0 aus, 1 Helligkeit=Last, 2 Herzschlag, 3 Glimmen
  uint8_t jump = 1;      // bei neuer Warnung zur Seite springen
  uint8_t offNoPc = 0;   // ohne PC Display aus statt Pixel
  uint8_t rotation = 0;  // 0 oder 2 (180 Grad)
  uint8_t graph = 0;     // 0 Flaeche, 1 Linie, 2 aus
  uint8_t graphScale = 0;// 0 fest, 1 automatisch
  uint8_t ledMax = 255;  // maximale LED-Helligkeit
  uint8_t longPress = 0; // 0 Auto-Wechsel, 1 Display an/aus, 2 Pixel-Seite, 3 vorherige Seite
  uint8_t pixelTalk = 1; // Pixel kommentiert im PC-Modus
  uint8_t lang = 0;      // 0 Deutsch, 1 Englisch
};

class Monitor {
 public:
  MonCfg cfg;
  bool cfgDirty = false;
  Page pages[pm::MAX_PAGES];
  int n = 0, cur = 0;
  int load = 0, alert = 0, alertPage = -1;
  bool pcOn = false;
  bool autoRot = false;
  bool wantFb = false;          // PC moechte den Framebuffer
  uint8_t powerMode = 0, powerContrast = 0;
  char msg[96] = "";
  uint32_t msgUntil = 0, ledTestUntil = 0, identifyUntil = 0, msgStart = 0;
  bool msgNew = false;
  int8_t virtPress = -1;        // vom PC: 0 kurz, 1 lang

  bool active(uint32_t until, uint32_t now) const { return (int32_t)(until - now) > 0; }

  // Liefert eine Antwortzeile (oder nullptr)
  const char* handleLine(char* line, uint32_t now) {
    char* t[6 + 6 * pm::MAX_PAGES];
    int nt = split(line, t, sizeof(t) / sizeof(t[0]));
    if (nt < 1) return nullptr;
    if (!strcmp(t[0], "?")) return "PIXELMON\t1\t" PIXELMON_FW "\n";
    if (!strcmp(t[0], "C") && nt >= 8) {
      MonCfg c = cfg;
      c.contrast = clampU8(atoi(t[1]));
      c.autoSec = clampU8(atoi(t[2]));
      c.ledWarn = clampU8(atoi(t[3]));
      c.ledCrit = clampU8(atoi(t[4]));
      c.ledIdle = clampU8(atoi(t[5]));
      c.jump = atoi(t[6]) ? 1 : 0;
      c.offNoPc = atoi(t[7]) ? 1 : 0;
      if (nt >= 14) {
        c.rotation = atoi(t[8]) == 2 ? 2 : 0;
        c.graph = clampU8(atoi(t[9]));
        c.graphScale = atoi(t[10]) ? 1 : 0;
        c.ledMax = clampU8(atoi(t[11]));
        c.longPress = clampU8(atoi(t[12]));
        c.pixelTalk = atoi(t[13]) ? 1 : 0;
      }
      if (nt >= 15) c.lang = atoi(t[14]) ? 1 : 0;
      if (memcmp(&c, &cfg, sizeof c)) {
        bool autoChanged = c.autoSec != cfg.autoSec;
        cfg = c; cfgDirty = true;
        if (autoChanged) { autoRot = cfg.autoSec > 0; lastRot = now; }
      }
      return nullptr;
    }
    if (!strcmp(t[0], "F")) { wantFb = true; return nullptr; }
    if (!strcmp(t[0], "L")) { ledTestUntil = now + 2600; return nullptr; }
    if (!strcmp(t[0], "I")) { identifyUntil = now + 2000; return nullptr; }
    if (!strcmp(t[0], "G") && nt >= 2) {
      int i = atoi(t[1]);
      if (i >= 0 && i < n) { cur = i; lastRot = now; indicatorUntil = now + 900; }
      return nullptr;
    }
    if (!strcmp(t[0], "K") && nt >= 2) { virtPress = atoi(t[1]) ? 1 : 0; return nullptr; }
    if (!strcmp(t[0], "P") && nt >= 3) {
      powerMode = clampU8(atoi(t[1]));
      powerContrast = clampU8(atoi(t[2]));
      return nullptr;
    }
    if (!strcmp(t[0], "M") && nt >= 2) {
      copy(msg, t[1], sizeof msg);
      int sec = nt >= 3 ? atoi(t[2]) : 6;
      if (sec < 1) sec = 6;
      if (sec > 120) sec = 120;
      msgStart = now; msgUntil = now + sec * 1000u; msgNew = true;
      return nullptr;
    }
    if (!strcmp(t[0], "D") && nt >= 5) {
      int cnt = atoi(t[4]);
      if (cnt < 0 || cnt > pm::MAX_PAGES || nt < 5 + cnt * 6) return nullptr;
      load = atoi(t[1]);
      int newAlert = atoi(t[2]);
      alertPage = atoi(t[3]);
      for (int i = 0; i < cnt; i++) {
        char** f = &t[5 + i * 6];
        Page& p = pages[i];
        p.id = (uint8_t)atoi(f[0]);
        copy(p.label, f[1], sizeof p.label);
        copy(p.value, f[2], sizeof p.value);
        copy(p.unit, f[3], sizeof p.unit);
        int b = atoi(f[4]);
        p.bar = (int8_t)(b < -1 ? -1 : b > 100 ? 100 : b);
        p.lvl = (uint8_t)atoi(f[5]);
        if (p.bar >= 0 && p.id < pm::MAX_ID && p.id != pm::ID_CLOCK) push(p.id, (uint8_t)p.bar);
      }
      n = cnt;
      if (cur >= n) cur = 0;
      if (!pcOn) { pcOn = true; autoRot = cfg.autoSec > 0; lastRot = now; }
      if (cfg.jump && newAlert > alert && alertPage >= 0 && alertPage < n && cur != alertPage) {
        cur = alertPage; indicatorUntil = now + 1200; lastRot = now;
      }
      alert = newAlert;
      lastData = now;
    }
    return nullptr;
  }

  void tick(uint32_t now) {
    if (pcOn && now - lastData > pm::PC_TIMEOUT_MS) {
      pcOn = false; n = 0; alert = 0; load = 0; powerMode = 0; msgUntil = 0;
    }
    if (pcOn && autoRot && n > 1) {
      uint32_t iv = (cfg.autoSec ? cfg.autoSec : 5) * 1000u;
      if (now - lastRot >= iv) { cur = (cur + 1) % n; lastRot = now; }
    }
  }

  void nextPage(uint32_t now) {
    if (n == 0) return;
    cur = (cur + 1) % n; lastRot = now; indicatorUntil = now + 900;
  }

  void prevPage(uint32_t now) {
    if (n == 0) return;
    cur = (cur + n - 1) % n; lastRot = now; indicatorUntil = now + 900;
  }

  void gotoPixel(uint32_t now) {
    for (int i = 0; i < n; i++)
      if (pages[i].id == pm::ID_PIXEL) { cur = i; lastRot = now; indicatorUntil = now + 900; return; }
    cur = 0; lastRot = now; indicatorUntil = now + 900;
  }

  void toggleAuto(uint32_t now) {
    autoRot = !autoRot; lastRot = now; autoMsgUntil = now + 1300;
  }

  bool currentIsPixel() const { return n > 0 && pages[cur].id == pm::ID_PIXEL; }

  uint8_t ledLevel(uint32_t now) const {
    if (active(ledTestUntil, now)) {          // Test: erst blinken, dann pulsieren
      uint32_t e = 2600 - (ledTestUntil - now);
      if (e < 1000) return ((e / 100) & 1) ? 255 : 0;
      return (uint8_t)((1 - cosf((e - 1000) * 6.2832f / 800.0f)) * 0.5f * 255);
    }
    if (alert >= 1) {
      bool crit = alert >= 2;
      uint8_t m = crit ? cfg.ledCrit : cfg.ledWarn;
      if (m == 1) return ((now / (crit ? 90 : 450)) & 1) ? 255 : 0;
      if (m == 2) {
        float per = crit ? 600.0f : 1800.0f;
        float ph = fmodf((float)now, per) / per;
        return (uint8_t)((1 - cosf(ph * 6.2832f)) * 0.5f * 255);
      }
      if (m == 3) return 255;
    }
    switch (cfg.ledIdle) {
      case 1: return (uint8_t)(load * 150 / 100);
      case 2: {
        uint32_t per = (uint32_t)(60000.0f / (50.0f + load * 1.3f));
        uint32_t p = now % per;
        return p < 70 ? 140 : (p >= 180 && p < 250) ? 80 : 0;
      }
      case 3: return 10;
      default: return 0;
    }
  }

  // Zeichnet die aktuelle Seite. false = Pixel-Seite (Aufrufer zeichnet Gesicht)
  template <class D> bool draw(D& d, uint32_t now) {
    if (n == 0 || currentIsPixel()) return false;
    Page& p = pages[cur];
    bool clock = p.id == pm::ID_CLOCK;
    d.clearBuffer();
    d.setDrawColor(1);

    d.setFont(u8g2_font_5x7_tf);
    d.drawUTF8(0, 6, p.label);

    const uint8_t* big = clock ? u8g2_font_logisoso20_tf : u8g2_font_logisoso16_tf;
    d.setFont(big);
    int wv = d.getUTF8Width(p.value);
    d.setFont(u8g2_font_6x10_tf);
    int wu = p.unit[0] ? d.getUTF8Width(p.unit) + 2 : 0;
    if (wv + wu > 72) {
      big = u8g2_font_helvB12_tf;
      d.setFont(big);
      wv = d.getUTF8Width(p.value);
    }
    int x = (72 - wv - wu) / 2;
    if (x < 0) x = 0;
    bool graphOff = cfg.graph == 2 && !clock;
    int by = clock ? 31 : graphOff ? 31 : 27;
    d.setFont(big);
    d.drawUTF8(x, by, p.value);
    if (wu) { d.setFont(u8g2_font_6x10_tf); d.drawUTF8(x + wv + 2, by, p.unit); }

    if (clock) {
      if (p.bar >= 0) {
        d.drawBox(0, 36, 72, 1);
        d.drawBox(0, 39, 72, 1);
        int w = p.bar * 72 / 100;
        if (w > 0) d.drawBox(0, 37, w, 2);
      }
    } else if (p.bar >= 0 && p.id < pm::MAX_ID && !graphOff) {
      int hn = histN[p.id];
      const uint8_t* hv = &hist[p.id][pm::HIST - hn];
      int lo = 0, range = 100;
      if (cfg.graphScale && hn > 1) {         // automatisch: Min..Max der Historie
        int mn = 100, mx = 0;
        for (int i = 0; i < hn; i++) { if (hv[i] < mn) mn = hv[i]; if (hv[i] > mx) mx = hv[i]; }
        range = mx - mn < 10 ? 10 : mx - mn;
        lo = mn - (range - (mx - mn)) / 2;
        if (lo < 0) lo = 0;
      }
      int px = -1, py = -1;
      for (int i = 0; i < hn; i++) {
        int h = ((hv[i] - lo) * 8 + range / 2) / range;
        if (h < 1) h = 1;
        if (h > 8) h = 8;
        int x = pm::HIST - hn + i;
        if (cfg.graph == 1) {                   // Linie
          int y = 40 - h;
          if (px >= 0) d.drawLine(px, py, x, y); else d.drawPixel(x, y);
          px = x; py = y;
        } else {
          d.drawBox(x, 40 - h, 1, h);           // Flaeche
        }
      }
    }

    d.setFont(u8g2_font_5x7_tf);
    if ((int32_t)(autoMsgUntil - now) > 0) {
      char b[20];
      if (autoRot) snprintf(b, sizeof b, "Auto: %us", cfg.autoSec ? cfg.autoSec : 5);
      else snprintf(b, sizeof b, cfg.lang ? "Auto: off" : "Auto: aus");
      int w = d.getUTF8Width(b);
      d.setDrawColor(0); d.drawBox(0, 31, 72, 9); d.setDrawColor(1);
      d.drawUTF8((72 - w) / 2, 39, b);
    }
    if ((int32_t)(indicatorUntil - now) > 0) {
      char b[16];
      snprintf(b, sizeof b, "%d/%d", cur + 1, n);
      int w = d.getUTF8Width(b);
      d.setDrawColor(0); d.drawBox(71 - w, 0, w + 1, 8); d.setDrawColor(1);
      d.drawUTF8(72 - w, 6, b);
    } else if (p.lvl && ((now / (p.lvl >= 2 ? 200 : 500)) & 1)) {
      d.drawBox(66, 0, 6, 7);
      d.setDrawColor(0); d.drawUTF8(67, 6, "!"); d.setDrawColor(1);
    }
    if (p.lvl >= 2 && ((now / 400) & 1)) {   // kritisch: blinkt invertiert
      d.setDrawColor(2); d.drawBox(0, 0, 72, 40); d.setDrawColor(1);
    }
    return true;
  }

 private:
  uint32_t lastData = 0, lastRot = 0, indicatorUntil = 0, autoMsgUntil = 0;
  uint8_t hist[pm::MAX_ID][pm::HIST] = {};
  uint8_t histN[pm::MAX_ID] = {};

  static uint8_t clampU8(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

  static int split(char* s, char** out, int max) {
    int k = 0;
    out[k++] = s;
    for (; *s && k < max; s++)
      if (*s == '\t') { *s = 0; out[k++] = s + 1; }
    return k;
  }

  // UTF-8-sicher kopieren (keine halben Zeichen am Ende)
  static void copy(char* dst, const char* src, size_t cap) {
    size_t len = strlen(src);
    if (len >= cap) {
      len = cap - 1;
      while (len > 0 && ((uint8_t)src[len] & 0xC0) == 0x80) len--;
    }
    memcpy(dst, src, len);
    dst[len] = 0;
  }

  void push(uint8_t id, uint8_t v) {
    memmove(&hist[id][0], &hist[id][1], pm::HIST - 1);
    hist[id][pm::HIST - 1] = v;
    if (histN[id] < pm::HIST) histN[id]++;
  }
};
