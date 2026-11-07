// Settings menu (long press) and status page.
#include "app.h"
#include "gfx.h"
#include "photos.h"
#include <WiFi.h>
#include <time.h>
#include <esp_chip_info.h>
#include <esp_heap_caps.h>

void netForgetWifi(const char *ssid);  // defined in net.cpp

static const uint16_t SPEEDS[] = {3, 5, 8, 12, 20, 30, 60, 300};
static const char *const EFFECT[] = {"Cut", "Dissolve", "Blinds", "Wipe", "Mix"};
static const char *const CPOS[] = {"BL", "BR", "TL", "TR"};
static const char *const NIGHTN[] = {"Off", "Clock", "Dark"};
static const char *const ROTATIONS[] = {"Flip  0", "Flip  90", "Flip  180", "Flip  270"};
static const char *const PAGE_NAMES[] = {"Photos", "Display", "More"};

#define ITEMS 24
#define PAGES 3
#define PER_PAGE 12
#define BTN_PAGE 100
#define BTN_CLOSE 101
static const int8_t LAYOUT[PAGES][PER_PAGE] = {
  {0, 1, 2, 7, 16, 22, 21, -1, -1, -1, -1, -1},
  {3, 4, 5, 6, 11, 8, 10, 9, -1, -1, -1, -1},
  {17, 19, 18, 20, 12, 13, 14, 15, 23, -1, -1, -1},
};
static int menuPage = 0;

static void itemLabel(int i, char *b, size_t n) {
  switch (i) {
    case 0: snprintf(b, n, "Speed  %us", (unsigned)settings.speedSec); break;
    case 1: snprintf(b, n, "Effect  %s", EFFECT[settings.transition]); break;
    case 2: snprintf(b, n, "Fit  %s", settings.fit == FIT_WHOLE ? "Whole" : "Height"); break;
    case 3:
      if (settings.clock) snprintf(b, n, "Clock  %s", CPOS[settings.clockPos & 3]);
      else snprintf(b, n, "Clock  off");
      break;
    case 4: snprintf(b, n, "Time  %s", settings.clock24 ? "24h" : "12h"); break;
    case 5: snprintf(b, n, "Light Sensor  %s", settings.autoBright ? "Auto" : "Manual"); break;
    case 6: snprintf(b, n, "Bright  %u%%", (unsigned)settings.bright); break;
    case 7: snprintf(b, n, "Shuffle  %s", settings.shuffle ? "On" : "Off"); break;
    case 8: snprintf(b, n, "Sleep  %02u:00", (unsigned)settings.nightStart); break;
    case 9: snprintf(b, n, "%s", ROTATIONS[settings.rotation & 3]); break;
    case 10: snprintf(b, n, "Wake  %02u:00", (unsigned)settings.nightEnd); break;
    case 11: snprintf(b, n, "Night  %s", NIGHTN[settings.night]); break;
    case 12: snprintf(b, n, "Zone  %s", tzIndex() >= 0 ? TZ_NAMES[tzIndex()] : "custom"); break;
    case 13: snprintf(b, n, "WiFi setup"); break;
    case 14: snprintf(b, n, "Web setup"); break;
    case 15: snprintf(b, n, "Info"); break;
    case 16: snprintf(b, n, "Memory  %s", settings.memory ? "On" : "Off"); break;
    case 18: snprintf(b, n, "Quote  %s", settings.quote ? "On" : "Off"); break;
    case 17: { static const char *const PN[] = {"Off", "Cat", "Dog", "Mix", "Rabbit", "Chick"}; snprintf(b, n, "Desk Mascot  %s", PN[settings.pet % 6]); break; }
    case 19: snprintf(b, n, "Mascot Every  %um", (unsigned)settings.petEvery); break;
    case 20:
      if (settings.quoteEvery) snprintf(b, n, "Quote Every  %um", (unsigned)settings.quoteEvery);
      else snprintf(b, n, "Quote Every  Off");
      break;
    case 21: snprintf(b, n, "Date taken  %s", settings.showDateTaken ? "On" : "Off"); break;
    case 22: { static const char *const MW[] = {"Today", "1 week", "2 weeks"}; snprintf(b, n, "Range  %s", MW[settings.memoryWindow <= 2 ? settings.memoryWindow : 2]); break; }
    case 23: snprintf(b, n, "Test pet"); break;
    default: b[0] = 0; break;
  }
}

static void itemRect(int slot, int &x, int &y, int &w, int &h) {
  w = tft.width() / 2 - 6;
  h = 34;
  x = 4 + (slot & 1) * (w + 4);
  y = 22 + (slot >> 1) * (h + 3);
}

static void barRect(int which, int &x, int &y, int &w, int &h) {
  w = tft.width() / 2 - 6;
  h = 36;
  x = 4 + which * (w + 4);
  y = tft.height() - h - 6;
}

static int slotOf(int i) {
  for (int s = 0; s < PER_PAGE; s++)
    if (LAYOUT[menuPage][s] == i) return s;
  return -1;
}

