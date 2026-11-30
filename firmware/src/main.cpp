// QuotaTV – shows your Claude usage on the NM-TV-154 (ESP32 + 1.54" ST7789).
// A companion script on your computer POSTs usage and sessions to /api/usage; the display renders them.
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <ArduinoJson.h>
#include <TFT_eSPI.h>
#include <time.h>
#include "settings.h"

static const char *HOSTNAME = "quotatv";
static const char *AP_NAME = "QuotaTV-Setup";
Settings cfg;

// Pick the English or German string depending on the language setting
inline const char *L(const char *en, const char *de) { return cfg.de() ? de : en; }

// Colors (RGB565)
static const uint16_t C_BG = 0x0841;      // near black
static const uint16_t C_ACCENT = 0xDBAA;  // orange #D97757 (Claude accounts, QuotaTV mark)
static const uint16_t C_CODEX = 0x6CDF;   // blue #6B9BFF (Codex accounts)
static const uint16_t C_TEXT = 0xFFFF;
static const uint16_t C_DIM = 0x8C71;
static const uint16_t C_TRACK = 0x2945;
static const uint16_t C_OK = 0x3E8A;
static const uint16_t C_WARN = 0xFE60;
static const uint16_t C_BAD = 0xF1A6;
static const uint16_t C_LOCK = 0x9AA8;    // muted orange for the lock screen

TFT_eSPI tft;
TFT_eSprite canvas(&tft);
bool haveCanvas = false;
WebServer server(80);

// ---------- Data model ----------
struct Window {
  String key;    // five_hour, seven_day, ... (translated on the display)
  String label;  // fallback label sent by the companion
  float pct = 0;
  time_t resets = 0;
};
static const int MAX_WIN = 3;
struct Account {
  String name;      // account key sent by the companion
  String provider;  // "claude" (default) or "codex" (experimental) – picks the accent color
  String plan;
  String error;
  Window windows[MAX_WIN];
  int windowCount = 0;
  // Week overview: usage per day in % of the weekly limit, last entry = today
  static const int DAYS = 7;
  int8_t dayWd[DAYS];  // 0 = Monday ... 6 = Sunday, -1 = unknown
  String dayLabel[DAYS];
  float dayPct[DAYS] = {0};
  int dayCount = 0;
  uint32_t lastUpdateMs = 0;
  bool haveValues = false;
  // Running Claude Code sessions: b = working, w = waiting for you, i = idle
  struct Sess {
    String name;
    char st = 'i';
    uint32_t since = 0;  // seconds since last status change (at send time)
  };
  static const int MAX_SESS = 5;
  Sess sess[MAX_SESS];
  int sessCount = 0, nBusy = 0, nWait = 0, nIdle = 0;
  bool haveSessions = false;
  uint32_t sessAtMs = 0;
};
static const int MAX_ACC = 4;
Account accounts[MAX_ACC];
int accountCount = 0;

// Pages: per account "usage" and/or "sessions", depending on settings
struct PageRef {
  int acc;
  bool sess;
};
PageRef pageList[MAX_ACC * 2];
int pageCount = 0;
int page = 0;  // index into pageList
int current = 0;
bool sessionsPage = false;

void applyPage() {
  pageCount = 0;
  for (int i = 0; i < accountCount; i++) {
    uint8_t pg = cfg.pagesFor(accounts[i].name);
    if (pg & PAGE_USAGE) pageList[pageCount++] = {i, false};
    if (pg & PAGE_SESSIONS) pageList[pageCount++] = {i, true};
  }
  if (pageCount == 0) return;
  page %= pageCount;
  current = pageList[page].acc;
  sessionsPage = pageList[page].sess;
}

// Lock screen: when the companion has not pushed for cfg.awaySec, it is considered away.
// Unlock with the tap PIN (each digit = number of taps, a pause > 1.2 s ends the digit) or by the next push.
uint32_t lastSeenMs = 0;
bool wallpaperOn = false;
uint32_t wakeUntilMs = 0;
String pinEntered;
int pinTaps = 0;
uint32_t pinLastTapMs = 0, pinWrongUntilMs = 0;
uint32_t previewUntilMs = 0;  // GET /api/wallpaper: 60 s preview
uint32_t restartAtMs = 0;     // restart after a password change (OTA only picks it up after reboot)

Account *findAccount(const String &name, bool create) {
  for (int i = 0; i < accountCount; i++)
    if (accounts[i].name == name) return &accounts[i];
  if (!create || accountCount >= MAX_ACC) return nullptr;
  accounts[accountCount].name = name;
  return &accounts[accountCount++];
}

// ---------- Backlight ----------
const uint8_t BRIGHT_STEPS[] = {100, 50, 15};  // long press cycles through these (share of cfg.brightDay)
uint8_t brightIdx = 0;
uint8_t pctTo255(int pct) { return (uint8_t)constrain(pct * 255 / 100, 3, 255); }
uint8_t dayLevel() { return pctTo255(cfg.brightDay * BRIGHT_STEPS[brightIdx] / 100); }
void setBacklight(uint8_t v) { ledcWrite(0, 255 - v); }  // backlight is active-low (original: duty = (1-b)*255)

uint16_t accentOf(const Account &a) { return a.provider == "codex" ? C_CODEX : C_ACCENT; }

// ---------- Formatting ----------
uint16_t barColor(float pct) {
  if (pct >= 85) return C_BAD;
  if (pct >= 60) return C_WARN;
  return C_OK;
}

String fmtDuration(long secs) {
  if (secs < 0) secs = 0;
  long d = secs / 86400, h = (secs % 86400) / 3600, m = (secs % 3600) / 60;
  char b[24];
  if (d > 0) snprintf(b, sizeof b, "%ld%s %ldh", d, L("d", "T"), h);
  else if (h > 0) snprintf(b, sizeof b, "%ldh %02ldm", h, m);
  else snprintf(b, sizeof b, "%ldm", m);
  return b;
}

