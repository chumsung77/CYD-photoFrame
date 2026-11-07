// Weather for the Night screen: Open-Meteo (free, no account). The frame switches WiFi on, asks for the
// current temperature and today's high / low, and switches WiFi off again. It only runs at night
// (the screen is dark or a dim clock, so a few seconds of waiting do not matter).
// The place is set on the web page (Settings > Web setup): a city name, which is looked up once, or
// latitude / longitude.
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include "app.h"

static WxData wx;

// The last result is kept in flash, so that the quote screen at power-on can show a weather before the WiFi is up.
static void wxSave() {
  Preferences p;
  if (!p.begin("cydwx", false)) return;
  p.putFloat("t", wx.temp);
  p.putFloat("h", wx.hi);
  p.putFloat("l", wx.lo);
  p.putInt("c", wx.code);
  p.putBool("d", wx.day);
  p.putString("city", settings.wxCity);
  p.end();
}

void weatherLoadSaved() {
  Preferences p;
  if (!p.begin("cydwx", true)) return;
  if (p.isKey("t") && p.getString("city", "") == String(settings.wxCity)) {
    wx.temp = p.getFloat("t", 0);
    wx.hi = p.getFloat("h", 0);
    wx.lo = p.getFloat("l", 0);
    wx.code = p.getInt("c", 0);
    wx.day = p.getBool("d", true);
    wx.valid = true;
    wx.at = millis() - 31UL * 60UL * 1000UL;  // shown, but counted as old: a new one is read after the first photo
  }
  p.end();
}
static char wxMsg[48] = "not tried yet";
static int lastHttp = 0;

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(wxMsg, sizeof(wxMsg), fmt, ap);
  va_end(ap);
  Serial.printf("Weather: %s\n", wxMsg);
}

const char *weatherStatus() {
  return wxMsg;
}

const WxData &weatherGet() {
  return wx;
}

bool weatherConfigured() {
  return settings.ssid[0] && (settings.wxCity[0] || settings.wxLat != 0 || settings.wxLon != 0);
}

static String urlEncode(const char *s) {
  String o;
  char b[4];
  for (; *s; s++) {
    const unsigned char c = (unsigned char)*s;
    if (isalnum(c) || c == '-' || c == '_' || c == '.') o += (char)c;
    else {
      snprintf(b, sizeof(b), "%%%02X", c);
      o += b;
    }
  }
  return o;
}

static bool httpGet(const String &url, String &body, const char *userAgent = "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 Chrome/120 Safari/537.36") {
  WiFiClientSecure client;
  client.setInsecure();  // no certificate check: only public weather numbers are read
  HTTPClient http;
  if (!http.begin(client, url)) return false;
  http.setTimeout(6000);
  http.setConnectTimeout(6000);
  http.setUserAgent(userAgent);
  const int code = http.GET();
  lastHttp = code;
  const bool ok = code == 200;
  if (ok) body = http.getString();
  http.end();
  return ok;
}

static bool portalOpen();

static bool geoCacheRead(int32_t latKey, int32_t lonKey, char *place, size_t capacity) {
  Preferences p;
  if (!p.begin("cydgeo", true)) return false;
  bool found = false;
  char key[5];
  for (int i = 0; i < 8; i++) {
    snprintf(key, sizeof(key), "a%d", i);
    if (p.getInt(key, INT32_MIN) != latKey) continue;
    snprintf(key, sizeof(key), "o%d", i);
    if (p.getInt(key, INT32_MIN) != lonKey) continue;
    snprintf(key, sizeof(key), "n%d", i);
    const String name = p.getString(key, "");
    if (name.length() && name.length() < capacity) {
      name.toCharArray(place, capacity);
      found = true;
    }
    break;
  }
  p.end();
  return found;
}

static void geoCacheWrite(int32_t latKey, int32_t lonKey, const char *place) {
  Preferences p;
  if (!p.begin("cydgeo", false)) return;
  const uint8_t slot = p.getUChar("next", 0) % 8;
  char key[5];
  snprintf(key, sizeof(key), "a%u", slot); p.putInt(key, latKey);
  snprintf(key, sizeof(key), "o%u", slot); p.putInt(key, lonKey);
  snprintf(key, sizeof(key), "n%u", slot); p.putString(key, place);
  p.putUChar("next", (slot + 1) % 8);
  p.end();
}