static void drawItem(int i) {
  const int slot = slotOf(i);
  if (slot < 0 || i >= ITEMS) return;
  int x, y, w, h;
  itemRect(slot, x, y, w, h);
  char b[32];
  itemLabel(i, b, sizeof(b));
  const uint16_t bg = (i >= 13 && i <= 15) ? 0x0210 : 0x2124;
  tft.fillRoundRect(x, y, w, h, 7, bg);
  const char *val = strstr(b, "  ");
  if (val) {
    char nm[24];
    const size_t nl = min((size_t)(val - b), sizeof(nm) - 1);
    memcpy(nm, b, nl);
    nm[nl] = 0;
    val += 2;
    const int nw = tft.textWidth(nm, 2), vw = tft.textWidth(val, 2), total = nw + 8 + vw;
    const int x0 = x + w / 2 - total / 2;
    tft.setTextDatum(ML_DATUM);
    tft.setTextColor(TFT_WHITE, bg);
    tft.drawString(nm, x0, y + h / 2 + 1, 2);
    tft.setTextColor(TFT_RED, bg);
    tft.drawString(val, x0 + nw + 8, y + h / 2 + 1, 2);
    tft.setTextDatum(MC_DATUM);
  } else {
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(TFT_WHITE, bg);
    tft.drawString(b, x + w / 2, y + h / 2 + 1, 2);
  }
  if (i == 8 || i == 10 || i == 12) {
    tft.setTextColor(0xBDF7, bg);
    tft.drawString("<", x + 9, y + h / 2 + 1, 2);
    tft.drawString(">", x + w - 9, y + h / 2 + 1, 2);
  }
}

static void drawBar() {
  int x, y, w, h;
  char b[24];
  barRect(0, x, y, w, h);
  tft.fillRoundRect(x, y, w, h, 8, 0x2124);
  snprintf(b, sizeof(b), "Next: %s", PAGE_NAMES[(menuPage + 1) % PAGES]);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(TFT_WHITE, 0x2124);
  tft.drawString(b, x + w / 2, y + h / 2 + 1, 2);
  barRect(1, x, y, w, h);
  tft.fillRoundRect(x, y, w, h, 8, 0x0320);
  tft.setTextColor(TFT_WHITE, 0x0320);
  tft.drawString("Close", x + w / 2, y + h / 2 + 1, 2);
}

static void drawMenu() {
  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  char title[24];
  snprintf(title, sizeof(title), "%s  (%d/%d)", PAGE_NAMES[menuPage], menuPage + 1, PAGES);
  tft.drawString(title, tft.width() / 2, 3, 2);
  for (int s = 0; s < PER_PAGE; s++)
    if (LAYOUT[menuPage][s] >= 0) drawItem(LAYOUT[menuPage][s]);
  drawBar();
}

template <typename T, size_t N>
static T nextIn(const T (&list)[N], T cur) {
  for (size_t i = 0; i < N; i++)
    if (list[i] > cur) return list[i];
  return list[0];
}

static int hitTest(int tx, int ty, bool &leftHalf) {
  for (int k = 0; k < 2; k++) {
    int x, y, w, h;
    barRect(k, x, y, w, h);
    if (tx >= x && tx < x + w && ty >= y && ty < y + h) return k == 0 ? BTN_PAGE : BTN_CLOSE;
  }
  for (int s = 0; s < PER_PAGE; s++) {
    int x, y, w, h;
    itemRect(s, x, y, w, h);
    const int i = LAYOUT[menuPage][s];
    if (i >= 0 && i < ITEMS && tx >= x && tx < x + w && ty >= y && ty < y + h) {
      leftHalf = tx < x + w / 2;
      return i;
    }
  }
  return -1;
}

