// ---------------------------------------------------------------------------
//  Desktop-Companion "Pixel" – Gesicht + Gehirn
//  Fuer ESP32-C3 mit 0,42" OLED (SSD1306, 72x40), BOOT-Taster, Onboard-LED
//  Plattformunabhaengig: laeuft auf dem ESP und im Host-Simulator.
// ---------------------------------------------------------------------------
#pragma once
#include <stdint.h>
#include <math.h>
#include <string.h>
#include <initializer_list>

namespace cfg {
constexpr int W = 72, H = 40;
constexpr uint32_t SLEEP_AFTER_MS   = 180000;  // nach 3 min ohne Beachtung einschlafen
constexpr uint32_t SLEEPY_AFTER_MS  = 90000;   // ab 1,5 min muede
constexpr uint32_t CLICK_GAP_MS     = 350;     // max. Pause zwischen Mehrfach-Klicks
constexpr uint32_t HOLD_MS          = 550;     // ab hier gilt Gedrueckthalten (Kitzeln)
constexpr uint32_t OVERTICKLE_MS    = 4000;    // so lange kitzeln -> schwindelig
}

// ------------------------------------------------------------------ Tweening
struct Tw {
  float v = 0, t = 0;
  void set(float x) { t = x; }
  void snap(float x) { v = t = x; }
  void step(float k) { v += (t - v) * k; }
};

enum Style : uint8_t { ST_NORMAL, ST_HEART, ST_SPIRAL, ST_SQUINT, ST_CLOSED };

struct Face {
  Tw w, h, r, gx, gy, angry, sad, happy, lid, offY, sL, sR, shake, bounce;
  Style style = ST_NORMAL;
  float blink = 1;  // 0 = zu, 1 = offen
  bool blush = false, sweat = false, notes = false, zzz = false, invert = false;
  const char* text = nullptr;
  uint32_t t = 0;
};