static bool jsonStringField(const String &json, const char *field, int from, char *out, size_t capacity) {
  int p = json.indexOf(field, from);
  if (p < 0 || !capacity) return false;
  p += strlen(field);
  while (p < (int)json.length() && (json[p] == ' ' || json[p] == '\t')) p++;
  if (p >= (int)json.length() || json[p++] != '"') return false;
  size_t used = 0;
  while (p < (int)json.length()) {
    char c = json[p++];
    if (c == '"') { out[used] = 0; return used > 0; }
    if (c == '\\' && p < (int)json.length()) {
      c = json[p++];
      if (c == 'n' || c == 'r' || c == 't') c = ' ';
      else if (c == 'u') {
        if (p + 4 > (int)json.length()) return false;
        p += 4;
        c = '?';
      }
    }
    if (used + 1 < capacity) out[used++] = c;
  }
  out[used] = 0;
  return false;
}

bool weatherReverseLookup(double latitude, double longitude, char *place, size_t capacity) {
  static uint32_t nextGeoRequest = 0;
  if (!place || capacity < 2 || latitude < -90 || latitude > 90 || longitude < -180 || longitude > 180) return false;
  place[0] = 0;
  const int32_t latKey = (int32_t)lround(latitude * 10000.0);
  const int32_t lonKey = (int32_t)lround(longitude * 10000.0);
  if (geoCacheRead(latKey, lonKey, place, capacity)) return true;
  if (nextGeoRequest && (int32_t)(millis() - nextGeoRequest) < 0) return false;

  const bool ownWifi = WiFi.status() != WL_CONNECTED;
  if (ownWifi) {
    if (!settings.ssid[0] || netBusy()) return false;
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setTxPower(WIFI_POWER_11dBm);
    WiFi.begin(settings.ssid, settings.pass);
    const uint32_t started = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - started < 12000) { delay(100); yield(); }
    if (WiFi.status() != WL_CONNECTED) {
      wifiOff();
      nextGeoRequest = millis() + 60000UL;
      return false;
    }
  }
  if (!portalOpen()) {
    if (ownWifi) wifiOff();
    nextGeoRequest = millis() + 60000UL;
    return false;
  }

  String body;
  const String url = "https://nominatim.openstreetmap.org/reverse?format=jsonv2&lat=" + String(latitude, 4) +
                     "&lon=" + String(longitude, 4) + "&zoom=10&addressdetails=1";
  bool found = false;
  if (httpGet(url, body, "CYDPhotoFrame/2.33 (EXIF GPS reverse geocoding)")) {
    const int address = body.indexOf("\"address\"");
    static const char *const ADDRESS_FIELDS[] = {"\"city\":", "\"town\":", "\"village\":", "\"municipality\":", "\"hamlet\":", "\"suburb\":"};
    for (const char *field : ADDRESS_FIELDS) {
      if (address >= 0 && jsonStringField(body, field, address, place, capacity)) { found = true; break; }
    }
    const int start = address >= 0 ? address : 0;
    if (!found) found = jsonStringField(body, "\"name\":", start, place, capacity) ||
                        jsonStringField(body, "\"county\":", start, place, capacity) ||
                        jsonStringField(body, "\"state\":", start, place, capacity);
  }
  if (ownWifi) wifiOff();
  nextGeoRequest = millis() + (found ? 15000UL : 60000UL);
  if (found) geoCacheWrite(latKey, lonKey, place);
  return found;
}

// the number right after `key`, searching from position `from`
static bool numAfter(const String &s, const char *key, int from, float &out) {
  int i = s.indexOf(key, from);
  if (i < 0) return false;
  i += strlen(key);
  out = s.substring(i, i + 14).toFloat();
  return true;
}

// ---------------------------------------------------------------- open WiFi with a "click to accept" page
// Hotels, cafes etc. let you join, but only answer web requests after you pressed Accept / Connect on a
// page. Here: ask a tiny test address; if the answer is not "204", the page it points to is read, its
// first form (hidden fields + the button) is sent, like a browser would do when you press the button.
// Works for pages that only need one button. Pages that ask for a name / room / code are not handled.
static String hostBase(const String &u) {
  const int s = u.indexOf("://");
  if (s < 0) return "";
  const int e = u.indexOf('/', s + 3);
  return e < 0 ? u : u.substring(0, e);
}