MenuResult uiMenu() {
  menuPage = 0;
  drawMenu();
  uint32_t last = millis();
  MenuResult res = MENU_CLOSE;
  while (millis() - last < 40000) {
    gfxBrightnessTick(settings.bright > 40 ? settings.bright : 40);
    int tx, ty;
    const Gesture gesture = touchPoll(tx, ty);
    if (gesture == G_SWIPE_L || gesture == G_SWIPE_R) {
      menuPage = (menuPage + (gesture == G_SWIPE_L ? 1 : PAGES - 1)) % PAGES;
      last = millis();
      drawMenu();
      continue;
    }
    if (gesture != G_TAP) {
      delay(5);
      continue;
    }
    last = millis();
    bool leftHalf = false;
    const int hit = hitTest(tx, ty, leftHalf);
    if (hit < 0) continue;
    switch (hit) {
      case BTN_PAGE:
        menuPage = (menuPage + 1) % PAGES;
        drawMenu();
        continue;
      case BTN_CLOSE: goto done;
      case 0: settings.speedSec = nextIn(SPEEDS, settings.speedSec); break;
      case 1: settings.transition = (settings.transition + 1) % (TR_MIX + 1); break;
      case 2: settings.fit = settings.fit == FIT_WHOLE ? FIT_HEIGHT : FIT_WHOLE; break;
      case 3:
        if (!settings.clock) { settings.clock = true; settings.clockPos = 0; }
        else if (settings.clockPos < 3) settings.clockPos++;
        else settings.clock = false;
        break;
      case 4: settings.clock24 = !settings.clock24; break;
      case 5: settings.autoBright = !settings.autoBright; break;
      case 6: settings.bright = settings.bright >= 100 ? 20 : (settings.bright / 20 + 1) * 20; break;
      case 7: settings.shuffle = !settings.shuffle; break;
      case 9:
        settings.rotation = (settings.rotation + 1) % 4;
        gfxApplyRotation();
        gfxApplyColor();
        if (!touchRotationChanged()) touchCalibrate();
        drawMenu();
        continue;
      case 8: settings.nightStart = (settings.nightStart + (leftHalf ? 23 : 1)) % 24; break;
      case 10: settings.nightEnd = (settings.nightEnd + (leftHalf ? 23 : 1)) % 24; break;
      case 11: settings.night = (settings.night + 1) % 3; break;
      case 12: {
        const int cur = tzIndex() < 0 ? 0 : tzIndex();
        const int nx = (cur + (leftHalf ? TZ_COUNT - 1 : 1)) % TZ_COUNT;
        strncpy(settings.tz, TZ_POSIX[nx], sizeof(settings.tz) - 1);
        settings.tz[sizeof(settings.tz) - 1] = 0;
        applyTimezone();
        break;
      }
      case 13: res = MENU_GENERAL; goto done;
      case 14: res = MENU_WIFI_DEVICE; goto done;
      case 15: res = MENU_INFO; goto done;
      case 16: settings.memory = !settings.memory; break;
      case 17: settings.pet = (settings.pet + 1) % 6; break;
      case 18: settings.quote = !settings.quote; break;
      case 19: settings.petEvery = settings.petEvery >= 60 ? 10 : settings.petEvery + 10; break;
      case 20: settings.quoteEvery = settings.quoteEvery >= 60 ? 0 : (settings.quoteEvery == 0 ? 10 : settings.quoteEvery + 10); break;
      case 21: settings.showDateTaken = !settings.showDateTaken; break;
      case 22: settings.memoryWindow = (settings.memoryWindow + 1) % 3; break;
      case 23: {
        struct tm now = {};
        if (timeValid()) {
          const time_t stamp = time(nullptr);
          localtime_r(&stamp, &now);
        }
        petPlay(now.tm_hour, now.tm_min, settings.pet);
        last = millis();
        drawMenu();
        continue;
      }
      default: break;
    }
    drawItem(hit);
  }
done:
  settingsSave();
  return res;
}

static char infoPrev[16][96];
static uint16_t infoPrevCol[16];
static void infoCacheClear() {
  memset(infoPrev, 0, sizeof(infoPrev));
}

static void infoLines(int y0) {
  const int W = tft.width();
  char b[80];
  String ip = getLocalIPStr();
  if (ip.length() == 0) ip = netLastIp();
  const int cnt = photosCount();
  int y = y0, li = 0;
  auto line = [&](uint16_t color) {
    if (strcmp(infoPrev[li], b) != 0 || infoPrevCol[li] != color) {
      tft.fillRect(0, y, W, 16, TFT_BLACK);
      tft.setTextColor(color, TFT_BLACK);
      tft.drawString(b, 8, y, 2);
      strncpy(infoPrev[li], b, 95);
      infoPrevCol[li] = color;
    }
    li++;
    y += 16;
  };
  snprintf(b, sizeof(b), "Restart: %.30s", g_resetText.c_str());
  line(TFT_WHITE);
  if (cnt >= 0) snprintf(b, sizeof(b), "SD card: %d photos", cnt);
  else snprintf(b, sizeof(b), "SD card: counting... %d%%", photosCountPercent());
  line(TFT_WHITE);
  if (settings.shuffle) snprintf(b, sizeof(b), "Shuffle: %d%% of this round shown", photosShufflePercent());
  else snprintf(b, sizeof(b), "Shuffle: off (folder order)");
  line(TFT_WHITE);
  snprintf(b, sizeof(b), "IP: %s", ip.length() ? ip.c_str() : "not connected yet");
  line(TFT_GREEN);
  snprintf(b, sizeof(b), "Weather: %.30s", weatherStatus());
  line(0x7BEF);
  snprintf(b, sizeof(b), "WiFi: %.34s", netStatusText());
  line(TFT_WHITE);
  snprintf(b, sizeof(b), "Light %d [dark %u / bright %u] Screen %u%%", g_ldrAvg, (unsigned)settings.ldrDark, (unsigned)settings.ldrBright, (unsigned)gfxBrightness());
  line(TFT_WHITE);
  snprintf(b, sizeof(b), "Photo: %.34s", photosLastName());
  line(TFT_WHITE);
  snprintf(b, sizeof(b), "Free memory: %u KB", (unsigned)(ESP.getFreeHeap() / 1024));
  line(TFT_WHITE);
}