const char *weekdayShort(int tmWday) {  // tm_wday: 0 = Sunday
  static const char *EN[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  static const char *DE[] = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
  return cfg.de() ? DE[tmWday] : EN[tmWday];
}

String fmtReset(time_t t) {
  time_t now = time(nullptr);
  if (t == 0) return "";
  if (now < 1700000000) return L("Reset: no time yet", "Reset: Uhrzeit fehlt");
  struct tm lt;
  localtime_r(&t, &lt);
  char b[48];
  long left = (long)(t - now);
  if (left < 20 * 3600)
    snprintf(b, sizeof b, "Reset %02d:%02d  (in %s)", lt.tm_hour, lt.tm_min, fmtDuration(left).c_str());
  else
    snprintf(b, sizeof b, "Reset %s %02d:%02d  (in %s)", weekdayShort(lt.tm_wday), lt.tm_hour, lt.tm_min,
             fmtDuration(left).c_str());
  return b;
}

String windowLabel(const Window &w) {
  if (w.key == "five_hour") return L("5 hours", "5 Stunden");
  if (w.key == "seven_day") return L("Week", "Woche");
  if (w.key == "seven_day_opus") return L("Week Opus", "Woche Opus");
  if (w.key == "seven_day_sonnet") return L("Week Sonnet", "Woche Sonnet");
  return w.label.length() ? w.label : w.key;
}

String dayLetter(const Account &a, int i) {
  static const char *EN = "MTWTFSS", *DE = "MDMDFSS";
  if (a.dayWd[i] >= 0 && a.dayWd[i] < 7) return String((cfg.de() ? DE : EN)[a.dayWd[i]]);
  return a.dayLabel[i];
}

// ---------- Drawing ----------
// Everything goes through a full-screen sprite if there was enough RAM, otherwise straight to the panel
TFT_eSPI &gfx() { return haveCanvas ? (TFT_eSPI &)canvas : tft; }
void beginFrame() { gfx().fillScreen(C_BG); }
void endFrame() {
  if (haveCanvas) canvas.pushSprite(0, 0);
}

// QuotaTV mark: small TV with bars. phase >= 0 animates the bars (lock screen).
void drawTvLogo(int cx, int cy, int w, uint16_t col, uint16_t bg, float phase = -1) {
  auto &g = gfx();
  int h = w * 54 / 76, r = w * 10 / 76, t = max(2, w / 14);
  int x = cx - w / 2, y = cy - h / 2 - w / 20;
  g.fillSmoothRoundRect(x, y, w, h, r, col, bg);
  g.fillSmoothRoundRect(x + t, y + t, w - 2 * t, h - 2 * t, max(1, r - t), bg, col);
  int standY = y + h + t + w / 20;
  g.drawWideLine(cx - w / 5, standY, cx + w / 5, standY, t, col, bg);
  static const float BASE[4] = {0.30f, 0.62f, 0.95f, 0.45f};
  int innerH = h - 2 * t, baseY = y + h - t - innerH / 6;
  for (int i = 0; i < 4; i++) {
    float f = BASE[i];
    if (phase >= 0) f = 0.25f + 0.7f * (0.5f + 0.5f * sinf(phase + i * 1.3f));
    int bh = max(t, (int)(innerH * 0.55f * f));
    int bx = cx - w * 22 / 76 + i * w * 15 / 76;
    g.drawWideLine(bx, baseY, bx, baseY - bh, t, col, bg);
  }
}

// Drawn Claude spark (optional logo): 12 tapered rays of varying length
void drawClaudeLogo(int cx, int cy, float r, float rotDeg = 0, uint16_t col = C_ACCENT, uint16_t bg = C_BG) {
  auto &g = gfx();
  static const float LEN[12] = {1.0f, 0.74f, 0.92f, 0.68f, 0.98f, 0.82f, 0.7f, 0.95f, 0.78f, 1.0f, 0.7f, 0.86f};
  for (int i = 0; i < 12; i++) {
    float ang = (i * 30.0f + 8.0f + rotDeg) * DEG_TO_RAD;
    float l = r * LEN[i];
    g.drawWedgeLine(cx, cy, cx + cosf(ang) * l, cy + sinf(ang) * l, r * 0.16f, r * 0.08f, col, bg);
  }
  g.fillSmoothCircle(cx, cy, r * 0.22f, col, bg);
}

bool claudeLogo() { return cfg.logo == "claude"; }

void drawHeader() {
  auto &g = gfx();
  if (claudeLogo()) drawClaudeLogo(16, 17, 12);
  else drawTvLogo(17, 18, 24, C_ACCENT, C_BG);
  g.setTextColor(C_TEXT, C_BG);
  g.setTextDatum(ML_DATUM);
  g.drawString(claudeLogo() ? "Claude" : "QuotaTV", 34, 17, 2);
  if (accountCount == 0 || pageCount == 0) return;
  const Account &a = accounts[current];
  g.setTextDatum(MR_DATUM);
  g.setTextColor(accentOf(a), C_BG);
  g.drawString(cfg.displayName(a.name), 234, 16, 4);
  g.setTextColor(C_DIM, C_BG);
  g.drawString(sessionsPage ? String("Sessions") : a.plan, 234, 36, 1);
  if (pageCount > 1) {  // page dots
    int x0 = 120 - (pageCount - 1) * 6;
    for (int i = 0; i < pageCount; i++)
      g.fillSmoothCircle(x0 + i * 12, 40, 3, i == page ? accentOf(a) : C_TRACK, C_BG);
  }
}

void drawMessage(const String &l1, const String &l2, const String &l3 = "") {
  beginFrame();
  drawHeader();
  auto &g = gfx();
  g.setTextDatum(MC_DATUM);
  g.setTextColor(C_TEXT, C_BG);
  g.drawString(l1, 120, 100, 4);
  g.setTextColor(C_DIM, C_BG);
  g.drawString(l2, 120, 140, 2);
  if (l3.length()) g.drawString(l3, 120, 162, 2);
  endFrame();
}

// 7 bars, today in orange with its value on top
void drawWeekChart(const Account &a) {
  auto &g = gfx();
  const int base = 210, maxH = 34, bw = 22, gap = 10, x0 = 13;
  float mx = 1;
  for (int i = 0; i < a.dayCount; i++) mx = max(mx, a.dayPct[i]);
  for (int i = 0; i < a.dayCount; i++) {
    int x = x0 + i * (bw + gap);
    bool today = i == a.dayCount - 1;
    int h = (int)roundf(maxH * a.dayPct[i] / mx);
    if (h < 2) g.drawFastHLine(x, base - 1, bw, C_TRACK);  // empty day: just a line
    else g.fillRect(x, base - h, bw, h, today ? accentOf(a) : C_DIM);
    g.setTextDatum(TC_DATUM);
    g.setTextColor(today ? C_TEXT : C_DIM, C_BG);
    g.drawString(dayLetter(a, i), x + bw / 2, base + 3, 1);
    if (today && a.dayPct[i] >= 0.5f) {
      char b[8];
      snprintf(b, sizeof b, "%d%%", (int)roundf(a.dayPct[i]));
      g.setTextDatum(BC_DATUM);
      g.drawString(b, x + bw / 2, base - h - 2, 1);
    }
  }
}

void drawUsage() {
  beginFrame();
  drawHeader();
  auto &g = gfx();
  const Account &a = accounts[current];
  bool chart = a.dayCount > 0 && cfg.weekChart;
  int n = chart ? min(a.windowCount, 2) : a.windowCount;
  int top = 46, bottom = chart ? 164 : 216;
  int rowH = (bottom - top) / (n > 0 ? n : 1);
  bool compact = n >= 3 || chart;
  for (int i = 0; i < n; i++) {
    const Window &w = a.windows[i];
    int y = top + i * rowH;
    g.setTextDatum(BL_DATUM);
    g.setTextColor(C_DIM, C_BG);
    g.drawString(windowLabel(w), 10, y + (compact ? 22 : 28), 2);
    g.setTextDatum(BR_DATUM);
    g.setTextColor(barColor(w.pct), C_BG);
    char pb[8];
    snprintf(pb, sizeof pb, "%d%%", (int)roundf(w.pct));
    g.drawString(pb, 230, y + (compact ? 24 : 32), 4);
    int by = y + (compact ? 28 : 36), bh = compact ? 8 : 12;
    g.fillSmoothRoundRect(10, by, 220, bh, bh / 2, C_TRACK, C_BG);
    int fill = (int)(220 * constrain(w.pct, 0.0f, 100.0f) / 100.0f);
    if (fill > bh) g.fillSmoothRoundRect(10, by, fill, bh, bh / 2, barColor(w.pct), C_TRACK);
    g.setTextDatum(TL_DATUM);
    g.setTextColor(C_DIM, C_BG);
    g.drawString(fmtReset(w.resets), 10, by + bh + 4, 2);
  }
  if (chart) drawWeekChart(a);
  // Footer: data age or error
  g.setTextDatum(BC_DATUM);
  uint32_t age = (millis() - a.lastUpdateMs) / 1000;
  String foot;
  if (a.error.length()) {
    g.setTextColor(C_BAD, C_BG);
    foot = a.error;
  } else if (!a.haveValues) {
    g.setTextColor(C_DIM, C_BG);
    foot = L("no values yet", "noch keine Werte");
  } else if (age > 900) {
    g.setTextColor(C_WARN, C_BG);
    foot = String(L("data is stale (", "Daten veraltet (")) + fmtDuration(age) + ")";
  } else {
    g.setTextColor(C_DIM, C_BG);
    foot = age < 60 ? String(L("just updated", "gerade aktualisiert"))
                    : cfg.de() ? "vor " + fmtDuration(age) : fmtDuration(age) + " ago";
  }
  g.drawString(foot, 120, 238, 2);
  endFrame();
}

uint16_t sessColor(char st, uint16_t accent) { return st == 'b' ? accent : st == 'w' ? C_WARN : C_DIM; }

void drawSessions() {
  beginFrame();
  drawHeader();
  auto &g = gfx();
  const Account &a = accounts[current];
  if (!a.haveSessions) {
    g.setTextDatum(MC_DATUM);
    g.setTextColor(C_DIM, C_BG);
    g.drawString(L("no data yet", "noch keine Daten"), 120, 130, 2);
    endFrame();
    return;
  }
  char b[24];
  g.setTextDatum(ML_DATUM);
  snprintf(b, sizeof b, "%d %s", a.nBusy, L("working", "arbeitet"));
  g.setTextColor(accentOf(a), C_BG);
  g.drawString(b, 10, 60, 2);
  snprintf(b, sizeof b, "%d %s", a.nWait, L("waiting", "wartet"));
  g.setTextColor(C_WARN, C_BG);
  g.drawString(b, 92, 60, 2);
  snprintf(b, sizeof b, "%d %s", a.nIdle, L("idle", "bereit"));
  g.setTextColor(C_DIM, C_BG);
  g.drawString(b, 166, 60, 2);
  g.drawFastHLine(10, 74, 220, C_TRACK);
  if (a.sessCount == 0) {
    if (claudeLogo()) drawClaudeLogo(120, 135, 16, 0, C_TRACK);
    else drawTvLogo(120, 135, 36, C_TRACK, C_BG);
    g.setTextDatum(MC_DATUM);
    g.setTextColor(C_DIM, C_BG);
    g.drawString(L("No sessions", "Keine Sessions"), 120, 178, 4);
  }
  uint32_t extra = (millis() - a.sessAtMs) / 1000;
  for (int i = 0; i < a.sessCount; i++) {
    const Account::Sess &s = a.sess[i];
    int y = 92 + i * 30;
    g.fillSmoothCircle(15, y, 5, sessColor(s.st, accentOf(a)), C_BG);
    String n = s.name;  // shorten so it fits next to the age
    while (n.length() > 3 && g.textWidth(n, 2) > 160) n.remove(n.length() - 1);
    if (n != s.name) n += "...";
    g.setTextDatum(ML_DATUM);
    g.setTextColor(s.st == 'i' ? C_DIM : C_TEXT, C_BG);
    g.drawString(n, 28, y, 2);
    uint32_t secs = s.since + extra;
    String age = s.st == 'b' && secs < 60 ? String(L("now", "jetzt")) : fmtDuration(secs);
    g.setTextDatum(MR_DATUM);
    g.setTextColor(C_DIM, C_BG);
    g.drawString(age, 232, y, 2);
    if (i < a.sessCount - 1) g.drawFastHLine(28, y + 15, 204, 0x18E3);
  }
  endFrame();
}

// Lock screen: animated logo + big clock, dimmed
void drawWallpaper(float phase) {
  static const char *WD_EN[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
  static const char *WD_DE[] = {"Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag"};
  static const char *MO_EN[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  static const char *MO_DE[] = {"Jan", "Feb", "Maerz", "Apr", "Mai", "Juni", "Juli", "Aug", "Sep", "Okt", "Nov", "Dez"};
  auto &g = gfx();
  g.fillScreen(TFT_BLACK);
  if (claudeLogo()) drawClaudeLogo(120, 84, 56, phase * 57.3f / 3, C_LOCK, TFT_BLACK);
  else drawTvLogo(120, 86, 112, C_LOCK, TFT_BLACK, phase);
  time_t now = time(nullptr);
  struct tm lt;
  localtime_r(&now, &lt);
  char b[40];
  if (now > 1700000000) strftime(b, sizeof b, "%H:%M", &lt);
  else strcpy(b, "--:--");
  g.setTextDatum(MC_DATUM);
  g.setTextColor(0xC618, TFT_BLACK);
  g.drawString(b, 120, 178, 6);
  b[0] = 0;
  if (now > 1700000000) {
    if (cfg.de()) snprintf(b, sizeof b, "%s, %d. %s", WD_DE[lt.tm_wday], lt.tm_mday, MO_DE[lt.tm_mon]);
    else snprintf(b, sizeof b, "%s, %s %d", WD_EN[lt.tm_wday], MO_EN[lt.tm_mon], lt.tm_mday);
  }
  g.setTextColor(0x6B4D, TFT_BLACK);
  g.drawString(b, 120, 212, 2);
  // PIN entry: one dot per entered digit, the digit in progress shows its tap count
  int len = cfg.pin.length();
  if (millis() < pinWrongUntilMs) {
    g.setTextColor(C_BAD, TFT_BLACK);
    g.drawString(L("wrong PIN", "falscher PIN"), 120, 232, 1);
  } else if (pinEntered.length() || pinTaps) {
    int x0 = 120 - (len - 1) * 8;
    for (int i = 0; i < len; i++) {
      int x = x0 + i * 16;
      if (i < (int)pinEntered.length()) g.fillSmoothCircle(x, 232, 4, C_LOCK, TFT_BLACK);
      else if (i == (int)pinEntered.length() && pinTaps) {
        g.setTextColor(C_LOCK, TFT_BLACK);
        g.drawString(String(pinTaps), x, 232, 1);
      } else g.drawCircle(x, 232, 4, 0x4208);
    }
  }
  endFrame();
}

void pinTap() {
  pinTaps++;
  pinLastTapMs = millis();
}

// Called from loop(): commit a digit after a pause, check the PIN
void pinTick() {
  uint32_t now = millis();
  if (pinTaps && now - pinLastTapMs > 1200) {
    pinEntered += (char)('0' + min(pinTaps, 9));
    pinTaps = 0;
    if (pinEntered.length() >= cfg.pin.length()) {
      if (pinEntered == cfg.pin) wakeUntilMs = now + cfg.unlockSec * 1000UL;
      else pinWrongUntilMs = now + 1500;
      pinEntered = "";
    }
  }
  if (pinEntered.length() && now - pinLastTapMs > 8000) pinEntered = "";  // abandoned
}

bool wallpaperWanted() {
  uint32_t now = millis();
  if (now < previewUntilMs) return true;
  if (!cfg.wallpaper || now < wakeUntilMs) return false;
  uint32_t away = cfg.awaySec * 1000UL;
  return lastSeenMs == 0 ? now > away : now - lastSeenMs > away;  // several pushes missed
}

void redraw() {
  if (wallpaperOn) return;  // the lock screen draws itself in loop()
  applyPage();
  if (WiFi.status() != WL_CONNECTED) {
    drawMessage(L("No Wi-Fi", "Kein WLAN"), L("reconnecting ...", "verbinde neu ..."));
  } else if (accountCount == 0) {
    drawMessage(L("Waiting for data", "Warte auf Daten"), WiFi.localIP().toString(),
                String("http://") + WiFi.localIP().toString() + "/settings");
  } else if (pageCount == 0) {
    drawMessage(L("No page enabled", "Keine Seite aktiv"), L("choose pages in", "Seiten auswaehlen in"),
                L("the settings", "den Einstellungen"));
  } else if (sessionsPage) {
    drawSessions();
  } else {
    drawUsage();
  }
}

// ---------- HTTP API ----------
bool tokenOk() {
  if (cfg.token.isEmpty() || server.header("X-Token") == cfg.token) return true;
  server.send(401, "application/json", "{\"ok\":false,\"error\":\"token\"}");
  return false;
}

void handleUsage() {
  if (!tokenOk()) return;
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain"))) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"bad json\"}");
    return;
  }
  Account *a = findAccount(doc["account"] | "Claude", true);
  if (!a) {
    server.send(507, "application/json", "{\"ok\":false,\"error\":\"too many accounts\"}");
    return;
  }
  if (doc["provider"].is<const char *>()) a->provider = doc["provider"].as<String>();
  a->error = asciiFold(doc["error"] | "");
  int n = 0;
  for (JsonObject o : doc["windows"].as<JsonArray>()) {
    if (n >= MAX_WIN) break;
    a->windows[n].key = o["key"] | "";
    a->windows[n].label = asciiFold(o["label"] | "");
    a->windows[n].pct = o["pct"] | 0.0f;
    a->windows[n].resets = (time_t)(o["resets"] | 0LL);
    n++;
  }
  if (doc["days"].is<JsonArray>()) {
    int d = 0;
    for (JsonObject o : doc["days"].as<JsonArray>()) {
      if (d >= Account::DAYS) break;
      a->dayWd[d] = o["wd"] | -1;
      a->dayLabel[d] = o["d"] | "";
      a->dayPct[d] = o["v"] | 0.0f;
      d++;
    }
    a->dayCount = d;
  }
  if (doc["sessions"].is<JsonArray>()) {
    int k = 0;
    a->nBusy = a->nWait = a->nIdle = 0;
    for (JsonObject o : doc["sessions"].as<JsonArray>()) {
      String st = o["s"] | "i";
      char c = st.length() ? st[0] : 'i';
      if (c == 'b') a->nBusy++;
      else if (c == 'w') a->nWait++;
      else a->nIdle++;
      if (k < Account::MAX_SESS) {  // the companion already sends them sorted (working, waiting, idle)
        a->sess[k].name = asciiFold(o["n"] | "?");
        a->sess[k].st = c;
        a->sess[k].since = o["t"] | 0;
        k++;
      }
    }
    a->sessCount = k;
    a->haveSessions = true;
    a->sessAtMs = millis();
  }
  lastSeenMs = millis();  // any push means the computer is here -> unlock
  pinEntered = "";
  pinTaps = 0;
  if (n > 0) {  // on errors the last values stay, only the footer shows the error
    a->plan = doc["plan"] | "";
    a->windowCount = n;
    a->lastUpdateMs = millis();
    a->haveValues = true;
  }
  server.send(200, "application/json", "{\"ok\":true}");
  redraw();
}

void handleRoot() {
  if (!tokenOk()) return;
  JsonDocument doc;
  doc["version"] = FW_VERSION;
  doc["device"] = HOSTNAME;
  doc["ip"] = WiFi.localIP().toString();
  doc["current"] = accountCount ? accounts[current].name : "";
  for (int i = 0; i < accountCount; i++) {
    const Account &a = accounts[i];
    JsonObject o = doc["accounts"].add<JsonObject>();
    o["account"] = a.name;
    o["provider"] = a.provider.length() ? a.provider : "claude";
    o["plan"] = a.plan;
    o["error"] = a.error;
    o["ageSec"] = a.haveValues ? (long)((millis() - a.lastUpdateMs) / 1000) : -1L;
    for (int k = 0; k < a.windowCount; k++) {
      o["windows"][k]["key"] = a.windows[k].key;
      o["windows"][k]["pct"] = a.windows[k].pct;
      o["windows"][k]["resets"] = (long long)a.windows[k].resets;
    }
  }
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

// GET /api/screenshot[?page=N]: current screen as 24-bit BMP (for docs). Optionally switch page first.
void handleScreenshot() {
  if (!tokenOk()) return;
  if (!haveCanvas) {
    server.send(503, "application/json", "{\"ok\":false,\"error\":\"no framebuffer\"}");
    return;
  }
  if (server.hasArg("page") && !wallpaperOn) {
    page = server.arg("page").toInt();
    redraw();
  }
  const int W = 240, H = 240, rowBytes = W * 3, size = 54 + rowBytes * H;
  uint8_t hdr[54] = {'B', 'M'};
  auto le32 = [&](int off, uint32_t v) { for (int i = 0; i < 4; i++) hdr[off + i] = (v >> (8 * i)) & 0xFF; };
  le32(2, size);
  le32(10, 54);
  le32(14, 40);
  le32(18, W);
  le32(22, H);
  hdr[26] = 1;   // planes
  hdr[28] = 24;  // bits per pixel
  le32(34, rowBytes * H);
  server.setContentLength(size);
  server.send(200, "image/bmp", "");
  server.sendContent((const char *)hdr, 54);
  uint8_t row[rowBytes];
  for (int y = H - 1; y >= 0; y--) {  // BMP rows go bottom-up
    for (int x = 0; x < W; x++) {
      uint16_t c = canvas.readPixel(x, y);
      row[x * 3 + 0] = (c & 0x1F) << 3;           // B
      row[x * 3 + 1] = ((c >> 5) & 0x3F) << 2;    // G
      row[x * 3 + 2] = ((c >> 11) & 0x1F) << 3;   // R
    }
    server.sendContent((const char *)row, rowBytes);
  }
}

// ---------- Touch key: tap = next page, hold > 0.8 s = brightness ----------
void handleTouch() {
  // Threshold as in the original firmware: touchAttachInterrupt(32, isr, 90); idle reads ~100-105
  static const uint16_t TOUCH_ON = 90, TOUCH_OFF = 95;
  static bool pressed = false, longDone = false;
  static uint32_t pressStart = 0;
  uint16_t v = (touchRead(PIN_TOUCH) + touchRead(PIN_TOUCH) + touchRead(PIN_TOUCH)) / 3;
  bool down = pressed ? v < TOUCH_OFF : v < TOUCH_ON;  // hysteresis
  uint32_t now = millis();
  if (down && !pressed) {
    pressed = true;
    longDone = false;
    pressStart = now;
  } else if (down && pressed && !longDone && !wallpaperOn && now - pressStart > 800) {
    longDone = true;
    brightIdx = (brightIdx + 1) % sizeof(BRIGHT_STEPS);
    setBacklight(dayLevel());
  } else if (!down && pressed) {
    pressed = false;
    if (longDone || now - pressStart <= 40) return;
    if (wallpaperOn) {  // locked: taps are PIN input
      pinTap();
      return;
    }
    if (pageCount > 0) {
      page = (page + 1) % pageCount;
      redraw();
    }
  }
}

// ---------- Settings page ----------
bool adminOk() {
  if (cfg.adminPw.isEmpty()) return true;  // first-time setup
  if (server.authenticate("admin", cfg.adminPw.c_str())) return true;
  server.requestAuthentication(BASIC_AUTH, "QuotaTV");
  return false;
}

void sendPage(const String &body) {
  String out = FPSTR(PAGE_HEAD);
  out += body;
  out += FPSTR(PAGE_FOOT);
  server.send(200, "text/html; charset=utf-8", out);
}

String field(const String &name, const String &label, const String &hint, const String &val, const char *type = "text") {
  return "<label><div>" + label + (hint.length() ? "<small>" + hint + "</small>" : String("")) +
         "</div><input type='" + type + "' name='" + name + "' value='" + htmlEscape(val) + "'></label>";
}

String checkbox(const String &name, const String &label, const String &hint, bool on) {
  return "<label><div>" + label + (hint.length() ? "<small>" + hint + "</small>" : String("")) +
         "</div><input type='checkbox' name='" + name + "' value='1'" + (on ? " checked" : "") + "></label>";
}

String select(const String &name, const String &label, const String &val, const char *const opts[][2], int n) {
  String s = "<label><div>" + label + "</div><select name='" + name + "'>";
  for (int i = 0; i < n; i++)
    s += String("<option value='") + opts[i][0] + "'" + (val == opts[i][0] ? " selected" : "") + ">" + opts[i][1] + "</option>";
  return s + "</select></label>";
}

void handleSettingsGet() {
  if (cfg.adminPw.isEmpty()) {
    sendPage(String("<p class='info'>") +
             L("First-time setup: choose an admin password. It protects this page (user <b>admin</b>) and is also the password for updates over Wi-Fi.",
               "Ersteinrichtung: Lege ein Admin-Passwort fest. Es schützt diese Seite (Benutzer <b>admin</b>) und ist zugleich das Passwort für Updates übers WLAN.") +
             "</p><form method='post' action='/settings/setup'><div class='card'>" +
             "<label><div>" + L("Password", "Passwort") + "<small>" + L("at least 8 characters", "mind. 8 Zeichen") +
             "</small></div><input type='password' name='pw' minlength='8' required></label>" + "<label><div>" +
             L("Repeat", "Wiederholen") + "</div><input type='password' name='pw2' minlength='8' required></label>" +
             "</div><button>" + L("Save", "Speichern") + "</button></form>");
    return;
  }
  if (!adminOk()) return;
  String msg = server.hasArg("saved") ? String("<p class='ok'>") + L("Saved.", "Gespeichert.") + "</p>"
               : server.hasArg("err") ? "<p class='err'>" + htmlEscape(server.arg("err")) + "</p>"
                                      : String("");
  String b = "<p class='info'>Firmware " FW_VERSION " &middot; " + WiFi.localIP().toString() + " &middot; " +
             htmlEscape(WiFi.SSID()) + " (" + String(WiFi.RSSI()) + " dBm) &middot; " + L("up ", "läuft seit ") +
             fmtDuration(millis() / 1000) + "</p>" + msg + "<form method='post' action='/settings'>";

  static const char *const LANGS[][2] = {{"en", "English"}, {"de", "Deutsch"}};
  static const char *const LOGOS_EN[][2] = {{"tv", "QuotaTV"}, {"claude", "Claude spark"}};
  static const char *const LOGOS_DE[][2] = {{"tv", "QuotaTV"}, {"claude", "Claude-Stern"}};
  b += String("<h2>") + L("General", "Allgemein") + "</h2><div class='card'>";
  b += select("lang", "Language / Sprache", cfg.lang, LANGS, 2);
  b += select("logo", L("Logo", "Logo"), cfg.logo, cfg.de() ? LOGOS_DE : LOGOS_EN, 2);
  b += "</div>";

  b += String("<h2>") + L("Accounts &amp; pages", "Accounts &amp; Seiten") + "</h2>";
  String keys[MAX_ACC + MAX_ACC_CFG];  // accounts seen since boot + saved ones
  int nk = 0;
  for (int i = 0; i < accountCount; i++) keys[nk++] = accounts[i].name;
  for (int i = 0; i < cfg.accCount; i++) {
    bool dup = false;
    for (int k = 0; k < nk; k++) dup |= keys[k] == cfg.acc[i].key;
    if (!dup) keys[nk++] = cfg.acc[i].key;
  }
  if (nk == 0)
    b += String("<p class='info'>") +
         L("No accounts yet – they appear here once the companion sends data.", "Noch keine Accounts – sie erscheinen hier, sobald das Begleitskript Daten schickt.") + "</p>";
  for (int k = 0; k < nk; k++) {
    String i(k);
    uint8_t pg = cfg.pagesFor(keys[k]);
    b += "<div class='card' style='margin-bottom:10px'><input type='hidden' name='acc" + i + "_key' value='" + htmlEscape(keys[k]) + "'>";
    b += field("acc" + i + "_name", L("Display name", "Anzeigename"),
               String(L("max. 10 characters &middot; key from config.json: ", "max. 10 Zeichen &middot; Kennung aus config.json: ")) + htmlEscape(keys[k]),
               cfg.displayName(keys[k]));
    b += checkbox("acc" + i + "_u", L("Page “Usage”", "Seite „Nutzung“"), "", pg & PAGE_USAGE);
    b += checkbox("acc" + i + "_s", L("Page “Sessions”", "Seite „Sessions“"), "", pg & PAGE_SESSIONS) + "</div>";
  }

  b += String("<h2>") + L("Display", "Anzeige") + "</h2><div class='card'>";
  b += checkbox("weekChart", L("Week overview", "Wochenübersicht"), L("daily bars on the usage page", "Tagesbalken auf der Nutzungsseite"), cfg.weekChart);
  b += field("brightDay", L("Brightness (%)", "Helligkeit (%)"), "", String(cfg.brightDay), "number");
  b += field("brightNight", L("Lock screen brightness (%)", "Helligkeit Sperrbildschirm (%)"), "", String(cfg.brightNight), "number");
  b += field("tz", L("Time zone", "Zeitzone"), L("POSIX TZ, e.g. CET-1CEST,M3.5.0,M10.5.0/3", "POSIX-TZ, z.&nbsp;B. CET-1CEST,M3.5.0,M10.5.0/3"), cfg.tz);
  b += "</div>";

  b += String("<h2>") + L("Lock screen", "Sperre") + "</h2><div class='card'>";
  b += checkbox("wallpaper", L("Lock when away", "Sperren bei Abwesenheit"), L("logo + clock when your computer stops sending", "Logo + Uhr, wenn der Rechner nichts mehr schickt"), cfg.wallpaper);
  b += field("awaySec", L("Away after (s)", "Abwesend nach (s)"), L("without a push; the companion pushes every 20 s", "ohne Push; das Begleitskript pusht alle 20 s"), String(cfg.awaySec), "number");
  b += field("pin", L("Tap PIN", "Tipp-PIN"), L("3–6 digits 1–9, tap each digit that many times", "3–6 Ziffern 1–9, je Ziffer so oft tippen"), cfg.pin);
  b += field("unlockSec", L("Unlocked for (s)", "Entsperrt für (s)"), L("after the correct PIN", "nach richtigem PIN"), String(cfg.unlockSec), "number");
  b += "</div>";

  b += String("<h2>") + L("Security", "Sicherheit") + "</h2><div class='card'>";
  b += field("token", L("API token", "API-Token"), L("optional; must then also be in config.json", "optional; muss dann auch in config.json stehen"), cfg.token);
  b += field("newPw", L("New admin password", "Neues Admin-Passwort"), L("leave empty to keep; device restarts", "leer = unverändert; Gerät startet neu"), "", "password");
  b += String("</div><button>") + L("Save", "Speichern") + "</button></form>";

  b += String("<h2>") + L("Device", "Gerät") + "</h2><form method='post' action='/settings/action' style='display:inline'>" +
       "<button class='sec' name='do' value='restart'>" + L("Restart", "Neu starten") + "</button>" +
       "<button class='sec' name='do' value='wifi' onclick=\"return confirm('" +
       L("Forget Wi-Fi? The setup network starts afterwards.", "WLAN-Daten löschen? Danach startet das Einrichtungs-WLAN.") + "')\">" +
       L("Reset Wi-Fi", "WLAN zurücksetzen") + "</button></form>";
  sendPage(b);
}

void redirect(const String &to) {
  server.sendHeader("Location", to);
  server.send(303);
}

void handleSettingsSetup() {
  if (cfg.adminPw.length()) return redirect("/settings");
  String pw = server.arg("pw");
  if (pw.length() < 8 || pw != server.arg("pw2"))
    return redirect(String("/settings?err=") + L("Passwords+differ+or+too+short", "Passwörter+ungleich+oder+zu+kurz"));
  cfg.adminPw = pw;
  cfg.save();
  restartAtMs = millis() + 2000;
  sendPage(String("<p class='ok'>") + L("Password saved. The device restarts – ", "Passwort gespeichert. Das Gerät startet neu – ") +
           "<a href='/settings' style='color:#d97757'>" + L("reload in a few seconds", "in ein paar Sekunden neu laden") + "</a>.</p>");
}

void handleSettingsPost() {
  if (!adminOk()) return;
  String pin = server.arg("pin");
  if (!validPin(pin)) return redirect(String("/settings?err=") + L("PIN:+3-6+digits+from+1+to+9", "PIN:+3-6+Ziffern+von+1+bis+9"));
  cfg.lang = server.arg("lang") == "de" ? "de" : "en";
  cfg.logo = server.arg("logo") == "claude" ? "claude" : "tv";
  cfg.pin = pin;
  cfg.wallpaper = server.hasArg("wallpaper");
  cfg.awaySec = constrain(server.arg("awaySec").toInt(), 30, 3600);
  cfg.unlockSec = constrain(server.arg("unlockSec").toInt(), 10, 3600);
  cfg.brightDay = constrain(server.arg("brightDay").toInt(), 5, 100);
  cfg.brightNight = constrain(server.arg("brightNight").toInt(), 1, 100);
  String tz = server.arg("tz");
  tz.trim();
  if (tz.length()) cfg.tz = tz;
  cfg.weekChart = server.hasArg("weekChart");
  for (int k = 0; server.hasArg("acc" + String(k) + "_key"); k++) {
    String i(k);
    AccountCfg *c = cfg.accFor(server.arg("acc" + i + "_key"), true);
    if (!c) break;
    String nm = server.arg("acc" + i + "_name");
    nm.trim();
    nm = asciiFold(nm).substring(0, 10);  // the top right corner fits about 10 characters
    c->name = nm == c->key ? String("") : nm;
    c->pages = (server.hasArg("acc" + i + "_u") ? PAGE_USAGE : 0) | (server.hasArg("acc" + i + "_s") ? PAGE_SESSIONS : 0);
  }
  cfg.token = server.arg("token");
  cfg.token.trim();
  String np = server.arg("newPw");
  if (np.length()) {
    if (np.length() < 8) return redirect(String("/settings?err=") + L("Password+too+short", "Passwort+zu+kurz"));
    cfg.adminPw = np;
    restartAtMs = millis() + 2000;
  }
  cfg.save();
  configTzTime(cfg.tz.c_str(), "pool.ntp.org", "time.cloudflare.com");
  if (!wallpaperOn) setBacklight(dayLevel());
  redraw();
  redirect("/settings?saved=1");
}

void handleSettingsAction() {
  if (!adminOk()) return;
  String what = server.arg("do");
  sendPage(String("<p>") + L("Restarting ...", "Gerät startet neu ...") + "</p>");
  delay(500);
  if (what == "wifi") WiFi.disconnect(true, true);  // erase saved Wi-Fi credentials
  ESP.restart();
}

// ---------- Setup & loop ----------
void setup() {
  Serial.begin(115200);
  cfg.load();
  pinMode(21, OUTPUT);  // as in the original firmware
  digitalWrite(21, LOW);
  tft.init();  // turns the backlight on via TFT_BL
  tft.setRotation(0);
  tft.fillScreen(C_BG);
  // Brightness PWM only after the panel init (same order as the original)
  ledcSetup(0, 5000, 8);
  ledcAttachPin(PIN_BACKLIGHT, 0);
  setBacklight(dayLevel());

  canvas.setColorDepth(8);
  haveCanvas = canvas.createSprite(240, 240) != nullptr;
  Serial.printf("Sprite: %s, free heap: %u\n", haveCanvas ? "yes" : "no", ESP.getFreeHeap());

  drawMessage("QuotaTV", L("starting ...", "starte ..."));

  WiFi.onEvent([](WiFiEvent_t e, WiFiEventInfo_t info) {
    Serial.printf("Wi-Fi disconnected, reason %d\n", info.wifi_sta_disconnected.reason);
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  WiFi.setHostname(HOSTNAME);
  WiFiManager wm;
  // Hold the touch key for 3 s while plugging in -> forget Wi-Fi
  bool held = true;
  for (int i = 0; i < 30 && held; i++) {
    held = touchRead(PIN_TOUCH) < 90;
    delay(100);
  }
  if (held) {
    drawMessage(L("Wi-Fi reset", "WLAN-Reset"), L("credentials erased", "Zugangsdaten geloescht"));
    wm.resetSettings();
    delay(1500);
  }
  WiFi.mode(WIFI_STA);  // needed before the check, otherwise esp_wifi_get_config reads nothing
  if (wm.getWiFiIsSaved()) {
    // Saved network: keep retrying, never fall back to the portal (portal only via touch reset)
    String ssid = wm.getWiFiSSID(true);
    String pass = wm.getWiFiPass(true);
    // With several access points, pick the strongest instead of the first one found
    WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
    WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
    WiFi.setSleep(false);
    WiFi.setAutoReconnect(true);
    for (int attempt = 1; WiFi.status() != WL_CONNECTED; attempt++) {
      drawMessage(L("Connecting Wi-Fi", "Verbinde WLAN"), ssid, String(L("attempt ", "Versuch ")) + attempt);
      WiFi.begin(ssid.c_str(), pass.c_str());
      for (int i = 0; i < 150 && WiFi.status() != WL_CONNECTED; i++) delay(100);
      if (WiFi.status() == WL_CONNECTED) break;
      WiFi.disconnect(false, false);
      delay(min(attempt, 10) * 1000);
      if (attempt >= 30) ESP.restart();  // start fresh after ~10 min
    }
  } else {
    wm.setConfigPortalTimeout(0);
    wm.setAPCallback([](WiFiManager *) {
      drawMessage(L("Wi-Fi setup", "WLAN einrichten"), String(L("Join: ", "Verbinde mit: ")) + AP_NAME,
                  L("then open 192.168.4.1", "dann 192.168.4.1 oeffnen"));
    });
    if (!wm.autoConnect(AP_NAME)) ESP.restart();
  }

  Serial.printf("Wi-Fi connected: AP %s, channel %d, %d dBm\n", WiFi.BSSIDstr().c_str(), WiFi.channel(), WiFi.RSSI());
  MDNS.begin(HOSTNAME);
  MDNS.addService("http", "tcp", 80);
  configTzTime(cfg.tz.c_str(), "pool.ntp.org", "time.cloudflare.com");

  const char *hdrs[] = {"X-Token"};
  server.collectHeaders(hdrs, 1);
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/usage", HTTP_POST, handleUsage);
  server.on("/api/wallpaper", HTTP_GET, []() {  // lock screen preview
    if (!tokenOk()) return;
    previewUntilMs = millis() + 60000UL;
    wakeUntilMs = 0;
    server.send(200, "application/json", "{\"ok\":true,\"seconds\":60}");
  });
  server.on("/api/screenshot", HTTP_GET, handleScreenshot);
  server.on("/settings", HTTP_GET, handleSettingsGet);
  server.on("/settings", HTTP_POST, handleSettingsPost);
  server.on("/settings/setup", HTTP_POST, handleSettingsSetup);
  server.on("/settings/action", HTTP_POST, handleSettingsAction);
  server.begin();

  // Updates over Wi-Fi (pio run -e ota -t upload); only once an admin password is set
  ArduinoOTA.setHostname(HOSTNAME);
  ArduinoOTA.setPassword(cfg.adminPw.c_str());
  ArduinoOTA.setMdnsEnabled(false);  // mDNS is already running
  ArduinoOTA.onStart([]() { drawMessage("Update", L("installing ...", "wird installiert ...")); });
  if (cfg.adminPw.length()) ArduinoOTA.begin();
  Serial.printf("Ready: http://%s/\n", WiFi.localIP().toString().c_str());
  redraw();
}

void loop() {
  server.handleClient();
  if (restartAtMs && millis() > restartAtMs) ESP.restart();
  ArduinoOTA.handle();

  // Wi-Fi lost? Update the screen and reconnect periodically
  static uint32_t lostSince = 0, lastTry = 0;
  if (WiFi.status() != WL_CONNECTED) {
    if (!lostSince) {
      lostSince = millis();
      redraw();
    }
    if (millis() - lastTry > 15000) {
      lastTry = millis();
      WiFi.reconnect();
    }
  } else if (lostSince) {
    lostSince = 0;
    redraw();
  }

  static uint32_t lastDraw = 0;
  if (millis() - lastDraw > 30000) {  // keep "x min ago" and countdowns fresh
    lastDraw = millis();
    redraw();
  }

  handleTouch();

  bool want = wallpaperWanted();
  if (want != wallpaperOn) {
    wallpaperOn = want;
    setBacklight(want ? pctTo255(cfg.brightNight) : dayLevel());
    if (!want) redraw();
  }
  if (wallpaperOn) {
    pinTick();
    static uint32_t lastFrame = 0;
    static float phase = 0;
    if (millis() - lastFrame > 120) {  // ~8 fps, slow animation
      lastFrame = millis();
      phase += 0.06f;
      if (phase > 6283.0f) phase = 0;
      drawWallpaper(phase);
    }
  }
  delay(10);
}