static String absUrl(const String &page, const String &r) {
  if (r.startsWith("http")) return r;
  if (r.startsWith("//")) return page.substring(0, page.indexOf(':') + 1) + r;
  const String base = hostBase(page);
  if (r.length() == 0) return page;
  if (r.startsWith("/")) return base + r;
  String d = page;
  const int q = d.indexOf('?');
  if (q >= 0) d = d.substring(0, q);
  const int sl = d.lastIndexOf('/');
  if (sl < 8) return base + "/" + r;
  return d.substring(0, sl + 1) + r;
}

// one request, redirects are NOT followed (the caller does it); the body is read up to 8000 bytes
static int httpReq(const String &url, const String *post, String &loc, String &body) {
  WiFiClient plain;
  WiFiClientSecure sec;
  sec.setInsecure();
  HTTPClient http;
  const bool https = url.startsWith("https");
  if (!(https ? http.begin(sec, url) : http.begin(plain, url))) return -1;
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  http.setTimeout(5000);
  http.setConnectTimeout(5000);
  http.setUserAgent("Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 Chrome/120 Safari/537.36");
  const char *hk[] = {"Location"};
  http.collectHeaders(hk, 1);
  int code;
  if (post) {
    http.addHeader("Content-Type", "application/x-www-form-urlencoded");
    code = http.POST(*post);
  } else {
    code = http.GET();
  }
  loc = http.header("Location");
  body = "";
  if (code == 200) {
    WiFiClient *s = http.getStreamPtr();
    for (uint32_t t0 = millis(); s && body.length() < 8000 && millis() - t0 < 4000 && (http.connected() || s->available());) {
      if (s->available()) body += (char)s->read();
      else delay(2);
    }
  }
  http.end();
  return code;
}

static String attrOf(const String &tag, const char *name) {
  String t = tag;
  t.replace('\n', ' ');
  t.replace('\r', ' ');
  t.replace('\t', ' ');
  String l = t;
  l.toLowerCase();
  const String k = " " + String(name) + "=";
  const int i = l.indexOf(k);
  if (i < 0) return "";
  int p = i + k.length();
  if (p >= (int)t.length()) return "";
  const char q = t[p];
  int e;
  if (q == '"' || q == '\'') {
    p++;
    e = t.indexOf(q, p);
  } else {
    e = p;
    while (e < (int)t.length() && t[e] != ' ' && t[e] != '>') e++;
  }
  if (e < 0) e = t.length();
  return t.substring(p, e);
}

// true = the internet answers (or cannot be tested); false = a page is in the way (the reason is in the status)
// words of a button / link that accepts the terms ("Yes, I agree", "Accept", "Connect", "Continue" ...), and of one that does not
static bool hasWord(const String &s, const char *const *w) {
  for (; *w; w++)
    if (s.indexOf(*w) >= 0) return true;
  return false;
}
static bool isYes(String t) {
  static const char *const YES[] = {"agree", "accept", "continue", "connect", "yes", "proceed", "log in", "login", "sign in", "join", "free", "i understand", nullptr};
  static const char *const NO[] = {"decline", "disagree", "cancel", "no thanks", "reject", "deny", nullptr};
  t.toLowerCase();
  return !hasWord(t, NO) && hasWord(t, YES);
}

