#include <esp_system.h>
#include <time.h>
#include "gfx.h"
#include "photos.h"
#include "photo_fit.h"

// 메인 파일 전역 선언 대신 gfx.cpp의 fit 객체를 참조
extern PhotoFit fit;

String g_resetText;
int g_ldrAvg = 0;

#define LOGO_MS 2000     // how long the logo is shown alone (milliseconds)
#define QUOTE_BOOT_MS 4000  // then the quote stays on the logo this long, before the first photo
#define BOOT_SYNC_MS 45000  // WiFi scan (8 s), connect (20 s), and NTP wait (15 s)

static PhotoRef cur;
static bool haveCur = false, paused = false, inNight = false;
static uint32_t lastChange = 0, wakeUntil = 0, toastUntil = 0, lastSdTry = 0, lastLdr = 0, lastLog = 0;
static int lastClockMin = -1, lastNightMin = -1;
static uint32_t lastWxTry = 0;      // 0 = try at once
static int shownCount = 0;            // photos shown since power-on

static const char *resetText(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON: return "Power on";
    case ESP_RST_EXT: return "Reset button";
    case ESP_RST_SW: return "Restart (software)";
    case ESP_RST_PANIC: return "Crash (panic)";
    case ESP_RST_INT_WDT: return "Crash (interrupt watchdog)";
    case ESP_RST_TASK_WDT: return "Hang (task watchdog)";
    case ESP_RST_WDT: return "Hang (watchdog)";
    case ESP_RST_BROWNOUT: return "Brownout (power dip)";
    default: return "Unknown";
  }
}

static int minuteNow() {
  if (!timeValid()) return -1;
  const time_t n = time(nullptr);
  struct tm ti;
  localtime_r(&n, &ti);
  return ti.tm_hour * 60 + ti.tm_min;
}

static bool nightScheduled() {
  const int m = minuteNow();
  if (settings.night == NIGHT_OFF || m < 0) return false;
  const int h = m / 60, s = settings.nightStart, e = settings.nightEnd;
  if (s == e) return false;
  return s < e ? (h >= s && h < e) : (h >= s || h < e);
}

static uint8_t brightTarget() {
  if (inNight && settings.night == NIGHT_SCREEN_OFF) return 0;
  if (inNight && !settings.autoBright) return 12;
  if (!inNight && !settings.autoBright) return settings.bright;
  const float d = settings.ldrDark, b = settings.ldrBright;
  float t = d == b ? 1.0f : ((float)g_ldrAvg - d) / (b - d);
  if (t < 0) t = 0;
  if (t > 1) t = 1;
  // photos: 12 % (dark room) .. the Bright setting (bright room); the night clock: 8 % .. the Bright setting
  const int lo = inNight ? 8 : 12, hi = settings.bright > lo ? settings.bright : lo;
  return (uint8_t)(lo + (int)(t * (hi - lo)));
}

// Reads the light sensor (8 readings averaged, then smoothed). Also called by the Info page.
void lightUpdate() {
  const uint32_t now = millis();
  if (now - lastLdr < 100) return;
  lastLdr = now;
  long sum = 0;
  for (int i = 0; i < 8; i++) sum += analogRead(LDR_PIN);
  const int raw = sum / 8;
  g_ldrAvg = (g_ldrAvg * 3 + raw + 2) / 4;   // rounded, so small readings are followed too
}

static void lightLoop(uint32_t now) {
  lightUpdate();
  gfxBrightnessTick(brightTarget());
}

// the clock + weather are shown only in black bars of the photo (top / bottom 28 px, sides 46 px or more)
static bool barRoom() {
  return fit.vy0 >= 28 || (int)tft.height() - fit.vy1 >= 28 || fit.vx0 >= 46 || (int)tft.width() - fit.vx1 >= 46;
}

static bool quoteOn = false;   // a quote is on the screen (it goes away with the next picture, or after 20 s)
static uint32_t quoteUntil = 0;
static bool memOn = false;       // the photo on the screen is a "years ago" memory
static int memYears = 0, memDelta = 0;

static void decorate() {
  if (settings.clock && barRoom()) {
    gfxClockOverlay();
    lastClockMin = minuteNow();
  }
  if (memOn) gfxMemoryBadge(memYears, memDelta);
  if (paused) gfxPauseIcon();
  gfxDateTakenOverlay();
}

static bool showPhoto(int dir, int transition) {
  for (int tries = 0; tries < 6; tries++) {
    PhotoRef r;
    if (!(dir > 0 ? photosNext(r) : photosPrev(r))) break;
    if (gfxShowPhoto(r, transition)) {
      cur = r;
      haveCur = true;
      shownCount++;
      lastChange = millis();
      memOn = false;
      quoteOn = false;
      decorate();
      return true;
    }
    Serial.println("Photo skipped: cannot be read");
    if (dir < 0) break;
  }
  return false;
}