// ------------------------------------------------------------------ Zeichnen
// Eigene, geclippte Primitive: Augen duerfen ruhig aus dem Bild ragen.
namespace gfx {

static inline int ir(float f) { return (int)lroundf(f); }

template <class D> static void hline(D& d, int x0, int x1, int y) {
  if (y < 0 || y >= cfg::H) return;
  if (x0 < 0) x0 = 0;
  if (x1 > cfg::W) x1 = cfg::W;
  if (x1 > x0) d.drawBox(x0, y, x1 - x0, 1);
}

template <class D> static void box(D& d, int x, int y, int w, int h) {
  for (int j = 0; j < h; j++) hline(d, x, x + w, y + j);
}

template <class D> static void pixel(D& d, int x, int y) {
  if (x >= 0 && y >= 0 && x < cfg::W && y < cfg::H) d.drawPixel(x, y);
}

template <class D> static void line(D& d, int x0, int y0, int x1, int y1) {
  int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
  int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  for (;;) {
    pixel(d, x0, y0);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}

template <class D> static void thick(D& d, float x0, float y0, float x1, float y1) {
  line(d, ir(x0), ir(y0), ir(x1), ir(y1));
  line(d, ir(x0), ir(y0) + 1, ir(x1), ir(y1) + 1);
}

template <class D> static void ellipse(D& d, float cx, float cy, float rx, float ry) {
  if (rx <= 0 || ry <= 0) return;
  for (int y = (int)floorf(cy - ry); y <= (int)ceilf(cy + ry); y++) {
    float dy = (y + 0.5f - cy) / ry;
    if (dy < -1 || dy > 1) continue;
    float half = rx * sqrtf(1 - dy * dy);
    hline(d, ir(cx - half), ir(cx + half), y);
  }
}

template <class D> static void rrect(D& d, float x, float y, float w, float h, float r) {
  int X = ir(x), Y = ir(y), Wi = ir(w), Hi = ir(h);
  float m = (Wi < Hi ? Wi : Hi) * 0.5f;
  if (r > m) r = m;
  for (int j = 0; j < Hi; j++) {
    float dy = 0;
    if (j < r) dy = r - j - 0.5f;
    else if (j > Hi - 1 - r) dy = j + 0.5f - (Hi - r);
    float inset = 0;
    if (dy > 0) { float q = r * r - dy * dy; inset = r - sqrtf(q > 0 ? q : 0); }
    hline(d, X + ir(inset), X + Wi - ir(inset), Y + j);
  }
}

// schraeges Augenlid: deckt ein Dreieck oben ab. lowRight: welche Seite tiefer ist
template <class D> static void slant(D& d, int L, int R, int top, float depth, bool lowRight) {
  if (depth < 0.8f) return;
  int n = ir(depth);
  for (int i = 0; i <= n; i++) {
    int cw = ir((R - L + 2) * (1.0f - (float)i / depth));
    if (cw <= 0) continue;
    if (lowRight) hline(d, R + 1 - cw, R + 1, top + i);
    else hline(d, L - 1, L - 1 + cw, top + i);
  }
}

template <class D> static void heart(D& d, float cx, float cy, float s) {
  float yt = cy - s * 0.25f;
  ellipse(d, cx - s * 0.48f, yt, s * 0.55f, s * 0.55f);
  ellipse(d, cx + s * 0.48f, yt, s * 0.55f, s * 0.55f);
  float yb = cy + s * 0.95f;
  for (int y = ir(yt); y <= ir(yb); y++) {
    float t = (y - yt) / (yb - yt);
    float half = s * 1.02f * (1 - t);
    hline(d, ir(cx - half), ir(cx + half) + 1, y);
  }
}

template <class D> static void spiral(D& d, float cx, float cy, float rmax, float phase, int dir) {
  const int N = 34;
  float px = cx, py = cy;
  for (int i = 1; i <= N; i++) {
    float a = (i * 0.42f + phase) * dir;
    float rr = rmax * i / N;
    float x = cx + cosf(a) * rr, y = cy + sinf(a) * rr;
    line(d, ir(px), ir(py), ir(x), ir(y));
    px = x; py = y;
  }
}

template <class D> static void squint(D& d, float cx, float cy, float s, int side) {
  // linkes Auge ">", rechtes Auge "<"
  float tip = cx - side * s * 0.55f, back = cx + side * s * 0.6f;
  thick(d, back, cy - s * 0.55f, tip, cy);
  thick(d, tip, cy, back, cy + s * 0.55f);
}

template <class D> static void closedEye(D& d, float cx, float cy, float w) {
  float hw = w * 0.5f;
  float px = cx - hw, py = cy + 3;
  for (int i = 1; i <= 12; i++) {
    float x = -hw + w * i / 12.0f;
    float y = cy + 3 - 3.0f * (1 - (x * x) / (hw * hw));  // Boegen wie "︶"
    thick(d, px, py, cx + x, y);
    px = cx + x; py = y;
  }
}

template <class D> static void note(D& d, int x, int y) {
  ellipse(d, x, y, 2.2f, 1.7f);
  line(d, x + 2, y - 7, x + 2, y);
  line(d, x + 2, y - 7, x + 5, y - 4);
}

template <class D> static void drop(D& d, float x, float y) {
  ellipse(d, x, y + 2.5f, 2.2f, 2.4f);
  line(d, ir(x), ir(y - 2), ir(x), ir(y));
  pixel(d, ir(x) - 1, ir(y));
  pixel(d, ir(x) + 1, ir(y));
}
}  // namespace gfx

// Font wird vom Aufrufer gesetzt (5x7). D = U8G2 (Arduino) oder Host-Shim.
template <class D> void drawFace(D& d, Face& f, const uint8_t* font) {
  using namespace gfx;
  d.clearBuffer();
  d.setDrawColor(1);
  const float t = (float)f.t;
  float sh = f.shake.v > 0.05f ? sinf(t * 0.11f) * f.shake.v : 0;
  float bob = f.bounce.v > 0.05f ? -fabsf(sinf(t * 0.016f)) * f.bounce.v : 0;
  float cyBase = 20 + f.offY.v + bob;

  for (int side = -1; side <= 1; side += 2) {
    float persp = 1 + side * f.gx.v * 0.10f;
    float sc = side < 0 ? f.sL.v : f.sR.v;
    float w = f.w.v * persp;
    float h = f.h.v * persp * sc * f.blink;
    float cx = 36 + side * 15 + f.gx.v * 9 + sh;
    float cy = cyBase + f.gy.v * 5;

    switch (f.style) {
      case ST_NORMAL: {
        if (h < 2.5f) { box(d, ir(cx - w / 2), ir(cy) - 1, ir(w), 2); break; }
        float x0 = cx - w / 2, y0 = cy - h / 2;
        d.setDrawColor(1);
        rrect(d, x0, y0, w, h, f.r.v);
        d.setDrawColor(0);
        int L = ir(x0), R = ir(x0 + w), top = ir(y0);
        if (f.lid.v > 0.02f) box(d, L - 1, top - 1, R - L + 2, ir(f.lid.v * h) + 1);
        slant(d, L, R, top, f.angry.v * h * 0.6f, side < 0);  // Wut: innen tiefer
        slant(d, L, R, top, f.sad.v * h * 0.6f, side > 0);    // Trauer: aussen tiefer
        if (f.happy.v > 0.02f) {
          float ry = h * 0.62f, rx = w * 0.8f;
          ellipse(d, cx, y0 + h + ry - f.happy.v * h * 0.72f, rx, ry);
        }
        d.setDrawColor(1);
      } break;
      case ST_HEART: heart(d, cx, cy - 1, 7.5f + 0.9f * sinf(t * 0.012f)); break;
      case ST_SPIRAL: spiral(d, cx, cy, 11, t * 0.009f, side); break;
      case ST_SQUINT: squint(d, cx, cy, 13, side); break;
      case ST_CLOSED: closedEye(d, cx, cy + sinf(t * 0.0015f) * 1.5f, w * 0.85f); break;
    }

    if (f.blush) {
      float by = cy + (f.style == ST_NORMAL ? h / 2 : 9) + 2;
      for (int k = 0; k < 3; k++) {
        int x = ir(cx - 6 + k * 4);
        line(d, x, ir(by) + 2, x + 2, ir(by));
      }
    }
  }

  if (f.sweat) drop(d, 66, 3 + fmodf(t / 90.0f, 7));
  if (f.notes) {
    for (int k = 0; k < 2; k++) {
      float p = fmodf(t / 1700.0f + k * 0.5f, 1.0f);
      note(d, ir(60 + p * 7), ir(24 - p * 16));
    }
  }
  d.setFont(font);
  if (f.zzz) {
    for (int k = 0; k < 3; k++) {
      float p = fmodf(t / 2400.0f + k / 3.0f, 1.0f);
      int y = ir(18 - p * 11);
      if (y >= 7) d.drawStr(ir(55 + p * 12), y, p < 0.45f ? "z" : "Z");
    }
  }
  if (f.text) {
    int tw = d.getUTF8Width(f.text);
    int x = (cfg::W - tw) / 2;
    if (tw > cfg::W) x = cfg::W - (int)((f.t / 22) % (uint32_t)(tw + cfg::W));   // Laufschrift
    d.setDrawColor(0);
    gfx::box(d, 0, 32, cfg::W, 8);
    d.setDrawColor(1);
    d.drawUTF8(x, 39, f.text);
  }
  if (f.invert) {
    d.setDrawColor(2);
    d.drawBox(0, 0, cfg::W, cfg::H);
    d.setDrawColor(1);
  }
}

// ------------------------------------------------------------------ Gehirn
enum Mood : uint8_t {
  M_NEUTRAL, M_CONTENT, M_HAPPY, M_LOVE, M_ANNOYED, M_ANGRY, M_GRUMPY, M_SAD,
  M_SURPRISED, M_SLEEPY, M_ASLEEP, M_DIZZY, M_GIGGLE, M_SNEEZE_PRE, M_SNEEZE,
  M_YAWN, M_PARTY, M_SUSPICIOUS, M_WINK, M_CURIOUS, M_HUM, M_LONELY, M_BORED,
  M_HOT, M_WORKING, M_CHILL
};
enum Led : uint8_t { L_OFF, L_FLASH, L_HEART, L_ALARM, L_FLICKER, L_BREATHE, L_WOBBLE, L_STROBE };


class Brain {
 public:
  Face f;
  uint8_t led = 0;     // LED-Helligkeit 0..255
  bool dim = false;    // Display dimmen (Schlaf)
  int affection = 60;  // 0..100 – wie sehr er dich gerade mag