static bool portalOpen() {
  const String probe = "http://connectivitycheck.gstatic.com/generate_204";
  String loc, body;
  for (int step = 0; step < 4; step++) {
    int code = httpReq(probe, nullptr, loc, body);
    if (code == 204) return true;
    if (code < 0) return true;  // cannot tell: try the weather anyway
    String page = loc.length() ? loc : probe;
    say("login page: accepting (%d)", step + 1);
    // follow redirects to the real page
    for (int h = 0; h < 5 && (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) && loc.length(); h++) {
      page = absUrl(page, loc);
      code = httpReq(page, nullptr, loc, body);
    }
    String lb = body;
    lb.toLowerCase();
    // several forms: the one that has the "agree / accept / connect" words, else the first
    int f = -1;
    for (int p = lb.indexOf("<form"); p >= 0; p = lb.indexOf("<form", p + 5)) {
      const int pe = lb.indexOf("</form", p);
      if (f < 0) f = p;
      if (isYes(lb.substring(p, pe < 0 ? lb.length() : pe))) { f = p; break; }
    }
    if (code == 200 && f < 0) {
      // no form: a link such as "Yes, I agree" is followed
      bool followed = false;
      for (int p = lb.indexOf("<a "); p >= 0 && !followed; p = lb.indexOf("<a ", p + 3)) {
        const int te = lb.indexOf('>', p);
        if (te < 0) break;
        const int ce = lb.indexOf("</a", te);
        const String text = lb.substring(te + 1, ce < 0 ? lb.length() : ce);
        const String href = attrOf(body.substring(p, te + 1), "href");
        if (!href.length() || href[0] == '#' || href.startsWith("javascript") || !isYes(text)) continue;
        say("login page: link '%.20s'", text.c_str());
        String l2, b2;
        int c3 = httpReq(absUrl(page, href), nullptr, l2, b2);
        String cur = absUrl(page, href);
        for (int h = 0; h < 4 && (c3 == 301 || c3 == 302 || c3 == 303 || c3 == 307 || c3 == 308) && l2.length(); h++) {
          cur = absUrl(cur, l2);
          c3 = httpReq(cur, nullptr, l2, b2);
        }
        followed = true;
      }
      if (followed) { delay(1500); continue; }
    }
    if (code != 200 || f < 0) {
      say("login page: no form (HTTP %d)", code);
      return false;
    }
    const int fe = lb.indexOf("</form", f);
    const String form = body.substring(f, fe < 0 ? body.length() : fe);
    const String lf = lb.substring(f, fe < 0 ? lb.length() : fe);
    const int ftEnd = form.indexOf('>');
    const String ftag = form.substring(0, ftEnd < 0 ? form.length() : ftEnd + 1);
    String action = absUrl(page, attrOf(ftag, "action"));
    String method = attrOf(ftag, "method");
    method.toLowerCase();
    String data;
    int need = 0;
    int subs = 0;   // how many submit buttons: with several, only the "agree" one is pressed
    for (int i = lf.indexOf("<button"); i >= 0; i = lf.indexOf("<button", i + 7)) subs++;
    for (int i = lf.indexOf("<input"); i >= 0; i = lf.indexOf("<input", i + 6)) {
      const String t2 = lf.substring(i, lf.indexOf('>', i) < 0 ? lf.length() : lf.indexOf('>', i));
      if (t2.indexOf("submit") >= 0 || t2.indexOf("\"button\"") >= 0 || t2.indexOf("image") >= 0) subs++;
    }
    for (int i = lf.indexOf("<input"); i >= 0; i = lf.indexOf("<input", i + 6)) {
      int e = lf.indexOf('>', i);
      if (e < 0) e = lf.length();
      const String tag = form.substring(i, e + 1);
      String type = attrOf(tag, "type");
      type.toLowerCase();
      const String name = attrOf(tag, "name");
      String val = attrOf(tag, "value");
      if (type == "text" || type == "password" || type == "email" || type == "tel" || type == "number") {
        need++;  // asks for something we do not know
        continue;
      }
      if (!name.length()) continue;
      if (type == "submit" || type == "button" || type == "image") {
        if (subs > 1 && !isYes(lf.substring(i, e + 1))) continue;
      }
      if (type == "checkbox" || type == "radio") {
        if (!val.length()) val = "on";
      }
      if (data.length()) data += "&";
      data += urlEncode(name.c_str()) + "=" + urlEncode(val.c_str());
    }
    // <button name=".." value="..">Yes, I agree</button>
    for (int i = lf.indexOf("<button"); i >= 0; i = lf.indexOf("<button", i + 7)) {
      int e = lf.indexOf('>', i);
      if (e < 0) e = lf.length();
      const int ce = lf.indexOf("</button", e);
      const String tag = form.substring(i, e + 1);
      const String name = attrOf(tag, "name");
      String tp = attrOf(tag, "type");
      tp.toLowerCase();
      if (!name.length() || tp == "reset") continue;
      if (subs > 1 && !isYes(lf.substring(i, ce < 0 ? lf.length() : ce))) continue;
      if (data.length()) data += "&";
      data += urlEncode(name.c_str()) + "=" + urlEncode(attrOf(tag, "value").c_str());
    }
    if (need) {
      say("login page: needs input");
      return false;
    }
    Serial.printf("Portal: %s %s\n", method.c_str(), action.c_str());
    String loc2, b2;
    int c2;
    if (method == "post") {
      c2 = httpReq(action, &data, loc2, b2);
    } else {
      c2 = httpReq(action + (data.length() ? (action.indexOf('?') >= 0 ? "&" : "?") + data : String("")), nullptr, loc2, b2);
    }
    for (int h = 0; h < 4 && (c2 == 301 || c2 == 302 || c2 == 303 || c2 == 307 || c2 == 308) && loc2.length(); h++) {
      action = absUrl(action, loc2);
      c2 = httpReq(action, nullptr, loc2, b2);
    }
    delay(1500);
  }
  if (httpReq(probe, nullptr, loc, body) == 204) return true;
  say("login page: still closed");
  return false;
}

