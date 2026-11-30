// QuotaTV settings: stored in NVS (survive firmware updates), editable at http://<ip>/settings
#pragma once
#include <Arduino.h>
#include <Preferences.h>

#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif

// Per account (key = "account" field the companion sends): display name and which pages are shown
static const int MAX_ACC_CFG = 6;
static const uint8_t PAGE_USAGE = 1, PAGE_SESSIONS = 2;
struct AccountCfg {
  String key;   // key sent by the companion, e.g. "Work"
  String name;  // name shown on the display (empty = key)
  uint8_t pages = PAGE_USAGE | PAGE_SESSIONS;
};

struct Settings {
  String lang = "en";        // "en" or "de"
  String logo = "tv";        // "tv" (QuotaTV mark) or "claude" (drawn Claude spark)
  String adminPw;            // empty = not set yet -> settings page asks for it; also the OTA password
  String pin = "213";        // tap code to unlock, digits 1-9
  bool wallpaper = true;     // lock screen when the computer is away
  uint16_t awaySec = 90;     // no push from the companion for this long -> lock screen
  uint16_t unlockSec = 120;  // unlocked for this long after a correct PIN
  uint8_t brightDay = 100;   // normal brightness in %
  uint8_t brightNight = 15;  // lock screen brightness in %
  String tz = "CET-1CEST,M3.5.0,M10.5.0/3";  // POSIX time zone
  String token;              // optional: pushes must send header X-Token
  bool weekChart = true;     // daily bars on the usage page
  AccountCfg acc[MAX_ACC_CFG];
  int accCount = 0;

  bool de() const { return lang == "de"; }

  AccountCfg *accFor(const String &key, bool create) {
    for (int i = 0; i < accCount; i++)
      if (acc[i].key == key) return &acc[i];
    if (!create || accCount >= MAX_ACC_CFG) return nullptr;
    acc[accCount].key = key;
    return &acc[accCount++];
  }
  String displayName(const String &key) {
    AccountCfg *c = accFor(key, false);
    return c && c->name.length() ? c->name : key;
  }
  uint8_t pagesFor(const String &key) {
    AccountCfg *c = accFor(key, false);
    return c ? c->pages : (PAGE_USAGE | PAGE_SESSIONS);
  }

  void load() {
    Preferences p;
    p.begin("meter", true);
    lang = p.getString("lang", lang);
    logo = p.getString("logo", logo);
    adminPw = p.getString("adminPw", adminPw);
    pin = p.getString("pin", pin);
    wallpaper = p.getBool("wallpaper", wallpaper);
    awaySec = p.getUShort("awaySec", awaySec);
    unlockSec = p.getUShort("unlockSec", unlockSec);
    brightDay = p.getUChar("brightDay", brightDay);
    brightNight = p.getUChar("brightNight", brightNight);
    tz = p.getString("tz", tz);
    token = p.getString("token", token);
    weekChart = p.getBool("weekChart", weekChart);
    accCount = constrain(p.getUChar("accCount", 0), 0, MAX_ACC_CFG);
    for (int i = 0; i < accCount; i++) {
      String n(i);
      acc[i].key = p.getString(("ak" + n).c_str(), "");
      acc[i].name = p.getString(("an" + n).c_str(), "");
      acc[i].pages = p.getUChar(("ap" + n).c_str(), PAGE_USAGE | PAGE_SESSIONS);
    }
    p.end();
  }

  void save() {
    Preferences p;
    p.begin("meter", false);
    p.putString("lang", lang);
    p.putString("logo", logo);
    p.putString("adminPw", adminPw);
    p.putString("pin", pin);
    p.putBool("wallpaper", wallpaper);
    p.putUShort("awaySec", awaySec);
    p.putUShort("unlockSec", unlockSec);
    p.putUChar("brightDay", brightDay);
    p.putUChar("brightNight", brightNight);
    p.putString("tz", tz);
    p.putString("token", token);
    p.putBool("weekChart", weekChart);
    p.putUChar("accCount", accCount);
    for (int i = 0; i < accCount; i++) {
      String n(i);
      p.putString(("ak" + n).c_str(), acc[i].key);
      p.putString(("an" + n).c_str(), acc[i].name);
      p.putUChar(("ap" + n).c_str(), acc[i].pages);
    }
    p.end();
  }
};

static bool validPin(const String &s) {
  if (s.length() < 3 || s.length() > 6) return false;
  for (char c : s)
    if (c < '1' || c > '9') return false;
  return true;
}

// Display fonts are ASCII only: transliterate umlauts, drop everything else
static String asciiFold(String s) {
  const char *from[] = {"ä", "ö", "ü", "Ä", "Ö", "Ü", "ß"};
  const char *to[] = {"ae", "oe", "ue", "Ae", "Oe", "Ue", "ss"};
  for (int i = 0; i < 7; i++) s.replace(from[i], to[i]);
  String o;
  for (char c : s)
    if ((uint8_t)c >= 32 && (uint8_t)c < 127) o += c;
  return o;
}

static String htmlEscape(const String &s) {
  String o;
  for (char c : s) {
    if (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;";
    else if (c == '\'') o += "&#39;";
    else o += c;
  }
  return o;
}

static const char PAGE_HEAD[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>QuotaTV</title><style>
:root{--bg:#141413;--card:#1f1e1d;--line:#3a3936;--text:#f0eee6;--dim:#a3a097;--acc:#d97757}
body{margin:0;background:var(--bg);color:var(--text);font:15px/1.5 system-ui,-apple-system,sans-serif}
main{max-width:520px;margin:0 auto;padding:20px 16px 40px}h1{font-size:22px;font-weight:500;margin:0 0 4px;display:flex;align-items:center;gap:10px}
h2{font-size:15px;font-weight:500;color:var(--dim);margin:28px 0 8px}
.card{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:4px 16px}
label{display:flex;justify-content:space-between;align-items:center;gap:12px;padding:10px 0;border-bottom:1px solid var(--line)}
label:last-child{border-bottom:0}small{display:block;color:var(--dim);font-size:12px}
input[type=text],input[type=password],input[type=number],select{width:150px;background:var(--bg);color:var(--text);border:1px solid var(--line);border-radius:8px;padding:7px 9px;font:inherit}
input[type=checkbox]{width:20px;height:20px;accent-color:var(--acc)}
button{background:var(--acc);color:#fff;border:0;border-radius:8px;padding:10px 18px;font:inherit;cursor:pointer;margin-top:16px}
button.sec{background:transparent;border:1px solid var(--line);color:var(--text);margin-right:8px}
.info{color:var(--dim);font-size:13px}.ok{color:#7fc47f}.err{color:#e5736b}
</style></head><body><main><h1><svg width="30" height="30" viewBox="-50 -50 100 100"><g fill="none" stroke="#d97757" stroke-linecap="round" stroke-width="7"><rect x="-38" y="-30" width="76" height="54" rx="10"/><line x1="-14" y1="34" x2="14" y2="34"/><line x1="-22" y1="12" x2="-22" y2="2"/><line x1="-7" y1="12" x2="-7" y2="-8"/><line x1="8" y1="12" x2="8" y2="-16"/><line x1="22" y1="12" x2="22" y2="-2"/></g></svg>QuotaTV</h1>)HTML";
static const char PAGE_FOOT[] PROGMEM = "</main></body></html>";