// Shows the "N years ago today" photo, if one is ready.
static bool showMemory(int transition) {
  PhotoRef r;
  MemInfo mi;
  if (!photosMemoryTake(r, mi)) return false;
  photosJumpTo(r);
  if (!gfxShowPhoto(r, transition)) {
    Serial.println("Memory photo: cannot be read");
    return false;
  }
  cur = r;
  haveCur = true;
  shownCount++;
  lastChange = millis();
  memOn = true;
  memYears = mi.years;
  memDelta = mi.delta;
  decorate();
  return true;
}

// Quotes: shown at the bottom of the first photo after waking from the night (at power-on it is shown on the logo).
static void showQuote() {
  static bool failed = false;   // no quote could be read once: not tried again until the next power-on (the search is slow)
  if (!settings.quote || !haveCur || failed) return;
  quoteOn = quoteDraw(0);
  if (!quoteOn) { failed = true; return; }
  quoteUntil = millis() + 20000;
  if (quoteOn) {
    gfxQuoteTop();                                        // time, date and weather above
    if (memOn) gfxMemoryBadge(memYears, memDelta, 38);    // the "years ago" badge moves under that band
  }
}

static void redraw() {
  quoteOn = false;
  if (haveCur && gfxShowPhoto(cur, TR_CUT)) decorate();
  else tft.fillScreen(TFT_BLACK);
}

static void toast(const char *text) {
  gfxToast(text);
  toastUntil = millis() + 1400;
}

static void enterNight() {
  inNight = true;
  gfxBrightnessNow(brightTarget());
  if (settings.night == NIGHT_CLOCK) {
    gfxNightClock();
    lastNightMin = minuteNow();
    lastWxTry = 0;  // the weather is read now (if it is older than 30 minutes)
  } else {
    tft.fillScreen(TFT_BLACK);
  }
}

static void leaveNight() {
  inNight = false;
  gfxBrightnessNow(0);
  photosMemoryRearm();
  if (settings.memory && photosMemoryReady() && showMemory(TR_CUT)) { showQuote(); return; }  // the first picture of the day: a memory
  if (!showPhoto(+1, TR_CUT)) redraw();
  else showQuote();
}

// The screen is cut into 3 x 3 areas:
//     left (whole height)  = previous photo        right (whole height) = next photo
//     middle top           = clock on / off         middle bottom        = next effect
//     middle centre        = pause / resume         touch anywhere for 0.7 s = settings menu
static void toggleClock() {
  settings.clock = !settings.clock;
  settingsSave();
  redraw();
  toast(settings.clock ? "Clock on" : "Clock off");
}

static void nextEffect() {
  static const char *const names[] = {"Cut", "Dissolve", "Blinds", "Wipe", "Mix"};
  settings.transition = (settings.transition + 1) % (TR_MIX + 1);
  settingsSave();
  toast(names[settings.transition]);
}

static void handleTouch(uint32_t now) {
  int x, y;
  const Gesture g = touchPoll(x, y);
  if (g == G_NONE) return;
  if (inNight) {  // any touch wakes the frame for a minute
    wakeUntil = now + 60000;
    return;
  }
  if (g == G_LONG) {
    const MenuResult r = uiMenu();
    if (r == MENU_GENERAL) uiWifiSelectMenu();
    else if (r == MENU_WIFI_DEVICE) portalRun();
    else if (r == MENU_INFO && uiInfo()) touchCalibrate();
    redraw();
    lastChange = millis();
    return;
  }
  // taps (and swipes, which do the same as before) change the photo at once, without a slow transition
  if (g == G_SWIPE_L) { showPhoto(+1, TR_CUT); return; }
  if (g == G_SWIPE_R) { if (!showPhoto(-1, TR_CUT)) toast("No earlier photo"); return; }
  if (g == G_SWIPE_U) { toggleClock(); return; }
  if (g == G_SWIPE_D) { nextEffect(); return; }
  if (g != G_TAP) return;

  const int W = tft.width(), H = tft.height();
  const int col = x < W / 3 ? 0 : (x >= W * 2 / 3 ? 2 : 1);
  const int row = y < H / 3 ? 0 : (y >= H * 2 / 3 ? 2 : 1);
  if (col == 0) {
    if (!showPhoto(-1, TR_CUT)) toast("No earlier photo");
  } else if (col == 2) {
    showPhoto(+1, TR_CUT);
  } else if (row == 0) {
    toggleClock();
  } else if (row == 2) {
    nextEffect();
  } else {
    paused = !paused;
    if (!paused) lastChange = now;
    toast(paused ? "Paused" : "Playing");
  }
}