static bool weatherReadCurrent() {
  if (!portalOpen()) return false;
  String b;
  if (settings.wxLat == 0 && settings.wxLon == 0 && settings.wxCity[0]) {
    const String u = "https://geocoding-api.open-meteo.com/v1/search?count=1&language=en&format=json&name=" + urlEncode(settings.wxCity);
    float la, lo;
    const bool got = httpGet(u, b);
    const int r = got ? b.indexOf("\"results\"") : -1;
    if (r >= 0 && numAfter(b, "\"latitude\":", r, la) && numAfter(b, "\"longitude\":", r, lo)) {
      settings.wxLat = la;
      settings.wxLon = lo;
      settingsSave();
      Serial.printf("Weather: %s is at %.4f, %.4f\n", settings.wxCity, la, lo);
    } else if (!got) {
      say("city lookup failed (HTTP %d)", lastHttp);
      return false;
    } else {
      say("city not found: %.20s", settings.wxCity);
      return false;
    }
    b = "";
  }
  if (settings.wxLat == 0 && settings.wxLon == 0) { say("no valid location"); return false; }

  char u[320];
  snprintf(u, sizeof(u),
           "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f&current=temperature_2m,weather_code,is_day"
           "&daily=temperature_2m_max,temperature_2m_min&timezone=auto&forecast_days=1",
           (double)settings.wxLat, (double)settings.wxLon);
  if (!httpGet(u, b)) { say("weather failed (HTTP %d)", lastHttp); return false; }
  const int c = b.indexOf("\"current\":{"), d = b.indexOf("\"daily\":{");
  float t, code, hi, lo;
  if (c < 0 || d < 0 || !numAfter(b, "\"temperature_2m\":", c, t) || !numAfter(b, "\"weather_code\":", c, code) ||
      !numAfter(b, "\"temperature_2m_max\":[", d, hi) || !numAfter(b, "\"temperature_2m_min\":[", d, lo)) {
    say("answer not understood");
    return false;
  }
  wx.valid = true;
  wx.code = (int)code;
  float dy;
  wx.day = numAfter(b, "\"is_day\":", c, dy) ? dy > 0.5f : true;
  wx.temp = t;
  wx.hi = hi;
  wx.lo = lo;
  wx.at = millis();
  wxSave();
  say("ok %.0fC (code %d)", t, (int)code);
  return true;
}

bool weatherPreviewFetch() {
  if (!settings.wxCity[0] && settings.wxLat == 0 && settings.wxLon == 0) { say("enter a city or coordinates"); return false; }
  if (WiFi.status() != WL_CONNECTED) { say("frame is not connected to the home WiFi"); return false; }
  if (ESP.getMaxAllocHeap() < 30000) { say("low memory (%u KB)", (unsigned)(ESP.getMaxAllocHeap() / 1024)); return false; }
  say("reading...");
  return weatherReadCurrent();
}

bool weatherFetch(bool cancelable) {
  if (!settings.ssid[0]) { say("no WiFi set"); return false; }
  if (!settings.wxCity[0] && settings.wxLat == 0 && settings.wxLon == 0) { say("no city set (Web setup)"); return false; }
  if (netBusy()) { say("WiFi busy, will retry"); return false; }
  say("reading...");
  WiFi.mode(WIFI_STA);
  netPickBest();
  WiFi.setTxPower(WIFI_POWER_11dBm);
  WiFi.begin(settings.ssid, settings.pass);
  for (uint32_t t0 = millis(); WiFi.status() != WL_CONNECTED && millis() - t0 < 12000;) {
    delay(100);
    yield();
    int x, y;
    if (cancelable && touchPoll(x, y) == G_TAP) {
      say("cancelled");
      wifiOff();
      return false;
    }
  }
  bool ok = false;
  if (WiFi.status() != WL_CONNECTED) say("WiFi not reachable");
  else if (ESP.getMaxAllocHeap() < 30000) say("low memory (%u KB)", (unsigned)(ESP.getMaxAllocHeap() / 1024));
  else ok = weatherReadCurrent();
  wifiOff();
  return ok;
}
