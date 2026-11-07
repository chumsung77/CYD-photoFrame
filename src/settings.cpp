#include <Preferences.h>
#include <time.h>
#include "app.h"

Settings settings;
static Preferences prefs;

static void copyStr(char *dst, size_t cap, const String &s) {
  if (s.length() < cap) s.toCharArray(dst, cap);
}

// ---------------------------------------------------------------- remembered WiFi networks
#define WIFI_MAX 6
struct SavedNet {
  char ssid[33];
  char pass[64];
};

static int loadSaved(SavedNet *n) {
  Preferences p;
  if (!p.begin("cydwifi", true)) return 0;
  int cnt = p.getUChar("n", 0);
  if (cnt > WIFI_MAX) cnt = WIFI_MAX;
  char k[8];
  for (int i = 0; i < cnt; i++) {
    n[i].ssid[0] = n[i].pass[0] = 0;
    snprintf(k, sizeof(k), "s%d", i);
    copyStr(n[i].ssid, sizeof(n[i].ssid), p.getString(k, ""));
    snprintf(k, sizeof(k), "p%d", i);
    copyStr(n[i].pass, sizeof(n[i].pass), p.getString(k, ""));
  }
  p.end();
  return cnt;
}

static void storeSaved(const SavedNet *n, int cnt) {
  Preferences p;
  if (!p.begin("cydwifi", false)) return;
  char k[8];
  p.putUChar("n", cnt);
  for (int i = 0; i < cnt; i++) {
    snprintf(k, sizeof(k), "s%d", i);
    p.putString(k, n[i].ssid);
    snprintf(k, sizeof(k), "p%d", i);
    p.putString(k, n[i].pass);
  }
  p.end();
}

int wifiSavedCount() {
  SavedNet n[WIFI_MAX];
  return loadSaved(n);
}

bool wifiSavedFind(const char *ssid, char pass[64]) {
  SavedNet n[WIFI_MAX];
  const int cnt = loadSaved(n);
  for (int i = 0; i < cnt; i++)
    if (strcmp(n[i].ssid, ssid) == 0) {
      strncpy(pass, n[i].pass, 63);
      pass[63] = 0;
      return true;
    }
  return false;
}

void wifiSavedAdd(const char *ssid, const char *pass) {
  if (!ssid || !ssid[0]) return;
  SavedNet n[WIFI_MAX];
  int cnt = loadSaved(n);
  int at = -1;
  for (int i = 0; i < cnt; i++)
    if (strcmp(n[i].ssid, ssid) == 0) at = i;
  if (at < 0) {  // new: the oldest one drops out when the list is full
    if (cnt < WIFI_MAX) cnt++;
    at = cnt - 1;
  }
  for (int i = at; i > 0; i--) n[i] = n[i - 1];  // newest first
  strncpy(n[0].ssid, ssid, sizeof(n[0].ssid) - 1);
  n[0].ssid[sizeof(n[0].ssid) - 1] = 0;
  strncpy(n[0].pass, pass ? pass : "", sizeof(n[0].pass) - 1);
  n[0].pass[sizeof(n[0].pass) - 1] = 0;
  storeSaved(n, cnt);
  strncpy(settings.ssid, n[0].ssid, sizeof(settings.ssid) - 1);
  strncpy(settings.pass, n[0].pass, sizeof(settings.pass) - 1);
}

void settingsLoad() {
  prefs.begin("cydframe", true);
  settings.speedSec = constrain(prefs.getUShort("speed", settings.speedSec), 2, 3600);
  settings.transition = constrain(prefs.getUChar("trans", settings.transition), 0, TR_MIX);
  settings.fit = prefs.getUChar("fit", settings.fit) ? FIT_WHOLE : FIT_HEIGHT;
  settings.clock = prefs.getBool("clock", settings.clock);
  settings.clock24 = prefs.getBool("c24", settings.clock24);
  settings.clockPos = constrain(prefs.getUChar("cpos", settings.clockPos), 0, 3);
  settings.bright = constrain(prefs.getUChar("bright", settings.bright), 10, 100);
  settings.autoBright = prefs.getBool("auto", settings.autoBright);
  settings.ldrDark = prefs.getUShort("ldrD", settings.ldrDark);
  settings.ldrBright = prefs.getUShort("ldrB", settings.ldrBright);
  if (settings.ldrDark == 3000 && settings.ldrBright == 300) { settings.ldrDark = 400; settings.ldrBright = 1500; }  // the old defaults never fitted this board
  settings.rotation = constrain(prefs.getUChar("rot", settings.rotation), 0, 3);
  settings.invert = prefs.getBool("invert", settings.invert);
  settings.swapRB = prefs.getBool("swap", settings.swapRB);
  settings.shuffle = prefs.getBool("shuf", settings.shuffle);
  settings.memory = prefs.getBool("mem", settings.memory);
  settings.memoryWindow = constrain(prefs.getUChar("memWin", settings.memoryWindow), 0, 2);
  settings.showDateTaken = prefs.getBool("taken", prefs.getBool("fn", settings.showDateTaken));
  settings.quote = prefs.getBool("fort2", settings.quote);
  settings.pet = constrain(prefs.getUChar("pet", settings.pet), 0, 5);
  settings.petEvery = constrain(prefs.getUChar("petE", settings.petEvery), 10, 60);
  settings.quoteEvery = constrain(prefs.getUChar("quoE", settings.quoteEvery), 0, 60);
  copyStr(settings.wxCity, sizeof(settings.wxCity), prefs.getString("wxc", ""));
  settings.wxLat = prefs.getFloat("wxlat", 0);
  settings.wxLon = prefs.getFloat("wxlon", 0);
  settings.night = constrain(prefs.getUChar("night", settings.night), 0, NIGHT_SCREEN_OFF);
  settings.nightStart = prefs.getUChar("nS", settings.nightStart) % 24;
  settings.nightEnd = prefs.getUChar("nE", settings.nightEnd) % 24;
  copyStr(settings.tz, sizeof(settings.tz), prefs.getString("tz", settings.tz));
  copyStr(settings.ssid, sizeof(settings.ssid), prefs.getString("ssid", ""));
  copyStr(settings.pass, sizeof(settings.pass), prefs.getString("pass", ""));
  prefs.end();
  if (settings.ssid[0] && wifiSavedCount() == 0) wifiSavedAdd(settings.ssid, settings.pass);  // the network used so far is remembered too
}