static void uiLightCal() {
  const int W = tft.width(), H = tft.height();
  const int gap = 6, bw = (W - 4 * gap) / 3, bh = 40, by = H - bh - 6;
  static const char *const names[3] = {"Set DARK", "Set BRIGHT", "Back"};
  static const uint16_t cols[3] = {0x0010, 0x6B40, 0x0320};
  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  tft.drawString("Light sensor", 8, 4, 4);
  tft.setTextColor(0xBDF7, TFT_BLACK);
  tft.drawString("Light Auto: the darker the room, the", 8, 36, 2);
  tft.drawString("dimmer the screen (not below 12%).", 8, 52, 2);
  tft.drawString("Put the room as DARK as you want, tap", 8, 76, 2);
  tft.drawString("Set DARK. Then lights ON, Set BRIGHT.", 8, 92, 2);
  tft.setTextDatum(MC_DATUM);
  for (int k = 0; k < 3; k++) {
    const int x = gap + k * (bw + gap);
    tft.fillRoundRect(x, by, bw, bh, 8, cols[k]);
    tft.setTextColor(TFT_WHITE, cols[k]);
    tft.drawString(names[k], x + bw / 2, by + bh / 2 + 1, 2);
  }
  uint32_t lastDraw = 0, start = millis();
  while (millis() - start < 60000) {
    lightUpdate();
    if (millis() - lastDraw > 300) {
      lastDraw = millis();
      char b[64];
      tft.fillRect(0, 116, W, 60, TFT_BLACK);
      tft.setTextDatum(TL_DATUM);
      tft.setTextColor(TFT_WHITE, TFT_BLACK);
      snprintf(b, sizeof(b), "Now %d", g_ldrAvg);
      tft.drawString(b, 8, 118, 4);
      tft.setTextColor(0xBDF7, TFT_BLACK);
      snprintf(b, sizeof(b), "dark = %u   bright = %u   screen %u%%", (unsigned)settings.ldrDark, (unsigned)settings.ldrBright, (unsigned)gfxBrightness());
      tft.drawString(b, 8, 150, 2);
    }
    int tx, ty;
    if (touchPoll(tx, ty) == G_TAP && ty >= by - 8) {
      start = millis();
      const int k = constrain((tx - gap / 2) / (bw + gap), 0, 2);
      if (k == 2) return;
      if (k == 0) settings.ldrDark = (uint16_t)g_ldrAvg;
      else settings.ldrBright = (uint16_t)g_ldrAvg;
      settingsSave();
      lastDraw = 0;
    }
    delay(5);
  }
}

static void infoLines2(int y0) {
  const int W = tft.width();
  char b[96];
  int y = y0, li = 0;
  auto line = [&](uint16_t color) {
    if (strcmp(infoPrev[li], b) != 0 || infoPrevCol[li] != color) {
      tft.fillRect(0, y, W, 16, TFT_BLACK);
      tft.setTextColor(color, TFT_BLACK);
      tft.drawString(b, 8, y, 2);
      strncpy(infoPrev[li], b, 95);
      infoPrevCol[li] = color;
    }
    li++;
    y += 16;
  };
  static bool once = false;
  static uint32_t flashSize, sketch, slowAt = 0;
  static unsigned handles = 0, tasks = 0;
  static esp_chip_info_t ci;
  if (!once) {
    once = true;
    esp_chip_info(&ci);
    flashSize = ESP.getFlashChipSize();
    sketch = ESP.getSketchSize();
  }
  if (millis() - slowAt > 2000 || slowAt == 0) {
    slowAt = millis();
    multi_heap_info_t hi;
    heap_caps_get_info(&hi, MALLOC_CAP_8BIT);
    handles = (unsigned)hi.allocated_blocks;
    tasks = (unsigned)uxTaskGetNumberOfTasks();
  }
  snprintf(b, sizeof(b), "CPU: %s rev %d, %d cores, %d MHz", ESP.getChipModel(), (int)ESP.getChipRevision(), (int)ci.cores, (int)getCpuFrequencyMhz());
  line(TFT_WHITE);
  char l0[8], l1[8];
  const int a0 = sysCpuLoad(0), a1 = sysCpuLoad(1);
  if (a0 >= 0) snprintf(l0, sizeof(l0), "%d%%", a0); else snprintf(l0, sizeof(l0), "--");
  if (a1 >= 0) snprintf(l1, sizeof(l1), "%d%%", a1); else snprintf(l1, sizeof(l1), "--");
  snprintf(b, sizeof(b), "CPU load: core0 %s   core1 %s", l0, l1);
  line(TFT_YELLOW);
  const uint32_t s = millis() / 1000UL;
  snprintf(b, sizeof(b), "Uptime %lud %02lu:%02lu:%02lu   Chip %.0f C", (unsigned long)(s / 86400), (unsigned long)(s / 3600 % 24),
           (unsigned long)(s / 60 % 60), (unsigned long)(s % 60), (double)temperatureRead());
  line(TFT_WHITE);
  snprintf(b, sizeof(b), "Processes 1   Threads %u   Handles %u", tasks, handles);
  line(TFT_WHITE);
  const uint32_t tot = ESP.getHeapSize(), fre = ESP.getFreeHeap();
  snprintf(b, sizeof(b), "RAM %u / %u KB (%u%%)   free %u KB", (unsigned)((tot - fre) / 1024), (unsigned)(tot / 1024),
           (unsigned)((tot - fre) * 100UL / (tot ? tot : 1)), (unsigned)(fre / 1024));
  line(TFT_CYAN);
  snprintf(b, sizeof(b), "Flash %u MB   Program %u KB (%u%%)", (unsigned)(flashSize / 1048576UL), (unsigned)(sketch / 1024), (unsigned)(sketch * 100ULL / (flashSize ? flashSize : 1)));
  line(TFT_WHITE);
  uint64_t bytes;
  int fat;
  if (photosCardInfo(bytes, fat)) {
    snprintf(b, sizeof(b), "SD card %.1f GB   FAT%d", (double)bytes / 1e9, fat);
    line(TFT_WHITE);
    snprintf(b, sizeof(b), "SD card usage: ready");
    line(TFT_WHITE);
  } else {
    snprintf(b, sizeof(b), "SD card: not found");
    line(TFT_WHITE);
    b[0] = 0;
    line(TFT_WHITE);
  }
  if (WiFi.status() == WL_CONNECTED) snprintf(b, sizeof(b), "WiFi %d dBm  ch %d  %.16s", (int)WiFi.RSSI(), (int)WiFi.channel(), WiFi.SSID().c_str());
  else snprintf(b, sizeof(b), "WiFi: off (on when needed)");
  line(TFT_WHITE);
  snprintf(b, sizeof(b), "Net %.38s", sysSpeedText());
  line(TFT_GREEN);
}