  void begin(uint32_t now, uint32_t seed) {
    rng = seed ? seed : 0x1234567;
    this->now = lastT = lastInteract = lastDecay = now;
    f.w.snap(22); f.h.snap(24); f.r.snap(6); f.sL.snap(1); f.sR.snap(1);
    openT = now;
    nextBlink = now + 2500; nextLook = now + 1500; nextIdle = now + 20000;
    enterMood(M_HAPPY, 1800, tr("Hallo!", "Hello!"));
  }

  // ---------------------------------------------------- PC-Monitor-Modus
  // Wird vom PC-Monitor aufgerufen: Pixel reagiert auf Last und Warnungen.
  void setPc(bool on) {
    if (on == pcMode) return;
    pcMode = on;
    lastInteract = now;
    clicks = 0; holding = false;
    if (on) {
      if (sleeping) { sleeping = false; dim = false; openT = now; }
      enterMood(M_HAPPY, 1800, tr("Hallo PC!", "Hi PC!"));
    } else {
      enterMood(M_SAD, 2200, tr("Tschuess PC..", "Bye PC.."));
    }
  }
  void pcData(int load, int alert) {
    pcLoad = load; pcAlert = alert;
    if (pcMode) lastInteract = now;
  }
  bool inPcMode() const { return pcMode; }
  void setTalk(bool on) { talk = on; }
  void setLang(uint8_t l) { lang = l ? 1 : 0; }
  // Nachricht vom PC: Pixel freut sich und zeigt den Text (lange Texte laufen durch)
  void message(const char* s, uint32_t ms) { enterMood(M_HAPPY, ms, s); textUntil = now + ms; }