void settingsSave() {
  prefs.begin("cydframe", false);
  prefs.putUShort("speed", settings.speedSec);
  prefs.putUChar("trans", settings.transition);
  prefs.putUChar("fit", settings.fit);
  prefs.putBool("clock", settings.clock);
  prefs.putBool("c24", settings.clock24);
  prefs.putUChar("cpos", settings.clockPos);
  prefs.putUChar("bright", settings.bright);
  prefs.putBool("auto", settings.autoBright);
  prefs.putUShort("ldrD", settings.ldrDark);
  prefs.putUShort("ldrB", settings.ldrBright);
  prefs.putUChar("rot", settings.rotation);
  prefs.putBool("invert", settings.invert);
  prefs.putBool("swap", settings.swapRB);
  prefs.putBool("shuf", settings.shuffle);
  prefs.putBool("mem", settings.memory);
  prefs.putUChar("memWin", settings.memoryWindow);
  prefs.putBool("taken", settings.showDateTaken);
  prefs.putBool("fort2", settings.quote);
  prefs.putUChar("pet", settings.pet);
  prefs.putUChar("petE", settings.petEvery);
  prefs.putUChar("quoE", settings.quoteEvery);
  prefs.putString("wxc", settings.wxCity);
  prefs.putFloat("wxlat", settings.wxLat);
  prefs.putFloat("wxlon", settings.wxLon);
  prefs.putUChar("night", settings.night);
  prefs.putUChar("nS", settings.nightStart);
  prefs.putUChar("nE", settings.nightEnd);
  prefs.putString("tz", settings.tz);
  prefs.putString("ssid", settings.ssid);
  prefs.putString("pass", settings.pass);
  prefs.end();
}

static const char *affKey(int rot) {
  static const char *const k[4] = {"aff0", "aff1", "aff2", "aff3"};
  return k[rot & 3];
}

bool settingsLoadAff(float m[6], int rot) {
  prefs.begin("cydframe", true);
  const size_t n = prefs.getBytes(affKey(rot), m, 6 * sizeof(float));
  prefs.end();
  return n == 6 * sizeof(float);
}

void settingsSaveAff(const float m[6], int rot) {
  prefs.begin("cydframe", false);
  prefs.putBytes(affKey(rot), m, 6 * sizeof(float));
  prefs.end();
}

void settingsClearAff() {
  prefs.begin("cydframe", false);
  for (int r = 0; r < 4; r++) prefs.remove(affKey(r));
  prefs.end();
}

// Time zones offered in the settings menu.
const char *const TZ_NAMES[] = {"Alberta", "Mountain", "Arizona", "Pacific", "Central", "Sask.", "Eastern", "Atlantic",
                                "Alaska", "Hawaii", "UK", "C. Europe", "India", "China", "Korea", "Japan", "Sydney", "UTC"};
const char *const TZ_POSIX[] = {"MDT6", "MST7MDT,M3.2.0,M11.1.0", "MST7", "PST8PDT,M3.2.0,M11.1.0", "CST6CDT,M3.2.0,M11.1.0", "CST6",
                                "EST5EDT,M3.2.0,M11.1.0", "AST4ADT,M3.2.0,M11.1.0", "AKST9AKDT,M3.2.0,M11.1.0", "HST10",
                                "GMT0BST,M3.5.0/1,M10.5.0", "CET-1CEST,M3.5.0,M10.5.0", "IST-5:30", "CST-8", "KST-9", "JST-9",
                                "AEST-10AEDT,M10.1.0,M4.1.0/3", "UTC0"};
const int TZ_COUNT = sizeof(TZ_NAMES) / sizeof(TZ_NAMES[0]);

int tzIndex() {
  for (int i = 0; i < TZ_COUNT; i++)
    if (strcmp(TZ_POSIX[i], settings.tz) == 0) return i;
  return -1;
}

void applyTimezone() {
  setenv("TZ", settings.tz, 1);
  tzset();
}