bool uiInfo() {
  const int W = tft.width(), H = tft.height();
  int page = 0;
  bool redraw = true;
  const int gap = 6, bh = 36, by = H - bh - 6;
  uint32_t lastDraw = 0;
  uint32_t start = millis();
  while (millis() - start < 60000) {
    const int nb = 4;
    const int bw = (W - (nb + 1) * gap) / nb;
    if (redraw) {
      redraw = false;
      tft.fillScreen(TFT_BLACK);
      tft.setTextDatum(TL_DATUM);
      if (page == 0) {
        tft.setTextColor(TFT_CYAN, TFT_BLACK);
        tft.drawString("CKPC Didimdole", 8, 2, 4);
        tft.setTextColor(0xBDF7, TFT_BLACK);
        tft.drawString("Photo frame  v" FW_VERSION "   (1/2)", 8, 28, 2);
      } else {
        tft.setTextColor(TFT_CYAN, TFT_BLACK);
        tft.drawString("System  (2/2)", 8, 3, 2);
      }
      static const char *const n1[4] = {"Touch", "Weather", "Page 2", "Back"};
      static const uint16_t c1[4] = {0x0210, 0x4A40, 0x2104, 0x0320};
      static const char *const n2[4] = {"Speed", "Light", "Page 1", "Back"};
      static const uint16_t c2[4] = {0x4A40, 0x0210, 0x2104, 0x0320};
      tft.setTextDatum(MC_DATUM);
      for (int k = 0; k < nb; k++) {
        const int x = gap + k * (bw + gap);
        const uint16_t col = page == 0 ? c1[k] : c2[k];
        tft.fillRoundRect(x, by, bw, bh, 8, col);
        tft.setTextColor(TFT_WHITE, col);
        tft.drawString(page == 0 ? n1[k] : n2[k], x + bw / 2, by + bh / 2 + 1, 2);
      }
      tft.setTextDatum(TL_DATUM);
      lastDraw = 0;
      infoCacheClear();
    }
    lightUpdate();
    photosCountStep();
    sysinfoTick();
    if (millis() - lastDraw > 500) {
      lastDraw = millis();
      tft.setTextDatum(TL_DATUM);
      if (page == 0) infoLines(46);
      else infoLines2(22);
    }
    int tx, ty;
    if (touchPoll(tx, ty) == G_TAP && ty >= by - 8) {
      start = millis();
      const int k = constrain((tx - gap / 2) / (bw + gap), 0, nb - 1);
      if (page == 0) {
        if (k == 0) return true;
        if (k == 3) return false;
        if (k == 2) { page = 1; redraw = true; continue; }
        tft.setTextDatum(TL_DATUM);
        tft.fillRect(0, 46 + 16 * 4, W, 16, TFT_BLACK);
        tft.setTextColor(TFT_YELLOW, TFT_BLACK);
        tft.drawString("Weather: reading... (touch = cancel)", 8, 46 + 16 * 4, 2);
        weatherFetch(true);
        infoCacheClear();
        lastDraw = 0;
      } else {
        if (k == 3) return false;
        if (k == 2) { page = 0; redraw = true; continue; }
        if (k == 1) { uiLightCal(); redraw = true; start = millis(); continue; }
        tft.setTextDatum(TL_DATUM);
        tft.fillRect(0, 22 + 16 * 9, W, 16, TFT_BLACK);
        tft.setTextColor(TFT_YELLOW, TFT_BLACK);
        tft.drawString("Net: testing... (touch = cancel)", 8, 22 + 16 * 9, 2);
        sysSpeedTest(true);
        infoCacheClear();
        lastDraw = 0;
      }
    }
    delay(5);
  }
  return false;
}