  void update(uint32_t now_, bool down) {
    now = now_;
    uint32_t dt = now - lastT; lastT = now;
    if (dt > 100) dt = 100;
    f.t = now;

    handleButton(pcMode ? false : down);

    // Stimmung abgelaufen?
    if (moodUntil && (int32_t)(now - moodUntil) >= 0) {
      moodUntil = 0;
      if (chainOn) { chainOn = false; enterMood(chainM, chainDur, nullptr); }
      else evalBase();
    }
    if (!moodUntil && !sleeping && !holding) evalBase();

    // Zuneigung sinkt langsam, wenn man ihn ignoriert
    if (now - lastDecay >= (sleeping ? 30000u : 20000u)) {
      lastDecay = now;
      if (now - lastInteract > 15000 && affection > 0) affection--;
    }

    if (holding) whileHolding();
    else if (sleeping) sleepTalk();
    else if (!moodUntil && (int32_t)(now - nextIdle) >= 0) idleEvent();

    if (mood == M_PARTY) partyTick();
    updateBlink();
    updateLook();
    applyTargets(dt);
    updateLed();

    if (text && (int32_t)(now - textUntil) >= 0) text = nullptr;
    f.text = text;
  }

 private:
  uint32_t rng = 1, now = 0, lastT = 0, lastInteract = 0, lastDecay = 0;
  Mood mood = M_NEUTRAL; uint32_t moodStart = 0, moodUntil = 0;
  bool chainOn = false; Mood chainM = M_NEUTRAL; uint32_t chainDur = 0;
  bool sleeping = false;
  bool pcMode = false, talk = true; int pcLoad = 0, pcAlert = 0;
  uint8_t lang = 0;   // 0 Deutsch, 1 Englisch
  int pokes = 0; uint32_t lastPoke = 0;
  bool prevDown = false, holding = false, overTickled = false;
  uint32_t pressT = 0, releaseT = 0, nextGiggle = 0; uint8_t clicks = 0;
  uint32_t nextBlink = 0, blinkT = 0; bool blinking = false, dbl = false;
  uint32_t nextLook = 0, nextIdle = 0, openT = 0, nextSleepTalk = 0, nextParty = 0;
  float lookX = 0, lookY = 0; int sideBias = 1;
  Style partyStyle = ST_NORMAL;
  const char* text = nullptr; uint32_t textUntil = 0;
  Led ledMode = L_OFF; uint32_t ledT = 0, ledUntil = 0, nextFlick = 0; uint8_t flick = 0;

  uint32_t rnd() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
  uint32_t rr(uint32_t a, uint32_t b) { return a + rnd() % (b - a + 1); }
  float rf(float a, float b) { return a + (b - a) * (rnd() % 10001) / 10000.0f; }
  const char* tr(const char* de, const char* en) const { return lang ? en : de; }
  const char* pickL(std::initializer_list<const char*> de, std::initializer_list<const char*> en) {
    const std::initializer_list<const char*>& l = lang ? en : de;
    return *(l.begin() + rnd() % l.size());
  }
  template <typename... A> const char* pick(A... a) {
    const char* arr[] = {a...};
    return arr[rnd() % sizeof...(a)];
  }

  void say(const char* s, uint32_t ms) { text = s; textUntil = now + ms; }
  void setLed(Led m, uint32_t dur) { ledMode = m; ledT = now; ledUntil = dur ? now + dur : 0; }
  void chain(Mood m, uint32_t dur) { chainOn = true; chainM = m; chainDur = dur; }
  void touch() { lastInteract = now; nextIdle = now + rr(15000, 40000); }

