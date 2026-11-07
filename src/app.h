#pragma once
#include <Arduino.h>
#include <TFT_eSPI.h>

#define FW_VERSION "2.33"   // the one place for the version: shown on the logo, Info and the serial log

#define SD_CS 5
#define XPT2046_MOSI 32
#define XPT2046_MISO 39
#define XPT2046_CLK 25
#define XPT2046_CS 33
#define LDR_PIN 34

enum { TR_CUT = 0, TR_DISSOLVE, TR_BLINDS, TR_WIPE, TR_MIX };
enum { NIGHT_OFF = 0, NIGHT_CLOCK, NIGHT_SCREEN_OFF };
enum { FIT_HEIGHT = 0, FIT_WHOLE = 1 };

struct Settings {
  uint16_t speedSec = 8;
  uint8_t transition = TR_MIX;
  uint8_t fit = FIT_HEIGHT;
  bool showDateTaken = false;
  bool clock = true;
  bool clock24 = true;
  uint8_t clockPos = 3;
  uint8_t bright = 80;
  bool autoBright = true;
  uint16_t ldrDark = 400;
  uint16_t ldrBright = 1500;
  uint8_t rotation = 0;
  bool invert = false;
  bool swapRB = false;
  uint8_t night = NIGHT_OFF;
  char wxCity[32] = "";        // weather place (a label, and what is looked up when lat/lon are 0)
  float wxLat = 0, wxLon = 0;
  bool quote = true;           // a quote from quotes.txt (on the logo at power-on, after the night)
  uint8_t pet = 3;             // desk mascot: 0 off, 1 cat, 2 dog, 3 mix of all, 4 rabbit, 5 chick
  uint8_t petEvery = 60;       // desk mascot: every N minutes (10, 20 ... 60)
  uint8_t quoteEvery = 0;      // a quote again every N minutes (0 = only at power-on and after the night)
  bool memory = true;          // "N years ago today" photos (from the date in the file name)
  uint8_t memoryWindow = 2;    // 0 = today only, 1 = within 7 days, 2 = within 14 days
  bool shuffle = true;         // random order (off: the order of the files in the folder)
  uint8_t nightStart = 23;
  uint8_t nightEnd = 7;
  char tz[48] = "MDT6";   // Alberta: UTC-6 all year (no clock change since Nov 2026)
  char ssid[33] = "";
  char pass[64] = "";
};
extern Settings settings;

// weather for the Night screen (weather.cpp)
struct WxData {
  bool valid = false;
  int code = 0;          // WMO weather code
  bool day = true;       // false at night (moon instead of sun)
  float temp = 0, hi = 0, lo = 0;
  uint32_t at = 0;       // millis() when it was read
};
bool weatherConfigured();      // WiFi and a place are set
bool weatherFetch(bool cancelable = false);   // blocking, up to ~30 s (a touch cancels while it connects, if cancelable); true = new data
bool weatherPreviewFetch();                   // fetch using the existing WiFi connection without switching modes
bool weatherReverseLookup(double latitude, double longitude, char *place, size_t capacity);
const WxData &weatherGet();
const char *weatherStatus();   // what happened at the last try ("ok 3C", "WiFi not reachable", ...)
void settingsLoad();
void settingsSave();
bool settingsLoadAff(float m[6], int rot);      // touch calibration, one set per screen rotation
void settingsSaveAff(const float m[6], int rot);
void settingsClearAff();
void applyTimezone();
bool gfxQuoteTop();                   // top band for a quote: time, date, weather (false: nothing known yet)
void weatherLoadSaved();              // the last weather read (kept in flash) is shown until a new one arrives
bool quoteDraw(int bottomMargin);   // quote.cpp (the quotes): a band with a quote at the bottom of the screen
bool quoteFontAvailable();
int quoteLineHeight();
int quoteTextWidth(const char *s);
void quoteTextDraw(const char *s, int x, int yTop, uint16_t fg, uint16_t bg);
void petPlay(int hour24, int minute, int petKind);   // pet.cpp: about 10 s, a tap ends it
void gfxMemoryBadge(int years, int deltaDays, int forceY = -1);   // small time-machine icon + "3 years ago today"
void gfxDateTakenOverlay();

// WiFi networks the frame remembers (the last 6, newest first). At power-on and for the clock / weather it
// connects to the strongest one of them that is in range.
int wifiSavedCount();
bool wifiSavedFind(const char *ssid, char pass[64]);   // true if saved; the password is copied
void wifiSavedAdd(const char *ssid, const char *pass); // adds / updates, and makes it the current network
void netPickBest();                                    // sets settings.ssid / pass to the best saved network in range
extern const char *const TZ_NAMES[];   // short names for the settings menu
extern const char *const TZ_POSIX[];   // matching POSIX time zone strings
extern const int TZ_COUNT;
int tzIndex();                          // index of settings.tz in the list, or -1
void wifiOff();                         // WiFi off, network state back to idle (net.cpp)

enum Gesture { G_NONE, G_TAP, G_LONG, G_SWIPE_L, G_SWIPE_R, G_SWIPE_U, G_SWIPE_D };
void touchBegin();
void touchCalibrate();
bool touchRotationChanged();   // loads the calibration of the new rotation; false = calibrate first
Gesture touchPoll(int &x, int &y);
bool touchHeld();
void touchBackground();              // lets long jobs (drawing a photo) notice a touch

void netBegin();
void netLoop();
bool timeValid();
bool netBusy();

// System information (sysinfo.cpp): CPU load, internet speed test
void sysinfoBegin();                 // call once at start
void sysinfoTick();                  // call often; measures the CPU load once per second
int sysCpuLoad(int core);            // 0..100 percent, -1 = not measured yet
bool sysSpeedTest(bool cancelable);  // blocking, up to ~25 s; true = measured
const char *sysSpeedText();          // result / state of the speed test
bool photosCardInfo(uint64_t &bytes, int &fatBits);  // SD card size in bytes and FAT16/32
bool photosCardUsage(uint64_t &usedB, uint64_t &freeB);
bool photosCardUsageKnown();
void portalRun();
const char *netStatusText();
String getLocalIPStr();          // IP address while WiFi is connected, else ""
String netLastIp();              // the last IP address the frame had ("" if none yet)

extern TFT_eSPI tft;
extern String g_resetText;
extern int g_ldrAvg;
void lightUpdate();          // reads the light sensor (call often; it limits itself)

enum MenuResult { MENU_CLOSE, MENU_GENERAL, MENU_WIFI_DEVICE, MENU_INFO };
MenuResult uiMenu();
bool uiInfo();
void uiWifiSelectMenu();
