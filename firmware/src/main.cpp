// ---------------------------------------------------------------------------
//  PixelMon v2 – PC-Monitor + Desktop-Companion fuer ESP32-C3 0,42" OLED (72x40)
//
//  Mit PC (PixelMon.exe sendet Daten ueber USB):
//    Taster kurz       naechste Seite
//    Taster lang       einstellbar: Auto-Wechsel / Display an-aus / Pixel-Seite / zurueck
//    LED               Warnungen (blinken/pulsieren) oder Last/Herzschlag
//  Ohne PC: Pixel, der Desktop-Begleiter (Gesten wie gehabt)
// ---------------------------------------------------------------------------
#include <Arduino.h>
#include <U8g2lib.h>
#include <Wire.h>
#include <Preferences.h>
#include "companion.h"
#include "monitor.h"

#define PIN_SDA 5
#define PIN_SCL 6
#define PIN_LED 8   // Onboard-LED, LOW = an
#define PIN_BTN 9   // BOOT-Taster, LOW = gedrueckt

U8G2_SSD1306_72X40_ER_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE, PIN_SCL, PIN_SDA);
Brain brain;
Monitor mon;
Preferences prefs;

static char line[1400];
static size_t lineLen = 0;

static void applyRotation() {
  u8g2.setDisplayRotation(mon.cfg.rotation == 2 ? U8G2_R2 : U8G2_R0);
}

static void sendFramebuffer(uint8_t led) {
  static const char hex[] = "0123456789abcdef";
  static char out[2 + 720 + 8];
  const uint8_t* b = u8g2.getBufferPtr();
  size_t k = 0;
  out[k++] = 'F'; out[k++] = '\t';
  for (int i = 0; i < 360; i++) { out[k++] = hex[b[i] >> 4]; out[k++] = hex[b[i] & 15]; }
  k += snprintf(out + k, sizeof(out) - k, "\t%u\n", led);
  Serial.write((const uint8_t*)out, k);
}

void setup() {
  setCpuFrequencyMhz(80);
  pinMode(PIN_BTN, INPUT_PULLUP);
  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, HIGH);

  Serial.setRxBufferSize(2048);
  Serial.setTxBufferSize(1024);
  Serial.begin(115200);

  prefs.begin("pixelmon", false);
  MonCfg c;
  if (prefs.getBytes("cfg", &c, sizeof c) == sizeof c && c.ver == 3) mon.cfg = c;

  u8g2.setBusClock(400000);
  u8g2.begin();
  applyRotation();
  u8g2.setContrast(mon.cfg.contrast);
  brain.setLang(mon.cfg.lang);
  brain.begin(millis(), esp_random());
}