  // ---------------------------------------------------------- Stimmungen
  void enterMood(Mood m, uint32_t dur, const char* txt) {
    mood = m; moodStart = now; moodUntil = dur ? now + dur : 0; chainOn = false;
    uint32_t td = dur ? (dur < 2600 ? dur : 2600) : 2000;
    const char* s = txt;
    switch (m) {
      case M_SURPRISED: if (!s) s = pickL({"Hey!", "Huch!", "Ja?", "Hm?", "Was?"}, {"Hey!", "Huh?", "Yes?", "Hm?", "What?"}); setLed(L_FLASH, 400); break;
      case M_ANNOYED:   if (!s) s = pickL({"Lass das!", "Ernsthaft?", "Hoer auf!", "Nerv nicht!"}, {"Stop it!", "Seriously?", "Quit it!", "Don't!"}); setLed(L_FLASH, 400); break;
      case M_ANGRY:     if (!s) s = pickL({"ICH BEISS!", "GRRRRR!", "RAAAH!!", "JETZT REICHTS"}, {"I BITE!", "GRRRRR!", "RAAAH!!", "THAT'S IT!"}); setLed(L_ALARM, dur); break;
      case M_GRUMPY:    if (!s) s = pickL({"Hmpf.", "Pff.", "Beleidigt.", "Bin sauer."}, {"Hmph.", "Pff.", "Offended.", "I'm mad."}); sideBias = (rnd() & 1) ? 1 : -1; break;
      case M_LOVE:      if (!s) s = pickL({"Hihi <3", "Schnurr..", "Mehr!", "Hach..", "<3 <3 <3"}, {"Hehe <3", "Purr..", "More!", "Aww..", "<3 <3 <3"}); setLed(L_HEART, dur); break;
      case M_GIGGLE:    setLed(L_FLICKER, 0); break;
      case M_DIZZY:     if (!s) s = pickL({"Alles dreht..", "Uff...", "Wo bin ich?"}, {"Spinning..", "Ugh...", "Where am I?"}); setLed(L_WOBBLE, dur); break;
      case M_SNEEZE_PRE: if (!s) s = tr("Ha... ha...", "Ah... ah..."); break;
      case M_SNEEZE:    if (!s) s = tr("HATSCHI!", "ACHOO!"); setLed(L_FLASH, 500); break;
      case M_YAWN:      if (!s) s = tr("Hoaaah", "Yaaawn"); break;
      case M_HUM:       if (!s) s = pickL({"La la la~", "Dum di dum~", "Pfeif pfeif~"}, {"La la la~", "Dum di dum~", "Whistle~"}); break;
      case M_SUSPICIOUS: if (!s) s = pickL({"Hm...", "Verdaechtig.", "Ich seh dich."}, {"Hm...", "Suspicious.", "I see you."}); sideBias = (rnd() & 1) ? 1 : -1; break;
      case M_CURIOUS:   if (!s) s = pickL({"Oh?", "Was ist das?", "Ooh!"}, {"Oh?", "What's that?", "Ooh!"}); break;
      case M_LONELY:    if (!s) s = pickL({"Hallo..?", "Ist da wer?", "Huhu?"}, {"Hello..?", "Anyone there?", "Yoo-hoo?"}); break;
      case M_BORED:     if (!s) s = pickL({"Langweilig..", "Mir ist fad.", "Spiel mit mir"}, {"Boring..", "So bored.", "Play with me"}); break;
      case M_PARTY:     if (!s) s = "PARTY!!"; setLed(L_STROBE, dur); nextParty = now; break;
      case M_ASLEEP:
        sleeping = true; dim = true; setLed(L_BREATHE, 0);
        nextSleepTalk = now + rr(60000, 150000);
        break;
      default: break;
    }
    if (s) say(s, td);
  }

  void evalBase() {
    if (sleeping) { mood = M_ASLEEP; return; }
    if (pcMode) {
      if (pcAlert > 0) mood = M_HOT;
      else if (pcLoad >= 85) mood = M_WORKING;
      else if (pcLoad >= 35) mood = M_CONTENT;
      else if (pcLoad >= 6) mood = M_NEUTRAL;
      else mood = M_CHILL;
      return;
    }
    uint32_t idle = now - lastInteract;
    if (idle > cfg::SLEEP_AFTER_MS) { goSleep(tr("Hoaaah", "Yaaawn")); return; }
    if (idle > cfg::SLEEPY_AFTER_MS) mood = M_SLEEPY;
    else if (affection < 25) mood = M_SAD;
    else if (affection > 75) mood = M_CONTENT;
    else mood = M_NEUTRAL;
  }

  void goSleep(const char* txt) { enterMood(M_YAWN, 1800, txt); chain(M_ASLEEP, 0); }