// 비밀번호 입력 화면 (BACK 버튼 포함)
static bool uiEnterPassword(const char* ssid, char* passBuf, size_t maxLen) {
  passBuf[0] = '\0';
  int len = 0;
  const char* r0 = "1234567890";
  const char* r1 = "qwertyuiop";
  const char* r2 = "asdfghjkl-";
  const char* r3 = "zxcvbnm";
  int kw = tft.width() / 10;
  int kw3 = tft.width() / 9;
  bool redrawNeeded = true;
  uint32_t lastTouchTime = millis();

  while (true) {
    if (redrawNeeded) {
      tft.fillScreen(TFT_BLACK);
      tft.setTextDatum(TC_DATUM);
      tft.setTextColor(TFT_CYAN, TFT_BLACK);
      tft.drawString("Enter WiFi Password", tft.width() / 2, 5, 2);
      tft.setTextColor(TFT_WHITE, TFT_BLACK);
      char displayStr[64];
      snprintf(displayStr, sizeof(displayStr), "SSID: %s", ssid);
      tft.drawString(displayStr, tft.width() / 2, 23, 1);
      tft.drawRect(10, 38, tft.width() - 20, 26, 0x39E7);
      char maskedPass[33];
      int pLen = strlen(passBuf);
      for(int i = 0; i < pLen && i < 30; i++) maskedPass[i] = '*';
      maskedPass[pLen < 30 ? pLen : 30] = '\0';
      tft.drawString(maskedPass, tft.width() / 2, 43, 2);

      for(int i=0; i<10; i++) {
        int kx = i * kw + 1;
        tft.fillRoundRect(kx, 70, kw - 2, 32, 4, 0x1863);
        tft.drawRoundRect(kx, 70, kw - 2, 32, 4, TFT_WHITE);
        char l[2] = {r0[i], '\0'};
        tft.drawString(l, kx + kw/2, 78, 2);
      }
      for(int i=0; i<10; i++) {
        int kx = i * kw + 1;
        tft.fillRoundRect(kx, 106, kw - 2, 32, 4, 0x1863);
        tft.drawRoundRect(kx, 106, kw - 2, 32, 4, TFT_WHITE);
        char l[2] = {r1[i], '\0'};
        tft.drawString(l, kx + kw/2, 114, 2);
      }
      for(int i=0; i<10; i++) {
        int kx = i * kw + 1;
        tft.fillRoundRect(kx, 142, kw - 2, 32, 4, 0x1863);
        tft.drawRoundRect(kx, 142, kw - 2, 32, 4, TFT_WHITE);
        char l[2] = {r2[i], '\0'};
        tft.drawString(l, kx + kw/2, 150, 2);
      }
      for(int i=0; i<7; i++) {
        int kx = i * kw3 + 1;
        tft.fillRoundRect(kx, 178, kw3 - 2, 32, 4, 0x1863);
        tft.drawRoundRect(kx, 178, kw3 - 2, 32, 4, TFT_WHITE);
        char l[2] = {r3[i], '\0'};
        tft.drawString(l, kx + kw3/2, 186, 2);
      }
      int delX = 7 * kw3 + 1;
      int delW = kw3 * 2 - 2;
      tft.fillRoundRect(delX, 178, delW, 32, 4, 0xA000);
      tft.drawRoundRect(delX, 178, delW, 32, 4, TFT_WHITE);
      tft.drawString("DEL", delX + delW/2, 186, 2);

      int btnW = (tft.width() - 24) / 2;
      tft.fillRoundRect(10, 212, btnW, 26, 4, 0x528A);
      tft.drawRoundRect(10, 212, btnW, 26, 4, TFT_WHITE);
      tft.drawString("BACK", 10 + btnW/2, 218, 2);

      tft.fillRoundRect(14 + btnW, 212, btnW, 26, 4, 0x03E0);
      tft.drawRoundRect(14 + btnW, 212, btnW, 26, 4, TFT_WHITE);
      tft.drawString("CONNECT", 14 + btnW + btnW/2, 218, 2);

      redrawNeeded = false;
    }

    int x, y;
    Gesture g = touchPoll(x, y);
    if (g != G_NONE) {
      lastTouchTime = millis();
      if (g == G_TAP) {
        if (y >= 70 && y < 102) {
          int i = x / kw;
          if (i >= 0 && i < 10 && len < (int)maxLen - 1) {
            passBuf[len++] = r0[i];
            passBuf[len] = '\0';
            redrawNeeded = true;
          }
        } else if (y >= 106 && y < 138) {
          int i = x / kw;
          if (i >= 0 && i < 10 && len < (int)maxLen - 1) {
            passBuf[len++] = r1[i];
            passBuf[len] = '\0';
            redrawNeeded = true;
          }
        } else if (y >= 142 && y < 174) {
          int i = x / kw;
          if (i >= 0 && i < 10 && len < (int)maxLen - 1) {
            passBuf[len++] = r2[i];
            passBuf[len] = '\0';
            redrawNeeded = true;
          }
        } else if (y >= 178 && y < 210) {
          if (x < 7 * kw3) {
            int i = x / kw3;
            if (i >= 0 && i < 7 && len < (int)maxLen - 1) {
              passBuf[len++] = r3[i];
              passBuf[len] = '\0';
              redrawNeeded = true;
            }
          } else {
            if (len > 0) {
              len--;
              passBuf[len] = '\0';
              redrawNeeded = true;
            }
          }
        } else if (y >= 212 && y <= 238) {
          int btnW = (tft.width() - 24) / 2;
          if (x < 10 + btnW) {
            return false;
          } else {
            return true;
          }
        }
      }
    }

    if (millis() - lastTouchTime > 30000) {
      return false;
    }
    delay(20);
  }
}