void setup() {
  sysinfoBegin();
  Serial.begin(115200);
  g_resetText = resetText(esp_reset_reason());
  Serial.printf("\nCKPC Didimdol Frame %s - last restart: %s\n", FW_VERSION, g_resetText.c_str());

  pinMode(4, OUTPUT);  digitalWrite(4, HIGH);   
  pinMode(16, OUTPUT); digitalWrite(16, HIGH);
  pinMode(17, OUTPUT); digitalWrite(17, HIGH);
  
  pinMode(LDR_PIN, INPUT);
  analogSetPinAttenuation(LDR_PIN, ADC_11db);
  g_ldrAvg = analogRead(LDR_PIN);

  settingsLoad();
  weatherLoadSaved();
  applyTimezone();
  gfxBegin();
  if (!showLogoFile()) gfxSplash();        // logo.jpg first (text splash only if the logo cannot be drawn)
  gfxBrightnessNow(brightTarget());
  const uint32_t logoStart = millis();
  touchBegin();

  netBegin();                              // WiFi connects while the logo is on the screen
  Serial.printf("Boot: SD mount starts at %lu ms\n", (unsigned long)(millis() - logoStart));
  const bool sdOk = photosBegin();
  Serial.printf("Boot: SD mount done at %lu ms\n", (unsigned long)(millis() - logoStart));
  Serial.println(sdOk ? "SD card mounted successfully." : "SD card problem.");

  // The logo stays alone for LOGO_MS (the WiFi connects meanwhile) ...
  while (millis() - logoStart < LOGO_MS) {
    netLoop();
    yield();
    delay(20);
  }

  Serial.printf("Boot: logo done after %lu ms\n", (unsigned long)(millis() - logoStart));
  // a quote appears over the bottom of the logo (time, date and weather in a band at the top), then the first photo comes
  if (sdOk && settings.quote && quoteDraw(0)) {
    Serial.printf("Boot: quote on the screen after %lu ms\n", (unsigned long)(millis() - logoStart));
    gfxQuoteTop();
    int lastMin = -1;
    const uint32_t q0 = millis();
    uint32_t clockShownAt = 0;
    while (millis() - q0 < QUOTE_BOOT_MS ||
           (settings.ssid[0] && !timeValid() && millis() - q0 < BOOT_SYNC_MS) ||
           (clockShownAt && millis() - clockShownAt < 1500)) {
      netLoop();
      yield();
      const int mnow = timeValid() ? minuteNow() : -2;
      if (mnow != lastMin) {
        lastMin = mnow;
        gfxQuoteTop();
        if (mnow >= 0 && clockShownAt == 0) clockShownAt = millis();
      }
      delay(20);
    }
    if (timeValid()) gfxQuoteTop();
  }

  // wait for the clock (WiFi + NTP, at most ~12 s after the logo), then look for "years ago today" photos
  if (sdOk && settings.memory) {
    while (settings.ssid[0] && !timeValid() && millis() - logoStart < BOOT_SYNC_MS) {
      netLoop();
      yield();
      delay(20);
    }
    if (timeValid() && photosMemoryNeedsScan()) {
      const uint32_t scanStart = millis();
      gfxMemoryProgress(0, 0, true);
      photosMemoryRun(0);
      gfxMemoryProgress(100, (millis() - scanStart) / 1000, false);
      delay(500);
    } else if (!timeValid()) {
      gfxMessage("Memory skipped", "Clock not available", "Starting random slideshow", TFT_ORANGE);
      delay(1000);
    }
  }

  if (sdOk) {
    const bool memShown = settings.memory && photosMemoryReady() && showMemory(settings.transition);
    if (!memShown && !showPhoto(+1, settings.transition))
      gfxMessage("Cannot read photos", "Use baseline JPEG files", nullptr, TFT_ORANGE);
  } else {
    gfxMessage("No photos", "Put .jpg files in SD card", nullptr, TFT_ORANGE);
  }
  lastChange = millis();
}