  void wake(bool happy) {
    sleeping = false; dim = false; openT = now; setLed(L_OFF, 0);
    if (affection < 25) enterMood(M_SAD, 2600, pickL({"Wo warst du?", "Endlich..."}, {"Where were you?", "Finally..."}));
    else if (happy) enterMood(M_HAPPY, 2000, pickL({"Morgen! :)", "Da bist du!", "Ausgeschlafen!"}, {"Morning! :)", "There you are!", "Well rested!"}));
    else enterMood(M_GRUMPY, 2500, pickL({"Hmpf.", "5 Min noch..", "Was denn?!"}, {"Hmph.", "5 more min..", "What now?!"}));
  }

  void idleEvent() {
    nextIdle = now + rr(15000, 45000);
    if (pcMode) {
      if (!talk) return;
      switch (mood) {
        case M_HOT:     say(pickL({"Mir ist heiss!", "Puh, warm hier", "Luefter an!", "Ich schmelze!"}, {"So hot!", "Phew, warm", "Fans on!", "I'm melting!"}), 2400); return;
        case M_WORKING: say(pickL({"Volle Power!", "Ich schwitze..", "Ganz schoen viel", "Gib alles!"}, {"Full power!", "Sweating..", "Busy busy", "Give it all!"}), 2400); return;
        case M_CONTENT: say(pickL({"Laeuft!", "Alles gut.", "Fleissig!", "Schnurrt :)"}, {"All good!", "Running fine", "Busy bee!", "Purring :)"}), 2200); return;
        case M_CHILL:   say(pickL({"Langweilig..", "Zock was!", "Gaehn...", "Chillig."}, {"Boring..", "Play a game!", "Yawn...", "Chill."}), 2200); return;
        default: break;   // neutral: normale Spaesse (summen, niesen, zwinkern...)
      }
    }
    uint32_t idle = now - lastInteract;
    uint32_t r = rnd() % 100;
    if (idle > 60000 && r < 30) enterMood(M_YAWN, 1800, nullptr);
    else if (idle > 100000 && r < 55) enterMood(M_LONELY, 2600, nullptr);
    else if (r < 12) { enterMood(M_SNEEZE_PRE, 1000, nullptr); chain(M_SNEEZE, 800); }
    else if (r < 30) enterMood(M_HUM, 3600, nullptr);
    else if (r < 45) enterMood(M_SUSPICIOUS, 2600, nullptr);
    else if (r < 58) enterMood(M_WINK, 650, nullptr);
    else if (r < 72) enterMood(M_CURIOUS, 1900, nullptr);
    else if (idle > 45000) enterMood(M_BORED, 2400, nullptr);
  }

  void sleepTalk() {
    if ((int32_t)(now - nextSleepTalk) >= 0) {
      nextSleepTalk = now + rr(60000, 150000);
      say(pickL({"mjam..", "*schnarch*", "Kekse...", "nur 5 Min.."}, {"nom nom..", "*snore*", "cookies...", "5 more min.."}), 2200);
    }
  }

  // ---------------------------------------------------------- Taster
  void handleButton(bool down) {
    if (down && !prevDown) {             // gedrueckt
      pressT = now; touch();
      f.h.v *= 0.8f; f.w.v *= 1.06f;     // sofortiges "Zusammenzucken"
    }
    if (down && !holding && now - pressT >= cfg::HOLD_MS) { holding = true; clicks = 0; holdStart(); }
    if (!down && prevDown) {             // losgelassen
      releaseT = now; touch();
      if (holding) { holding = false; holdEnd(); }
      else clicks++;
    }
    if (!down && clicks && now - releaseT > cfg::CLICK_GAP_MS) { onClicks(clicks); clicks = 0; }
    prevDown = down;
  }

  void onClicks(uint8_t n) {
    if (sleeping || (chainOn && chainM == M_ASLEEP)) { chainOn = false; sleeping = true; wake(n >= 2); return; }
    if (n == 1) poke();
    else if (n == 2) pet();
    else if (n == 3) goSleep(tr("Gute Nacht!", "Good night!"));
    else { pokes = 0; enterMood(M_PARTY, 6000, nullptr); }
  }

  void poke() {
    pokes = (now - lastPoke < 5000) ? pokes + 1 : 1;
    lastPoke = now;
    if (pokes >= 5) { affection -= 8; pokes = 2; enterMood(M_ANGRY, 2200, nullptr); chain(M_GRUMPY, 4500); }
    else if (pokes >= 3) { affection -= 3; enterMood(M_ANNOYED, 1700, nullptr); }
    else { affection += 2; enterMood(M_SURPRISED, 1100, nullptr); }
    clampAff();
  }

  void pet() {
    bool lonely = affection < 25;
    pokes = 0; affection += 15; clampAff();
    enterMood(M_LOVE, 3200, lonely ? tr("Endlich!! <3", "Finally!! <3") : nullptr);
  }

