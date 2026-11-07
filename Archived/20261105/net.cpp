#include <WiFi.h>
#include <WebServer.h>
#include <time.h>
#include "gfx.h"

enum { NS_IDLE, NS_CONNECT, NS_TIME };
static uint8_t ns = NS_IDLE;
static uint32_t nsStart = 0, lastTry = 0, lastSync = 0;
static bool synced = false;
static String lastIp;   // the last IP address the frame had
static const char *status = "no WiFi set (Settings > WiFi setup)";

bool timeValid() {
  return time(nullptr) > 1700000000L;
}

bool netBusy() {
  return ns != NS_IDLE;
}

const char *netStatusText() {
  return status;
}

String getLocalIPStr() {
  if (WiFi.status() == WL_CONNECTED) {
    lastIp = WiFi.localIP().toString();
    return lastIp;
  }
  return "";
}

String netLastIp() {
  return lastIp;
}

void wifiOff() {
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  ns = NS_IDLE;
}

// With several remembered networks: scan and take the strongest remembered one that is in range.
void netPickBest() {
  if (wifiSavedCount() <= 1) return;  // nothing to choose from: the current network
  WiFi.mode(WIFI_STA);
  const int n = WiFi.scanNetworks();
  int bestRssi = -1000;
  char bs[33] = "", bp[64] = "", pw[64];
  for (int i = 0; i < n; i++) {
    const String s = WiFi.SSID(i);
    if (wifiSavedFind(s.c_str(), pw) && WiFi.RSSI(i) > bestRssi) {
      bestRssi = WiFi.RSSI(i);
      strncpy(bs, s.c_str(), sizeof(bs) - 1);
      strncpy(bp, pw, sizeof(bp) - 1);
    }
  }
  WiFi.scanDelete();
  if (bs[0]) {
    strncpy(settings.ssid, bs, sizeof(settings.ssid) - 1);
    strncpy(settings.pass, bp, sizeof(settings.pass) - 1);
    Serial.printf("WiFi: using %s (%d dBm)\n", bs, bestRssi);
  }
}

static void start(uint32_t now) {
  netPickBest();
  WiFi.mode(WIFI_STA);
  WiFi.setTxPower(WIFI_POWER_11dBm);
  WiFi.begin(settings.ssid, settings.pass);
  ns = NS_CONNECT;
  nsStart = lastTry = now;
  status = "connecting...";
}

void netBegin() {
  applyTimezone();
  lastTry = millis() - 91000UL;   // longer than the 90 s retry gap: connect at once
  if (settings.ssid[0] == 0) status = "no WiFi set (Settings > WiFi setup)";
}