static bool uiTryConnect(const char *ssid, const char *pass) {
  gfxMessage("Connecting...", ssid, "Touch screen to cancel", TFT_CYAN);
  WiFi.disconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.setTxPower(WIFI_POWER_11dBm);
  WiFi.begin(ssid, pass);
  const uint32_t t0 = millis();
  while (millis() - t0 < 12000) {
    const wl_status_t st = WiFi.status();
    if (st == WL_CONNECTED) return true;
    if (millis() - t0 > 1500) {
      int x, y;
      if (st == WL_CONNECT_FAILED || touchPoll(x, y) == G_TAP) return false;
    }
    delay(100);
    yield();
  }
  return false;
}

static void uiWifiConnected(const char *ssid) {
  const int W = tft.width();
  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.drawString("WiFi connected", W / 2, 4, 4);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  char b[80];
  int y = 36;
  auto line = [&]() {
    tft.drawString(b, 8, y, 2);
    y += 18;
  };
  snprintf(b, sizeof(b), "Network:  %.28s", ssid);                          line();
  snprintf(b, sizeof(b), "IP address:  %s", WiFi.localIP().toString().c_str());      line();
  snprintf(b, sizeof(b), "Gateway:  %s", WiFi.gatewayIP().toString().c_str());       line();
  snprintf(b, sizeof(b), "Subnet:  %s", WiFi.subnetMask().toString().c_str());       line();
  snprintf(b, sizeof(b), "DNS:  %s", WiFi.dnsIP().toString().c_str());               line();
  snprintf(b, sizeof(b), "Signal:  %d dBm    Channel:  %d", (int)WiFi.RSSI(), (int)WiFi.channel());  line();
  snprintf(b, sizeof(b), "MAC:  %s", WiFi.macAddress().c_str());                      line();
  tft.setTextColor(0x7BEF, TFT_BLACK);
  snprintf(b, sizeof(b), "Web settings: Settings > Web setup");                      line();
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.drawString("Saved. Restarting... (touch = now)", W / 2, tft.height() - 12, 2);
  const uint32_t t0 = millis();
  while (millis() - t0 < 9000) {
    int x, yy;
    if (millis() - t0 > 1500 && touchPoll(x, yy) == G_TAP) break;
    delay(20);
  }
}