  void holdStart() {
    if (sleeping) { sleeping = false; dim = false; openT = now; }
    overTickled = false;
    enterMood(M_GIGGLE, 0, nullptr);
    nextGiggle = now;
  }
  void whileHolding() {
    if (!overTickled && now - pressT > cfg::OVERTICKLE_MS) {
      overTickled = true; say(tr("Zu viel!!", "Too much!!"), 1500); nextGiggle = now + 1500;
    }
    if ((int32_t)(now - nextGiggle) >= 0) {
      nextGiggle = now + 1400;
      say(overTickled ? pickL({"Aufhoeren!!", "Hilfeee!", "Gnade!"}, {"Stop it!!", "Heeelp!", "Mercy!"}) : pickL({"Hihihi!", "Kitzelig!", "Haha stop!", "Hihi nein!"}, {"Hehehe!", "Ticklish!", "Haha stop!", "Hehe no!"}), 1400);
    }
  }
  void holdEnd() {
    if (overTickled) { affection += 2; enterMood(M_DIZZY, 3500, nullptr); }
    else { affection += 8; enterMood(M_HAPPY, 1500, pickL({"Puh!", "Nochmal!", "Hihi.."}, {"Phew!", "Again!", "Hehe.."})); }
    clampAff();
    setLed(mood == M_DIZZY ? L_WOBBLE : L_OFF, mood == M_DIZZY ? 3500 : 0);
  }
  void clampAff() { if (affection < 0) affection = 0; if (affection > 100) affection = 100; }

  // ---------------------------------------------------------- Animation
  void partyTick() {
    if ((int32_t)(now - nextParty) < 0) return;
    nextParty = now + 260;
    static const Style s[] = {ST_NORMAL, ST_HEART, ST_SQUINT, ST_SPIRAL, ST_NORMAL};
    partyStyle = s[rnd() % 5];
    lookX = rf(-1, 1); lookY = rf(-0.8f, 0.8f);
    f.invert = (rnd() % 3) == 0;
  }

  void updateBlink() {
    if (!blinking && (int32_t)(now - nextBlink) >= 0) { blinking = true; blinkT = now; dbl = (rnd() % 5) == 0; }
    float b = 1;
    if (blinking) {
      uint32_t e = now - blinkT;
      if (e < 70) b = 1 - e / 70.0f;
      else if (e < 180) b = (e - 70) / 110.0f;
      else if (dbl && e < 260) b = 1;
      else if (dbl && e < 330) b = 1 - (e - 260) / 70.0f;
      else if (dbl && e < 440) b = (e - 330) / 110.0f;
      else { blinking = false; nextBlink = now + rr(1800, 6000); }
    }
    uint32_t oe = now - openT;  // Augen langsam oeffnen (Start/Aufwachen)
    if (oe < 700) { float o = oe / 700.0f; b *= o * o * (3 - 2 * o); }
    f.blink = b;
  }

  void updateLook() {
    if (mood == M_PARTY) return;
    if ((int32_t)(now - nextLook) >= 0) {
      bool fast = mood == M_GIGGLE || mood == M_LONELY || mood == M_CURIOUS;
      nextLook = now + (fast ? rr(400, 1100) : rr(1200, 4200));
      if (rnd() % 100 < 35) { lookX = 0; lookY = 0; }
      else { lookX = rf(-1, 1); lookY = rf(-0.7f, 0.7f); }
    }
  }