void netLoop() {
  const uint32_t now = millis();
  switch (ns) {
    case NS_IDLE:
      if (settings.ssid[0] == 0) return;
      if (synced ? now - lastSync > 6UL * 3600UL * 1000UL : now - lastTry > 90000UL) start(now);
      break;
    case NS_CONNECT:
      if (WiFi.status() == WL_CONNECTED) {
        lastIp = WiFi.localIP().toString();
        configTzTime(settings.tz, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
        ns = NS_TIME;
        nsStart = now;
        status = "getting the time...";
      } else if (now - nsStart > 20000) {
        status = "WiFi not reachable (will retry)";
        wifiOff();
      }
      break;
    case NS_TIME:
      if (timeValid()) {
        synced = true;
        lastSync = now;
        status = "clock set";
        Serial.println("Clock set from the network");
        wifiOff();
      } else if (now - nsStart > 15000) {
        status = "no answer from the time server (will retry)";
        wifiOff();
      }
      break;
  }
}

// ---------------------------------------------------------------- settings page
static WebServer server(80);
static bool saved = false;

static String esc(const String &s) {
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    const char c = s[i];
    if (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;";
    else o += c;
  }
  return o;
}

static String option(const String &value, const String &label, const String &current) {
  return "<option value=\"" + esc(value) + "\"" + (value == current ? " selected" : "") + ">" + esc(label) + "</option>";
}

static String hourOptions(int cur) {
  String o;
  for (int h = 0; h < 24; h++) o += option(String(h), (h < 10 ? "0" : "") + String(h) + ":00", String(cur));
  return o;
}

static String page(const String &ssids) {
  String h =
      "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>CYD Frame</title>"
      "<style>body{font:16px system-ui,sans-serif;background:#111;color:#eee;margin:0;padding:16px;max-width:520px;margin:auto}"
      "h1{font-size:22px}h2{font-size:15px;color:#7fd;margin:22px 0 0}label{display:block;margin:12px 0 4px;color:#9ab}"
      "input,select{width:100%;box-sizing:border-box;padding:10px;border-radius:8px;border:1px solid #345;background:#1b2330;color:#fff;font:inherit}"
      "button{margin-top:22px;width:100%;padding:13px;border:0;border-radius:10px;background:#2f9e5b;color:#fff;font:inherit}"
      "small{color:#789}</style><h1>CYD Frame</h1><form method=post action=/save>"
      "<h2>WiFi (only used to set the clock)</h2>"
      "<label>Network name</label><input name=ssid list=nets value=\"" + esc(settings.ssid) + "\" autocomplete=off><datalist id=nets>" + ssids + "</datalist>"
      "<label>Password</label><input name=pass type=password value=\"" + esc(settings.pass) + "\">"
      "<label>Time zone</label><select name=tz>";
  static const char *const tzv[] = {"MDT6", "MST7MDT,M3.2.0,M11.1.0", "PST8PDT,M3.2.0,M11.1.0", "CST6CDT,M3.2.0,M11.1.0", "EST5EDT,M3.2.0,M11.1.0",
                                    "AKST9AKDT,M3.2.0,M11.1.0", "MST7", "HST10", "GMT0BST,M3.5.0/1,M10.5.0", "CET-1CEST,M3.5.0,M10.5.0",
                                    "EET-2EEST,M3.5.0/3,M10.5.0/4", "IST-5:30", "CST-8", "KST-9", "JST-9", "AEST-10AEDT,M10.1.0,M4.1.0/3", "UTC0"};
  static const char *const tzn[] = {"Alberta (UTC-6 all year)", "Canada / US Mountain (clock changes)", "US Pacific", "US Central", "US Eastern", "US Alaska", "US Arizona", "US Hawaii",
                                    "UK / Ireland", "Central Europe", "Eastern Europe", "India", "China", "Korea", "Japan", "Australia East", "UTC"};
  bool known = false;
  for (size_t i = 0; i < sizeof(tzv) / sizeof(tzv[0]); i++) {
    h += option(tzv[i], tzn[i], settings.tz);
    if (String(tzv[i]) == settings.tz) known = true;
  }
  if (!known) h += option(settings.tz, settings.tz, settings.tz);
  
  h += "</select><h2>Display & Screen</h2><label>Screen Rotation (Flip)</label><select name=rot>" +
       option("0", "0 degrees", String(settings.rotation)) +
       option("1", "90 degrees", String(settings.rotation)) +
       option("2", "180 degrees", String(settings.rotation)) +
       option("3", "270 degrees", String(settings.rotation)) + "</select>";

  h += "<label>Swap Red and Blue</label><select name=swap>" +
       option("0", "Normal", String(settings.swapRB)) +
       option("1", "Swap Red & Blue", String(settings.swapRB)) + "</select>" +
       "<label>Invert Colours</label><select name=invert>" +
       option("0", "Normal", String(settings.invert)) +
       option("1", "Inverted", String(settings.invert)) + "</select>";

  h += "<h2>Slideshow</h2><label>Seconds per photo</label><input name=speed type=number min=2 max=3600 value=" + String(settings.speedSec) + ">"
       "<label>Effect</label><select name=trans>";
  static const char *const en[] = {"Cut", "Dissolve", "Blinds", "Wipe", "Mix (a different one each time)"};
  for (int i = 0; i <= TR_MIX; i++) h += option(String(i), en[i], String(settings.transition));
  
  h += "</select><label>Photo fit</label><select name=fit>" + 
       option("0", "Fill the screen height (Height 240 / Original scale)", String(settings.fit)) +
       option("1", "Whole photo (black bars, nothing cropped)", String(settings.fit)) + "</select>"
       
       "<h2>Clock</h2><label>Clock on photos</label><select name=clock>" + option("1", "On", String(settings.clock)) + option("0", "Off", String(settings.clock)) +
       "</select><label>Position</label><select name=cpos>" + 
       option("0", "Bottom left", String(settings.clockPos)) + 
       option("1", "Bottom right", String(settings.clockPos)) +
       option("2", "Top left", String(settings.clockPos)) + 
       option("3", "Top right", String(settings.clockPos)) + "</select>" +
       "<label>Time format</label><select name=c24>" +
       option("1", "24 hour", String(settings.clock24)) + option("0", "12 hour", String(settings.clock24)) + "</select>"
       "<h2>Brightness</h2><label>Maximum brightness (%)</label><input name=bright type=number min=10 max=100 value=" + String(settings.bright) + ">"
       "<label>Follow the light sensor</label><select name=auto>" + option("1", "Yes (dim in a dark room)", String(settings.autoBright)) + option("0", "No (always the maximum)", String(settings.autoBright)) + "</select>"
       "<label>Sensor reading in a dark room</label><input name=ldrd type=number min=0 max=4095 value=" + String(settings.ldrDark) + ">"
       "<label>Sensor reading in a bright room</label><input name=ldrb type=number min=0 max=4095 value=" + String(settings.ldrBright) + ">"
       "<h2>Weather (shown on the Night clock)</h2><label>City (English name only, e.g. Calgary)</label><input name=wxcity value=\"" + esc(settings.wxCity) + "\">"
       "<label>Latitude (leave empty to look the city up)</label><input name=wxlat value=\"" + (settings.wxLat != 0 ? String(settings.wxLat, 4) : String("")) + "\">"
       "<label>Longitude</label><input name=wxlon value=\"" + (settings.wxLon != 0 ? String(settings.wxLon, 4) : String("")) + "\">"
       "<small>Needs a WiFi network above. The weather is read at night, when the Night mode shows the clock.</small>"
       "<h2>Night</h2><label>At night</label><select name=night>" + option("0", "Keep showing photos", String(settings.night)) + option("1", "Dim clock only", String(settings.night)) +
       option("2", "Screen off", String(settings.night)) + "</select><label>Night starts</label><select name=ns>" + hourOptions(settings.nightStart) +
       "</select><label>Night ends</label><select name=ne>" + hourOptions(settings.nightEnd) + "</select>"
       "<button type=submit>Save</button></form>";
  return h;
}

static void handleSave() {
  auto num = [&](const char *k, long lo, long hi, long def) -> long { return server.hasArg(k) ? constrain(server.arg(k).toInt(), lo, hi) : def; };
  if (server.hasArg("ssid")) {
    const String s = server.arg("ssid"), p = server.arg("pass");
    if (s.length() < sizeof(settings.ssid) && p.length() < sizeof(settings.pass)) {
      s.toCharArray(settings.ssid, sizeof(settings.ssid));
      p.toCharArray(settings.pass, sizeof(settings.pass));
      if (settings.ssid[0]) wifiSavedAdd(settings.ssid, settings.pass);  // remembered with the others
    }
  }
  if (server.hasArg("tz") && server.arg("tz").length() < sizeof(settings.tz)) server.arg("tz").toCharArray(settings.tz, sizeof(settings.tz));
  settings.speedSec = num("speed", 2, 3600, settings.speedSec);
  settings.transition = num("trans", 0, TR_MIX, settings.transition);
  settings.fit = num("fit", 0, 1, settings.fit);
  settings.clock = num("clock", 0, 1, settings.clock);
  settings.clockPos = num("cpos", 0, 3, settings.clockPos);
  settings.clock24 = num("c24", 0, 1, settings.clock24);
  settings.rotation = num("rot", 0, 3, settings.rotation);
  settings.invert = num("invert", 0, 1, settings.invert);
  settings.swapRB = num("swap", 0, 1, settings.swapRB);
  settings.bright = num("bright", 10, 100, settings.bright);
  settings.autoBright = num("auto", 0, 1, settings.autoBright);
  settings.ldrDark = num("ldrd", 0, 4095, settings.ldrDark);
  settings.ldrBright = num("ldrb", 0, 4095, settings.ldrBright);
  settings.night = num("night", 0, NIGHT_SCREEN_OFF, settings.night);
  settings.nightStart = num("ns", 0, 23, settings.nightStart);
  settings.nightEnd = num("ne", 0, 23, settings.nightEnd);
  if (server.hasArg("wxcity")) {
    String c = server.arg("wxcity");
    c.trim();
    const String la = server.arg("wxlat"), lo = server.arg("wxlon");
    if (c.length() < sizeof(settings.wxCity)) {
      const bool changed = c != String(settings.wxCity);
      c.toCharArray(settings.wxCity, sizeof(settings.wxCity));
      if (la.length() && lo.length()) {
        settings.wxLat = la.toFloat();
        settings.wxLon = lo.toFloat();
      } else if (changed || c.length() == 0) {
        settings.wxLat = 0;   // the new city is looked up
        settings.wxLon = 0;
      }
    }
  }
  settingsSave();
  saved = true;
  server.send(200, "text/html", "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
                                "<body style='font:18px system-ui;background:#111;color:#eee;padding:24px'><h2>Saved</h2><p>The frame restarts now.</p>");
}

// Settings page in a phone's browser. Two ways in: on the home WiFi (http://<the frame's IP>) or on the
// frame's own network "CYD-Frame-Setup" (http://192.168.4.1). The server only runs while this screen is open.
void portalRun() {
  saved = false;
  wifiOff();
  gfxMessage("Web setup", "Starting...", nullptr, TFT_CYAN);
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("CYD-Frame-Setup");
  String ssids;
  const int n = WiFi.scanNetworks();
  for (int i = 0; i < n && i < 15; i++) ssids += "<option value=\"" + esc(WiFi.SSID(i)) + "\">";
  WiFi.scanDelete();

  String staIp;
  if (settings.ssid[0]) {
    gfxMessage("Web setup", "Connecting to your WiFi...", nullptr, TFT_CYAN);
    WiFi.begin(settings.ssid, settings.pass);
    for (uint32_t t = millis(); millis() - t < 12000 && WiFi.status() != WL_CONNECTED;) {
      delay(100);
      yield();
    }
    if (WiFi.status() == WL_CONNECTED) {
      staIp = WiFi.localIP().toString();
      lastIp = staIp;
    }
  }

  server.on("/", HTTP_GET, [ssids]() { server.send(200, "text/html", page(ssids)); });
  server.on("/save", HTTP_POST, handleSave);
  server.onNotFound([]() {
    server.sendHeader("Location", "http://192.168.4.1/", true);
    server.send(302, "text/plain", "");
  });
  server.begin();

  String l1 = staIp.length() ? "Same WiFi:  http://" + staIp : "Home WiFi not connected";
  gfxMessage("Web setup", l1.c_str(), "or WiFi CYD-Frame-Setup:  192.168.4.1", TFT_CYAN);
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(0x7BEF, TFT_BLACK);
  tft.drawString("Open the address in a phone browser", tft.width() / 2, 168, 2);
  tft.drawString("Touch the screen to leave", tft.width() / 2, 190, 2);

  const uint32_t t0 = millis();
  while (!saved && millis() - t0 < 600000UL) {
    server.handleClient();
    int x, y;
    if (millis() - t0 > 2500 && touchPoll(x, y) == G_TAP) break;
    delay(2);
  }
  server.stop();
  WiFi.softAPdisconnect(true);
  wifiOff();
  if (saved) {
    gfxMessage("Saved", "Restarting...", nullptr, TFT_GREEN);
    delay(900);
    ESP.restart();
  }
}