void loop() {
  const uint32_t now = millis();
  netLoop();
  lightLoop(now);

  const bool wantNight = nightScheduled() && (int32_t)(now - wakeUntil) > 0;
  if (wantNight != inNight) {
    if (wantNight) enterNight();
    else leaveNight();
  }

  handleTouch(now);

  if (inNight) {
    if (settings.night == NIGHT_CLOCK && minuteNow() != lastNightMin && minuteNow() >= 0) {
      gfxNightClock();
      lastNightMin = minuteNow();
    }
    // weather: read when the night begins and then every 30 minutes (a failure is tried again after 5 minutes)
    if (settings.night == NIGHT_CLOCK && weatherConfigured() && !netBusy()) {
      const WxData &w = weatherGet();
      const bool old = !w.valid || now - w.at > 30UL * 60UL * 1000UL;
      if (old && (lastWxTry == 0 || now - lastWxTry > 300000UL)) {
        lastWxTry = now ? now : 1;
        if (weatherFetch()) {
          gfxNightClock();
          lastNightMin = minuteNow();
        }
      }
    }
    if (!touchHeld()) photosMemoryStep();  // the new day starts during the night: the folder is read then
    delay(5);
    return;
  }

  if (!photosReady() && now - lastSdTry > 5000) {
    lastSdTry = now;
    if (photosBegin()) showPhoto(+1, TR_CUT);
  }

  // Weather: read it as soon as the WiFi is there (after the first photo), then every 30 minutes
  // (a failure is tried again after 5 minutes). It is shown with the clock on photos with top / bottom bars
  // and on the night clock.
  if (weatherConfigured() && shownCount >= 1 && !netBusy() && !touchHeld() && !toastUntil) {
    const WxData &w = weatherGet();
    const bool old = !w.valid || now - w.at > 30UL * 60UL * 1000UL;
    if (old && (lastWxTry == 0 || now - lastWxTry > 300000UL)) {
      lastWxTry = now ? now : 1;
      if (weatherFetch(true) && haveCur && settings.clock && barRoom()) gfxClockOverlay();
    }
  }

  sysinfoTick();
  if (!touchHeld()) {
    photosCountStep();   // counts the photos on the SD card, a few entries per round
    photosMemoryStep();  // and looks for photos of this day in earlier years
  }  // counts the photos on the SD card, a few entries per round

  if (toastUntil && (int32_t)(now - toastUntil) > 0) {
    toastUntil = 0;
    redraw();
  }

  // the desk mascot walks by or naps for about 10 s every N minutes (Mascot Every), the quote comes back every N minutes
  // (Quote Every); both on the minute that N divides (10 -> :00, :10, :20 ...), then the photo is drawn again
  if (haveCur && !inNight && !toastUntil && !touchHeld() && timeValid()) {
    static int lastPetKey = -1, lastQuoteKey = -1;
    const time_t pn = time(nullptr);
    struct tm pt;
    localtime_r(&pn, &pt);
    const int mod = pt.tm_hour * 60 + pt.tm_min;
    const int key = pt.tm_yday * 1440 + mod;
    bool petDone = false;
    if (settings.pet && settings.petEvery > 0 && mod % settings.petEvery == 0 && key != lastPetKey) {
      lastPetKey = key;
      lastQuoteKey = key;
      petPlay(pt.tm_hour, pt.tm_min, settings.pet);
      redraw();
      lastChange = millis();
      petDone = true;
    }
    if (!petDone && settings.quote && settings.quoteEvery > 0 && mod % settings.quoteEvery == 0 && key != lastQuoteKey) {
      lastQuoteKey = key;
      if (!quoteOn && !paused) showQuote();
    }
  }

  // a "years ago today" photo as soon as it is found (the photo on the screen stays at least 2.5 s)
  if (settings.memory && !toastUntil && !paused && photosMemoryReady() && now - lastChange >= 2500) {
    showMemory(settings.transition);
    return;
  }

  if (!toastUntil && !paused && photosReady() && now - lastChange >= settings.speedSec * 1000UL) {
    if (!showPhoto(+1, settings.transition)) lastChange = millis() - settings.speedSec * 1000UL + 2000;
  }

  if (quoteOn && now > quoteUntil) redraw();  // the quote has been there long enough
  if (quoteOn) {                                  // keep the time in the top band right
    static int qMin = -1;
    const int mn = minuteNow();
    if (mn != qMin) {
      qMin = mn;
      gfxQuoteTop();
    }
  }

  if (settings.clock && haveCur && !toastUntil && !quoteOn && timeValid() && minuteNow() != lastClockMin && barRoom()) {
    gfxClockOverlay();
    lastClockMin = minuteNow();
  }

  if (now - lastLog > 60000) {
    lastLog = now;
    Serial.printf("up %us  free heap %u  light %d [dark %u / bright %u, auto %d, night %d]  brightness %u%%\n", (unsigned)(now / 1000), (unsigned)ESP.getFreeHeap(), g_ldrAvg, (unsigned)settings.ldrDark, (unsigned)settings.ldrBright, (int)settings.autoBright, (int)inNight, (unsigned)gfxBrightness());
  }
  delay(2);
}