  void applyTargets(uint32_t dt) {
    float w = 22, h = 24, r = 6, ang = 0, sad = 0, hap = 0, lid = 0, oy = 0, sl = 1, sr = 1, shk = 0, bnc = 0;
    float gx = lookX, gy = lookY;
    Style st = ST_NORMAL;
    bool blush = false, sweat = false, notes = false, zzz = false;
    uint32_t me = now - moodStart;
    switch (mood) {
      case M_CONTENT:   hap = 0.3f; break;
      case M_HAPPY:     hap = 1; bnc = 1.5f; break;
      case M_LOVE:      st = ST_HEART; blush = true; bnc = 1.5f; break;
      case M_ANNOYED:   ang = 0.55f; h = 20; sweat = true; break;
      case M_ANGRY:     ang = 1; h = 20; w = 24; shk = 1.6f; gx *= 0.3f; gy = 0.1f; break;
      case M_GRUMPY:    ang = 0.35f; lid = 0.3f; gx = 0.7f * sideBias; gy = 0.25f; break;
      case M_SAD:       sad = 0.7f; h = 22; gx *= 0.3f; gy = 0.6f; break;
      case M_SURPRISED: w = 26; h = 28; r = 9; gy = -0.2f; gx *= 0.3f; break;
      case M_SLEEPY:    lid = 0.45f; sad = 0.15f; gx *= 0.5f; break;
      case M_ASLEEP:    st = ST_CLOSED; zzz = true; gx = 0; gy = 0.3f; break;
      case M_DIZZY:     st = ST_SPIRAL; shk = 0.8f; gx = 0; gy = 0; break;
      case M_GIGGLE:    st = ST_SQUINT; blush = true; bnc = 3; shk = overTickled ? 1.6f : 0; break;
      case M_SNEEZE_PRE: lid = 0.25f + 0.35f * (me / 1000.0f); h = 22; gy = -0.7f; gx = 0; break;
      case M_SNEEZE:    st = me < 450 ? ST_SQUINT : ST_NORMAL; shk = me < 450 ? 3 : 0; gx = 0; break;
      case M_YAWN:      lid = 0.6f; h = 22; sad = 0.2f; gx = 0; gy = -0.3f; break;
      case M_PARTY:     st = partyStyle; w = 25; h = 27; r = 8; shk = 1.2f; bnc = 2; hap = (st == ST_NORMAL) ? 0.6f : 0; break;
      case M_SUSPICIOUS: sr = 0.55f; ang = 0.25f; gx = 0.7f * sideBias; gy = 0; break;
      case M_WINK:      sl = 0.05f; hap = 0.45f; break;
      case M_CURIOUS:   w = 25; h = 27; r = 8; sl = 1.12f; sr = 0.92f; gy = -0.6f; break;
      case M_HUM:       hap = 0.55f; notes = true; bnc = 1; w = 19; h = 21; gx = -0.45f; gy = 0; break;
      case M_LONELY:    sad = 0.45f; break;
      case M_BORED:     lid = 0.35f; gy = 0.3f; break;
      case M_HOT:       sad = 0.45f; h = 22; sweat = true; shk = pcAlert >= 2 ? 0.8f : 0; gy = -0.2f; break;
      case M_WORKING:   ang = 0.45f; lid = 0.1f; h = 22; shk = pcLoad > 95 ? 0.6f : 0; break;
      case M_CHILL:     lid = 0.4f; hap = 0.2f; gx *= 0.5f; break;
      default: break;
    }
    if (mood != M_PARTY) f.invert = false;
    if (text && st != ST_CLOSED) { oy -= 6; h *= 0.78f; w *= 0.94f; }
    else if (text) oy -= 4;

    f.style = st; f.blush = blush; f.sweat = sweat; f.notes = notes; f.zzz = zzz;
    f.w.set(w); f.h.set(h); f.r.set(r); f.angry.set(ang); f.sad.set(sad); f.happy.set(hap);
    f.lid.set(lid); f.offY.set(oy); f.sL.set(sl); f.sR.set(sr); f.shake.set(shk); f.bounce.set(bnc);
    f.gx.set(gx); f.gy.set(gy);

    float k = 1 - powf(0.72f, dt / 16.0f);
    float kg = 1 - powf(0.80f, dt / 16.0f);
    Tw* all[] = {&f.w, &f.h, &f.r, &f.angry, &f.sad, &f.happy, &f.lid, &f.offY, &f.sL, &f.sR, &f.shake, &f.bounce};
    for (Tw* p : all) p->step(k);
    f.gx.step(kg); f.gy.step(kg);
  }

  void updateLed() {
    if (ledUntil && (int32_t)(now - ledUntil) >= 0) setLed(sleeping ? L_BREATHE : L_OFF, 0);
    uint32_t e = now - ledT;
    float v = 0;
    switch (ledMode) {
      case L_FLASH:   v = 255 * expf(-(float)e / 110.0f); break;
      case L_HEART:   { uint32_t p = e % 1000; v = p < 90 ? 255 : (p >= 200 && p < 290) ? 160 : 0; } break;
      case L_ALARM:   v = ((e / 70) & 1) ? 255 : 0; break;
      case L_FLICKER: if ((int32_t)(now - nextFlick) >= 0) { flick = rnd() & 0xFF; nextFlick = now + 40; } v = flick; break;
      case L_BREATHE: v = (1 - cosf(e * 6.2832f / 4500.0f)) * 0.5f * 40; break;
      case L_WOBBLE:  v = (sinf(e * 0.02f) * sinf(e * 0.0031f) * 0.5f + 0.5f) * 200; break;
      case L_STROBE:  v = (e % 130) < 35 ? 255 : 0; break;
      default: v = 0;
    }
    led = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
  }
};