void loop() {
  static uint32_t lastFrame = 0, rawSince = 0, pressT = 0, pcChangeT = 0, wakeUntil = 0;
  static bool raw = false, stable = false, prevStable = false, longDone = false;
  static bool lastPc = false, powerSave = false, localOff = false;
  static uint8_t lastContrast = 0, lastRotation = 0, lastLed = 0;

  uint32_t now = millis();

  // ---- Daten vom PC
  while (Serial.available()) {
    int c = Serial.read();
    if (c < 0) break;
    if (c == '\n') {
      line[lineLen] = 0;
      const char* reply = mon.handleLine(line, now);
      if (reply) Serial.print(reply);
      lineLen = 0;
    } else if (c != '\r') {
      if (lineLen < sizeof(line) - 1) line[lineLen++] = (char)c;
    }
  }
  if (mon.cfgDirty) { prefs.putBytes("cfg", &mon.cfg, sizeof mon.cfg); mon.cfgDirty = false; }
  if (mon.cfg.rotation != lastRotation) { applyRotation(); lastRotation = mon.cfg.rotation; }
  brain.setTalk(mon.cfg.pixelTalk);
  brain.setLang(mon.cfg.lang);

  // ---- Taster entprellen
  bool r = digitalRead(PIN_BTN) == LOW;
  if (r != raw) { raw = r; rawSince = now; }
  if (raw != stable && now - rawSince >= 25) stable = raw;

  if (now - lastFrame < 20) { delay(1); return; }
  lastFrame = now;

  mon.tick(now);
  bool pc = mon.pcOn;
  if (pc != lastPc) { brain.setPc(pc); lastPc = pc; pcChangeT = now; wakeUntil = 0; localOff = false; }

  bool pressed = stable && !prevStable, released = !stable && prevStable;
  prevStable = stable;
  uint8_t led = 0;
  bool displayOn = true;

  if (pc) {
    // ---- PC-Monitor
    if (pressed) { pressT = now; longDone = false; }
    int8_t vp = mon.virtPress;                        // Taster im PC-Fenster
    mon.virtPress = -1;
    if (vp >= 0) {
      if (localOff) localOff = false;
      else if (vp == 0) mon.nextPage(now);
      else switch (mon.cfg.longPress) {
        case 1: localOff = true; break;
        case 2: mon.gotoPixel(now); break;
        case 3: mon.prevPage(now); break;
        default: mon.toggleAuto(now); break;
      }
    }
    if (localOff) {                                   // Display per Taster aus: jeder Druck schaltet ein
      if (pressed) { localOff = false; longDone = true; }
    } else {
      if (stable && !longDone && now - pressT >= 700) {
        longDone = true;
        switch (mon.cfg.longPress) {
          case 1: localOff = true; break;
          case 2: mon.gotoPixel(now); break;
          case 3: mon.prevPage(now); break;
          default: mon.toggleAuto(now); break;
        }
      }
      if (released && !longDone) mon.nextPage(now);
    }

    if (mon.msgNew) { mon.msgNew = false; brain.message(mon.msg, mon.msgUntil - now); }

    brain.pcData(mon.load, mon.alert);
    brain.update(now, false);
    bool face = now - pcChangeT < 1600 || mon.active(mon.msgUntil, now);
    if (face || !mon.draw(u8g2, now)) drawFace(u8g2, brain.f, u8g2_font_5x7_tf);
    led = mon.ledLevel(now);

    if (mon.active(mon.identifyUntil, now)) {         // Identifizieren: Display blinkt, LED an
      if ((now / 250) & 1) { u8g2.setDrawColor(2); u8g2.drawBox(0, 0, 72, 40); u8g2.setDrawColor(1); }
      led = 255;
    }
    if (localOff || mon.powerMode == 2) {
      displayOn = false;
      if (!mon.active(mon.ledTestUntil, now)) led = 0;
    }
  } else {
    // ---- Ohne PC: Pixel oder Display aus
    bool sleepDisplay = mon.cfg.offNoPc && now - pcChangeT > 2500 && (int32_t)(now - wakeUntil) >= 0;
    if (sleepDisplay) {
      if (pressed) wakeUntil = now + 30000;           // Taster weckt Pixel fuer 30 s
      displayOn = false;
      brain.update(now, false);
    } else {
      brain.update(now, stable);
      drawFace(u8g2, brain.f, u8g2_font_5x7_tf);
      led = brain.led;
    }
  }

  if (displayOn) {
    if (powerSave) { u8g2.setPowerSave(0); powerSave = false; }
    u8g2.sendBuffer();
  } else if (!powerSave) {
    u8g2.setPowerSave(1); powerSave = true;
  }
  if (mon.wantFb) {                                    // Live-Spiegel fuer das PC-Fenster
    mon.wantFb = false;
    if (!displayOn) u8g2.clearBuffer();
    sendFramebuffer(lastLed);
  }

  uint8_t contrast = mon.cfg.contrast;
  if (!pc && brain.dim) contrast = 1;
  if (pc && mon.powerMode == 1) contrast = mon.powerContrast;
  if (contrast != lastContrast) { u8g2.setContrast(contrast); lastContrast = contrast; }

  led = (uint8_t)((uint16_t)led * mon.cfg.ledMax / 255);
  lastLed = led;
  analogWrite(PIN_LED, 255 - led);   // LED ist active-low
}