// 와이파이 선택 목록 화면 (Forget 및 저장 연동 완벽 수정 버전)
void uiWifiSelectMenu() {
  wifiOff();
  gfxMessage("WiFi Setup", "Scanning networks...", nullptr, TFT_CYAN);
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  
  int n = WiFi.scanNetworks(false, false, false, 300); 
  
  static String names[16];
  static bool isOpen[16], isActuallySaved[16];
  if (n > 16) n = 16;
  for (int i = 0; i < n; i++) {
    char pw[64] = "";
    names[i] = WiFi.SSID(i);
    isOpen[i] = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
    bool found = wifiSavedFind(names[i].c_str(), pw);
    isActuallySaved[i] = found && (pw[0] != '\0') && (strcmp(pw, "\"\"") != 0);
  }
  WiFi.scanDelete();

  if (n <= 0) {
    gfxMessage("WiFi Setup", "No networks found.", "Returning...", TFT_ORANGE);
    delay(2000);
    wifiOff();
    return;
  }

  int selectedIdx = 0;
  uint32_t lastTouch = millis();
  bool redrawNeeded = true;
  int lastSelectedIdx = -1;

  while (true) {
    if (redrawNeeded || selectedIdx != lastSelectedIdx) {
      tft.fillScreen(TFT_BLACK);
      tft.setTextDatum(TC_DATUM);
      tft.setTextColor(TFT_CYAN, TFT_BLACK);
      tft.drawString("Select WiFi Network", tft.width() / 2, 10, 2);

      int boxW = tft.width() - 40; 

      for (int i = 0; i < 4 && (selectedIdx + i) < n; i++) {
        int idx = selectedIdx + i;
        const String &ssidStr = names[idx];
        int yPos = 45 + i * 40;

        tft.fillRoundRect(20, yPos, boxW, 35, 6, 0x1863);
        tft.setTextColor(TFT_WHITE, 0x1863);
        tft.setTextDatum(ML_DATUM);
        tft.drawString(ssidStr.c_str(), 32, yPos + 17, 2);

        bool isCurrentActiveSSID = (settings.ssid[0] != '\0') && (strcmp(ssidStr.c_str(), settings.ssid) == 0);
        bool showForget = isCurrentActiveSSID || isActuallySaved[idx];

        if (showForget) {
          int btnW = 55;
          int btnH = 25;
          int btnX = 20 + boxW - btnW - 5;
          int btnY = yPos + 5;
          
          tft.fillRoundRect(btnX, btnY, btnW, btnH, 4, 0x8000);
          tft.setTextColor(TFT_WHITE, 0x8000);
          tft.setTextDatum(MC_DATUM);
          tft.drawString("Forget", btnX + btnW / 2, btnY + btnH / 2 + 1, 1);
        } else if (isActuallySaved[idx]) {
          tft.setTextDatum(TR_DATUM);
          tft.setTextColor(TFT_GREEN, 0x1863);
          tft.drawString("saved", tft.width() - 26, yPos + 22, 1);
        } else if (isOpen[idx]) {
          tft.setTextDatum(TR_DATUM);
          tft.setTextColor(TFT_YELLOW, 0x1863);
          tft.drawString("open", tft.width() - 26, yPos + 22, 1);
        }
      }

      tft.setTextDatum(TC_DATUM);
      tft.setTextColor(0x7BEF, TFT_BLACK);
      tft.drawString("Bottom tap: Next page", tft.width() / 2, 215, 1);

      lastSelectedIdx = selectedIdx;
      redrawNeeded = false;
    }

    int x, y;
    Gesture g = touchPoll(x, y);
    if (g != G_NONE) {
      lastTouch = millis();
      if (g == G_TAP) {
        if (y > 200) {
          selectedIdx = (selectedIdx + 4) % n;
          redrawNeeded = true;
        } else {
          int clicked = (y - 45) / 40;
          if (clicked >= 0 && clicked < 4 && (selectedIdx + clicked) < n) {
            const int idx = selectedIdx + clicked;
            const String chosenSSID = names[idx];
            int boxW = tft.width() - 40;
            int yPos = 45 + clicked * 40;

            bool isCurrentActiveSSID = (settings.ssid[0] != '\0') && (strcmp(chosenSSID.c_str(), settings.ssid) == 0);
            bool showForget = isCurrentActiveSSID || isActuallySaved[idx];

            if (showForget) {
              int btnW = 55;
              int btnH = 25;
              int btnX = 20 + boxW - btnW - 5;
              int btnY = yPos + 5;
              if (x >= btnX && x <= btnX + btnW && y >= btnY && y <= btnY + btnH) {
                // Forget 클릭 시: 저장된 목록 및 현재 활성 설정에서 확실하게 제거
                // net.cpp does the whole job: saved list, settings and the copy the WiFi driver keeps
                netForgetWifi(chosenSSID.c_str());

                // 상태 배열 즉시 갱신
                isActuallySaved[idx] = false;
                
                gfxMessage("WiFi Forgotten", chosenSSID.c_str(), "Cleared successfully", TFT_ORANGE);
                delay(1200);
                
                // 네트워크 재스캔하여 화면 상태 동기화
                WiFi.mode(WIFI_STA);
                WiFi.disconnect();
                int newN = WiFi.scanNetworks(false, false, false, 300);
                if (newN > 16) newN = 16;
                for (int ni = 0; ni < newN && ni < 16; ni++) {
                  char pwTest[64] = "";
                  names[ni] = WiFi.SSID(ni);
                  isOpen[ni] = WiFi.encryptionType(ni) == WIFI_AUTH_OPEN;
                  bool fFound = wifiSavedFind(names[ni].c_str(), pwTest);
                  isActuallySaved[ni] = fFound && (pwTest[0] != '\0') && (strcmp(pwTest, "\"\"") != 0);
                }
                WiFi.scanDelete();
                n = newN;

                redrawNeeded = true;
                continue;
              }
            }

            char passInput[64] = "";
            bool connected = false;
            
            if (isActuallySaved[idx]) {
              wifiSavedFind(chosenSSID.c_str(), passInput);
              if (passInput[0] != '\0' && strcmp(passInput, "\"\"") != 0) {
                connected = uiTryConnect(chosenSSID.c_str(), passInput);
              }
            } else if (isOpen[idx]) {
              passInput[0] = 0;
              connected = uiTryConnect(chosenSSID.c_str(), "");
            }

            if (!connected) passInput[0] = 0;
            while (!connected) {
              if (!uiEnterPassword(chosenSSID.c_str(), passInput, sizeof(passInput))) {
                break; 
              }
              if (uiTryConnect(chosenSSID.c_str(), passInput)) {
                connected = true;
              } else {
                gfxMessage("Could not connect", "Wrong password or weak signal", "Try again", TFT_ORANGE);
                delay(2500);
              }
            }
            if (connected) {
              wifiSavedAdd(chosenSSID.c_str(), passInput);
              strncpy(settings.ssid, chosenSSID.c_str(), sizeof(settings.ssid) - 1);
              strncpy(settings.pass, passInput, sizeof(settings.pass) - 1);
              settingsSave();
              uiWifiConnected(chosenSSID.c_str());
              ESP.restart();
            }
            lastTouch = millis();
            redrawNeeded = true;
          }
        }
      }
    }

    if (millis() - lastTouch > 15000) {
      wifiOff();
      return;
    }
    delay(10);
  }
}