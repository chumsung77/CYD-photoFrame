#include <JPEGDEC.h>
#include <time.h>
#include "gfx.h"
#include "photo_fit.h"

TFT_eSPI tft = TFT_eSPI();
static JPEGDEC jpeg;
static SdBaseFile jf;
PhotoFit fit;
static uint16_t rsBuf[4096];
static int cachedTakenYear = 0, cachedTakenMonth = 0, cachedTakenDay = 0;
static double cachedLatitude = 0, cachedLongitude = 0;
static bool cachedDateTaken = false, cachedHasLocation = false;
static bool cachedPlaceChecked = false;
static char cachedPlace[48] = "";

#define BL_CHANNEL 0
static uint8_t blNow = 0;

uint8_t gfxBrightness() {
  return blNow;
}

void gfxBrightnessNow(uint8_t percent) {
  if (percent > 100) percent = 100;
  blNow = percent;
  ledcWrite(BL_CHANNEL, (uint32_t)percent * percent * 255 / 10000);
}

void gfxBrightnessTick(uint8_t target) {
  static uint32_t last = 0;
  const uint32_t now = millis();
  if (now - last < 15 || blNow == target) return;
  last = now;
  const int step = 2;
  if (blNow < target) gfxBrightnessNow(blNow + step > target ? target : blNow + step);
  else gfxBrightnessNow(blNow - step < target ? target : blNow - step);
}

void gfxApplyRotation() {
  tft.setRotation(settings.rotation & 3);
}

void gfxApplyColor() {
  static const uint8_t baseFor[4] = {TFT_MAD_MX, TFT_MAD_MV, TFT_MAD_MY, TFT_MAD_MX | TFT_MAD_MY | TFT_MAD_MV};
  const uint8_t base = baseFor[tft.getRotation() & 3];
  uint8_t order = TFT_MAD_COLOR_ORDER;
  if (settings.swapRB) {
    order ^= TFT_MAD_BGR;
  }
  tft.writecommand(TFT_MADCTL);
  tft.writedata(base | order);
  tft.invertDisplay(settings.invert);
}

void gfxBegin() {
  tft.init();
  gfxApplyRotation();
  gfxApplyColor();
  tft.fillScreen(TFT_BLACK);
  tft.setSwapBytes(true);
  tft.writecommand(0x26);  
  tft.writedata(2);
  delay(50);
  tft.writecommand(0x26);
  tft.writedata(1);
  ledcSetup(BL_CHANNEL, 5000, 8);
  ledcAttachPin(TFT_BL, BL_CHANNEL);
  gfxBrightnessNow(0);
}

void gfxSplash() {
  const int W = tft.width(), H = tft.height();
  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  tft.drawString("CKPC Didimdole", W / 2, H / 2 - 12, 4);
  tft.setTextColor(0x7BEF, TFT_BLACK);
  tft.drawString("Photo frame  v" FW_VERSION, W / 2, H / 2 + 22, 2);
  tft.drawFastHLine(W / 2 - 60, H / 2 + 6, 120, 0x39E7);
}

void gfxMessage(const char *title, const char *l1, const char *l2, uint16_t color) {
  const int W = tft.width();
  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(color, TFT_BLACK);
  tft.drawString(title, W / 2, 62, 4);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  if (l1) tft.drawString(l1, W / 2, 110, 2);
  if (l2) tft.drawString(l2, W / 2, 136, 2);
}

void gfxMemoryProgress(int percent, uint32_t elapsedSec, bool reset) {
  static bool initialized = false;
  static int lastPercent = -1;
  static uint32_t lastSecond = UINT32_MAX;
  const int W = tft.width(), H = tft.height();
  const int barX = 20, barY = H / 2 + 18, barW = W - 40, barH = 18;
  if (reset || !initialized) {
    initialized = true;
    lastPercent = -1;
    lastSecond = UINT32_MAX;
    tft.fillScreen(TFT_BLACK);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(TFT_CYAN, TFT_BLACK);
    if (quoteFontAvailable()) {
      const char *korean = "추억을 찾고 있습니다";
      const int textW = quoteTextWidth(korean);
      if (textW > 0 && textW < W - 8) quoteTextDraw(korean, (W - textW) / 2, H / 2 - 105, TFT_CYAN, TFT_BLACK);
      tft.drawString("Finding your memories...", W / 2, H / 2 - 76, 1);
    } else {
      tft.drawString("Finding your memories...", W / 2, H / 2 - 74, 2);
    }
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString("Scanning EXIF / filename dates", W / 2, H / 2 - 42, 2);
    tft.setTextColor(0xBDF7, TFT_BLACK);
    tft.drawString("Please wait; large cards take longer", W / 2, H / 2 - 16, 1);
    tft.drawRect(barX, barY, barW, barH, 0x7BEF);
    tft.setTextColor(0x7BEF, TFT_BLACK);
    tft.drawString("Large cards may take a few minutes", W / 2, barY + 50, 1);
  }
  percent = constrain(percent, 0, 100);
  if (percent != lastPercent) {
    const int innerW = barW - 4;
    tft.fillRect(barX + 2, barY + 2, innerW, barH - 4, TFT_BLACK);
    if (percent > 0) tft.fillRect(barX + 2, barY + 2, innerW * percent / 100, barH - 4, TFT_GREEN);
    char value[24];
    snprintf(value, sizeof(value), "Progress: %d%%", percent);
    tft.fillRect(0, barY + 22, W, 20, TFT_BLACK);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString(value, W / 2, barY + 32, 2);
    lastPercent = percent;
  }
  if (elapsedSec != lastSecond) {
    char elapsed[24];
    snprintf(elapsed, sizeof(elapsed), "Elapsed: %02lu:%02lu", (unsigned long)(elapsedSec / 60), (unsigned long)(elapsedSec % 60));
    tft.fillRect(0, barY + 70, W, 16, TFT_BLACK);
    tft.setTextColor(0xBDF7, TFT_BLACK);
    tft.drawString(elapsed, W / 2, barY + 78, 1);
    char eta[24];
    if (percent >= 2 && percent < 100) {
      const uint32_t remain = (uint32_t)((uint64_t)elapsedSec * (100 - percent) / percent);
      snprintf(eta, sizeof(eta), "Estimated: ~%02lu:%02lu", (unsigned long)(remain / 60), (unsigned long)(remain % 60));
    } else {
      snprintf(eta, sizeof(eta), "Estimated: calculating");
    }
    tft.fillRect(0, barY + 88, W, 16, TFT_BLACK);
    tft.drawString(eta, W / 2, barY + 96, 1);
    lastSecond = elapsedSec;
  }
}

static struct {
  int type = TR_CUT;
  int cw = 8, ch = 8;
  int passes = 1, pass = 0;
  uint32_t seed = 0;
  bool rev = false;
} mk;

#define PASS_MS 90

static inline int cellPass(int cx, int cy) {
  switch (mk.type) {
    case TR_DISSOLVE: {
      uint32_t h = (uint32_t)(cx * 73856093) ^ (uint32_t)(cy * 19349663) ^ mk.seed;
      h ^= h >> 15;
      h *= 2246822519u;
      h ^= h >> 13;
      return (h >> 8) & 3;
    }
    case TR_BLINDS: return cy & 3;
    case TR_WIPE: return mk.rev ? mk.passes - 1 - cx : cx;
  }
  return 0;
}

static void setupMask(int type) {
  mk.type = type;
  mk.pass = 0;
  mk.seed = esp_random();
  mk.rev = (esp_random() & 1) != 0;
  switch (type) {
    case TR_DISSOLVE: mk.cw = 8; mk.ch = 8; mk.passes = 4; break;
    case TR_BLINDS: mk.cw = 1000; mk.ch = 6; mk.passes = 4; break;
    case TR_WIPE: mk.cw = (tft.width() + 5) / 6; mk.ch = 1000; mk.passes = 6; break;
    default: mk.type = TR_CUT; mk.passes = 1; break;
  }
}

template <typename F>
static void forMaskedParts(int x, int y, int w, int h, F fn) {
  if (w <= 0 || h <= 0) return;
  if (mk.type == TR_CUT) {
    fn(x, y, w, h);
    return;
  }
  for (int cy = y / mk.ch; cy <= (y + h - 1) / mk.ch; cy++)
    for (int cx = x / mk.cw; cx <= (x + w - 1) / mk.cw; cx++) {
      if (cellPass(cx, cy) != mk.pass) continue;
      const int sx0 = max(x, cx * mk.cw), sx1 = min(x + w, (cx + 1) * mk.cw);
      const int sy0 = max(y, cy * mk.ch), sy1 = min(y + h, (cy + 1) * mk.ch);
      fn(sx0, sy0, sx1 - sx0, sy1 - sy0);
    }
}

static uint16_t tileBuf[1024];

static void pushMasked(int x, int y, int w, int h, uint16_t *px) {
  forMaskedParts(x, y, w, h, [&](int sx, int sy, int sw, int sh) {
    if (sw == w) {
      tft.pushImage(sx, sy, sw, sh, px + (sy - y) * w);
      return;
    }
    const int rowsPer = (int)(sizeof(tileBuf) / sizeof(tileBuf[0])) / sw;
    for (int r = 0; r < sh; r += rowsPer) {
      const int rows = min(rowsPer, sh - r);
      for (int j = 0; j < rows; j++) memcpy(tileBuf + j * sw, px + (sy - y + r + j) * w + (sx - x), sw * sizeof(uint16_t));
      tft.pushImage(sx, sy + r, sw, rows, tileBuf);
    }
  });
}

static void fillMasked(int x, int y, int w, int h) {
  forMaskedParts(x, y, w, h, [&](int sx, int sy, int sw, int sh) { tft.fillRect(sx, sy, sw, sh, TFT_BLACK); });
}

static void fillBars() {
  if (fit.covers) return;
  const int W = tft.width(), H = tft.height();
  fillMasked(0, 0, W, fit.vy0);
  fillMasked(0, fit.vy1, W, H - fit.vy1);
  fillMasked(0, fit.vy0, fit.vx0, fit.vy1 - fit.vy0);
  fillMasked(fit.vx1, fit.vy0, W - fit.vx1, fit.vy1 - fit.vy0);
}

static void *jOpen(const char *, int32_t *size) {
  if (!jf.isOpen()) return nullptr;
  jf.seekSet(0);
  *size = jf.fileSize();
  return &jf;
}

static void jClose(void *) {}

static int32_t jRead(JPEGFILE *h, uint8_t *buf, int32_t len) {
  const int32_t n = jf.read(buf, len);
  if (n > 0) h->iPos += n;
  return n;
}

static int32_t jSeek(JPEGFILE *h, int32_t pos) {
  h->iPos = pos;
  return jf.seekSet(pos);
}

static int jDraw(JPEGDRAW *d) {
  yield();
  touchBackground();
  photoFitDrawBlock(fit, d->x, d->y, d->iWidth, d->iHeight, d->pPixels, rsBuf, sizeof(rsBuf) / sizeof(rsBuf[0]), pushMasked);
  return 1;
}

bool gfxShowPhoto(const PhotoRef &r, int transition) {
  if (!photosOpen(r, jf)) return false;
  cachedDateTaken = false;
  cachedHasLocation = false;
  cachedPlaceChecked = false;
  cachedPlace[0] = 0;
  if (settings.showDateTaken) {
    cachedDateTaken = photosDateTaken(jf, photosLastName(), cachedTakenYear, cachedTakenMonth, cachedTakenDay,
                                      cachedLatitude, cachedLongitude, cachedHasLocation);
  }
  if (!jpeg.open("", jOpen, jClose, jRead, jSeek, jDraw)) {
    jf.close();
    return false;
  }
  const int jw = jpeg.getWidth(), jh = jpeg.getHeight();
  if (jw < 1 || jh < 1) {
    jpeg.close();
    jf.close();
    return false;
  }
  photoFitPlan(fit, jw, jh, tft.width(), tft.height(), settings.fit == FIT_WHOLE ? PHOTO_FIT_CONTAIN : PHOTO_FIT_HEIGHT);
  const int option = fit.div == 2 ? JPEG_SCALE_HALF : fit.div == 4 ? JPEG_SCALE_QUARTER : fit.div == 8 ? JPEG_SCALE_EIGHTH : 0;

  int tr = transition;
  if (tr == TR_MIX) tr = TR_DISSOLVE + (int)(esp_random() % 3);
  if (jf.fileSize() > 150000UL) tr = TR_CUT;
  setupMask(tr);

  bool ok = false;
  for (int pass = 0; pass < mk.passes; pass++) {
    const uint32_t t0 = millis();
    mk.pass = pass;
    if (pass > 0 && !jpeg.open("", jOpen, jClose, jRead, jSeek, jDraw)) {
      ok = false;
      break;
    }
    tft.startWrite();
    const int rc = jpeg.decode(0, 0, option);
    fillBars();
    tft.endWrite();
    jpeg.close();
    ok = rc == 1;
    if (!ok) break;
    if (pass < mk.passes - 1)
      while (millis() - t0 < PASS_MS) { yield(); touchBackground(); delay(1); }
  }
  jf.close();
  if (ok) {
    gfxDateTakenOverlay();
  }
  return ok;
}

static bool clockFields(struct tm &ti) {
  const time_t n = time(nullptr);
  if (n < 1700000000L) return false;
  localtime_r(&n, &ti);
  return true;
}

void gfxClockOverlay();  // defined below the weather helpers

void gfxDateTakenOverlay() {
  if (!settings.showDateTaken || !cachedDateTaken) return;
  auto draw = [&](bool withPlace) {
    char dateBuf[20], sourcePlace[56];
    snprintf(dateBuf, sizeof(dateBuf), "%04d.%02d.%02d", cachedTakenYear, cachedTakenMonth, cachedTakenDay);
    if (withPlace && cachedPlace[0]) snprintf(sourcePlace, sizeof(sourcePlace), "%s · OSM", cachedPlace);
    else sourcePlace[0] = 0;
    const bool showPlace = sourcePlace[0] != 0;
    const int W = tft.width(), H = tft.height();
    const int dateFont = 2, locationFont = 1;
    const int dateWidth = tft.textWidth(dateBuf, dateFont);
    const int locationWidth = showPlace ? tft.textWidth(sourcePlace, locationFont) : 0;
    const int tw = max(dateWidth, locationWidth);
    const int paddingX = 8, paddingY = 4;
    const int boxW = tw + paddingX * 2;
    const int boxH = 16 + (showPlace ? 10 : 0) + paddingY * 2;
    const int x = max(6, W - boxW - 6);
    const int y = H - boxH - 6;
    tft.fillRoundRect(x, y, boxW, boxH, 4, TFT_BLACK);
    tft.drawRoundRect(x, y, boxW, boxH, 4, 0x39E7);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString(dateBuf, x + boxW / 2, y + paddingY + 8, dateFont);
    if (showPlace) {
      tft.setTextColor(0xBDF7, TFT_BLACK);
      tft.drawString(sourcePlace, x + boxW / 2, y + paddingY + 22, locationFont);
    }
  };
  if (cachedHasLocation && !cachedPlaceChecked) {
    cachedPlaceChecked = true;
    draw(false);
    weatherReverseLookup(cachedLatitude, cachedLongitude, cachedPlace, sizeof(cachedPlace));
  }
  draw(true);
}




void gfxShowIPOverlay(const String &ipText) {
  if (ipText.length() == 0) return;
  const int w = tft.textWidth(ipText.c_str(), 2) + 20;
  const int h = 26;
  const int x = tft.width() - w - 8;
  const int y = tft.height() - h - 8;
  
  tft.fillRoundRect(x, y, w, h, 6, TFT_BLACK);
  tft.drawRoundRect(x, y, w, h, 6, 0x39E7);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.drawString(ipText.c_str(), x + w / 2, y + h / 2, 2);
}

void gfxToast(const char *text) {
  const int w = tft.textWidth(text, 4) + 28, h = 38;
  const int x = (tft.width() - w) / 2, y = tft.height() / 2 - h / 2;
  tft.fillRoundRect(x, y, w, h, 12, TFT_BLACK);
  tft.drawRoundRect(x, y, w, h, 12, TFT_WHITE);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString(text, x + w / 2, y + h / 2 + 1, 4);
}

void gfxPauseIcon() {
  const int x = tft.width() / 2 - 14, y = 6;
  tft.fillRoundRect(x, y, 28, 22, 6, TFT_BLACK);
  tft.fillRect(x + 8, y + 5, 4, 12, TFT_WHITE);
  tft.fillRect(x + 16, y + 5, 4, 12, TFT_WHITE);
}

static void wxCloud(int cx, int cy, uint16_t c) {
  tft.fillCircle(cx - 6, cy + 2, 5, c);
  tft.fillCircle(cx + 1, cy - 2, 7, c);
  tft.fillCircle(cx + 8, cy + 2, 5, c);
  tft.fillRect(cx - 6, cy + 2, 15, 6, c);
}

static void wxSun(int cx, int cy, int r, uint16_t c) {
  tft.fillCircle(cx, cy, r, c);
  static const int8_t d[8][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};
  for (int k = 0; k < 8; k++) {
    const bool diag = d[k][0] && d[k][1];
    const int a = diag ? r : r + 3, b = diag ? r + 2 : r + 6;
    tft.drawLine(cx + d[k][0] * a, cy + d[k][1] * a, cx + d[k][0] * b, cy + d[k][1] * b, c);
  }
}

static void wxMoon(int cx, int cy, int r, uint16_t c) {
  const double age = fmod(((double)time(nullptr) - 947182440.0) / 86400.0, 29.530588853);
  const float frac = (float)((age < 0 ? age + 29.530588853 : age) / 29.530588853);
  const float k = cosf(6.2831853f * frac);
  tft.fillCircle(cx, cy, r, 0x2945);
  for (int y = -r; y <= r; y++) {
    const int hw = (int)(sqrtf((float)(r * r - y * y)) + 0.5f);
    const int t = (int)lroundf(hw * k);
    int x0, x1;
    if (frac < 0.5f) { x0 = t; x1 = hw; }
    else { x0 = -hw; x1 = -t; }
    if (x1 >= x0) tft.drawFastHLine(cx + x0, cy + y, x1 - x0 + 1, c);
  }
}

static void wxIcon(int code, int cx, int cy, bool day = true) {
  const uint16_t SUN = 0xFD20, CLOUD = 0x8C71, RAIN = 0x3D7F, SNOW = 0xFFFF, BOLT = 0xFFE0;
  if (code == 0) {
    if (day) wxSun(cx, cy, 5, SUN);
    else wxMoon(cx, cy, 8, 0xFFF0);
  } else if (code == 1 || code == 2) {
    if (day) wxSun(cx - 6, cy - 5, 4, SUN);
    else wxMoon(cx - 6, cy - 5, 6, 0xFFF0);
    wxCloud(cx + 2, cy + 3, CLOUD);
  } else if (code == 45 || code == 48) {
    wxCloud(cx, cy - 4, CLOUD);
    for (int k = 0; k < 3; k++) tft.drawFastHLine(cx - 9, cy + 6 + k * 3, 19, CLOUD);
  } else if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) {
    wxCloud(cx, cy - 4, CLOUD);
    for (int k = 0; k < 3; k++) tft.drawLine(cx - 6 + k * 6, cy + 6, cx - 8 + k * 6, cy + 11, RAIN);
  } else if ((code >= 71 && code <= 77) || code == 85 || code == 86) {
    wxCloud(cx, cy - 4, CLOUD);
    for (int k = 0; k < 3; k++) tft.fillCircle(cx - 6 + k * 6, cy + 9, 1, SNOW);
  } else if (code >= 95) {
    wxCloud(cx, cy - 4, CLOUD);
    tft.drawLine(cx + 2, cy + 4, cx - 2, cy + 9, BOLT);
    tft.drawLine(cx - 2, cy + 9, cx + 2, cy + 9, BOLT);
    tft.drawLine(cx + 2, cy + 9, cx - 1, cy + 13, BOLT);
  } else {
    wxCloud(cx, cy, CLOUD);
  }
}

static void wxLine(int yc) {
  const WxData &w = weatherGet();
  const int W = tft.width();
  if (!w.valid || millis() - w.at > 3UL * 3600UL * 1000UL) {
    if (weatherConfigured()) {
      char m[48];
      snprintf(m, sizeof(m), "Weather: %.34s", weatherStatus());
      tft.setTextDatum(MC_DATUM);
      tft.setTextColor(0x4208, TFT_BLACK);
      tft.drawString(m, W / 2, yc, 2);
    }
    return;
  }
  char city[24], tb[8], hb[8], lb[8];
  snprintf(tb, sizeof(tb), "%d", (int)lroundf(w.temp));
  snprintf(hb, sizeof(hb), "%d", (int)lroundf(w.hi));
  snprintf(lb, sizeof(lb), "%d", (int)lroundf(w.lo));
  const uint16_t cCity = 0x5DFF, cTemp = 0xFBE0, cDim = 0x7BEF, cHL = 0xBDF7;

  int cf = 4;
  auto run = [&](bool draw, int x) -> int {
    tft.setTextDatum(ML_DATUM);
    if (city[0]) {
      if (draw) { tft.setTextColor(cCity, TFT_BLACK); tft.drawString(city, x, yc, cf); tft.drawString(city, x + 1, yc, cf); }
      x += tft.textWidth(city, cf) + 10;
    }
    if (draw) wxIcon(w.code, x + 14, yc, w.day);
    x += 36;
    if (draw) { tft.setTextColor(cTemp, TFT_BLACK); tft.drawString(tb, x, yc, 4); tft.drawString(tb, x + 1, yc, 4); }
    x += tft.textWidth(tb, 4) + 1;
    if (draw) tft.drawCircle(x + 4, yc - 7, 2, cTemp);
    x += 9;
    if (draw) { tft.drawString("C", x, yc, 4); tft.drawString("C", x + 1, yc, 4); }
    x += tft.textWidth("C", 4) + 13;
    for (int k = 0; k < 2; k++) {
      const char *label = k == 0 ? "H" : "L", *num = k == 0 ? hb : lb;
      if (draw) { tft.setTextColor(cDim, TFT_BLACK); tft.drawString(label, x, yc, 2); tft.drawString(label, x + 1, yc, 2); }
      x += tft.textWidth(label, 2) + 3;
      if (draw) { tft.setTextColor(cHL, TFT_BLACK); tft.drawString(num, x, yc, 2); tft.drawString(num, x + 1, yc, 2); }
      x += tft.textWidth(num, 2) + 1;
      if (draw) tft.drawCircle(x + 3, yc - 5, 1, cHL);
      x += 7 + (k == 0 ? 8 : 0);
    }
    return x;
  };
  int total = 0;
  for (cf = 4; cf >= 2; cf -= 2) {
    snprintf(city, sizeof(city), "%.14s", settings.wxCity);
    total = run(false, 0);
    while (total > W - 6 && strlen(city) > (cf == 4 ? 6u : 3u)) {
      city[strlen(city) - 1] = 0;
      total = run(false, 0);
    }
    if (total <= W - 6) break;
  }
  run(true, (W - total) / 2);
}

void gfxMemoryBadge(int years, int deltaDays, int forceY) {
  char b[40];
  snprintf(b, sizeof(b), "%d %s ago%s", years, years == 1 ? "year" : "years", deltaDays == 0 ? " today" : "...");
  const int W = tft.width(), H = tft.height();
  const int lh = quoteLineHeight();
  const int tw = quoteTextWidth(b);
  const int w = min(W - 8, tw + 38), h = max(26, lh + 6);
  const int x = 5;
  const int y = forceY >= 0 ? forceY : ((settings.clock && (settings.clockPos & 2)) ? H - h - 5 : 5);
  tft.fillRoundRect(x, y, w, h, 8, TFT_BLACK);
  tft.drawRoundRect(x, y, w, h, 8, 0xFD20);
  const int cx = x + 15, cy = y + h / 2;
  tft.drawCircle(cx, cy, 7, 0xFD20);
  tft.drawLine(cx, cy, cx, cy - 4, TFT_WHITE);
  tft.drawLine(cx, cy, cx + 3, cy + 1, TFT_WHITE);
  tft.fillTriangle(cx - 10, cy - 4, cx - 4, cy - 4, cx - 7, cy + 1, 0xFD20);
  quoteTextDraw(b, x + 29, y + (h - lh) / 2, TFT_WHITE, TFT_BLACK);
}

#define SIDE_MIN 46
static void sideBars(const struct tm &ti) {
  const int W = tft.width(), H = tft.height();
  const int lw = fit.vx0, rw = W - fit.vx1;
  const bool atTop = (settings.clockPos & 2) != 0;
  const WxData &w = weatherGet();
  const bool haveWx = w.valid && millis() - w.at <= 3UL * 3600UL * 1000UL;

  if (lw >= SIDE_MIN) {
    char t[16], d[20];
    if (settings.clock24) snprintf(t, sizeof(t), "%02d:%02d", ti.tm_hour, ti.tm_min);
    else snprintf(t, sizeof(t), "%d:%02d", ti.tm_hour % 12 == 0 ? 12 : ti.tm_hour % 12, ti.tm_min);
    char wd[8], md[12];
    strftime(wd, sizeof(wd), "%a,", &ti);
    strftime(md, sizeof(md), "%b", &ti);
    snprintf(d, sizeof(d), "%s %d", md, ti.tm_mday);
    const int dfont = tft.textWidth("Nov 28", 2) + 4 <= lw ? 2 : 1;
    const int dh = dfont == 2 ? 16 : 10;
    const int font = tft.textWidth("88:88", 4) + 6 <= lw ? 4 : 2;
    const int th = font == 4 ? 26 : 16;
    const bool pm = !settings.clock24 && lw >= 0;
    char yr[8];
    snprintf(yr, sizeof(yr), "%d", 1900 + ti.tm_year);
    const int bh = th + (pm ? 14 : 0) + 3 * dh + 10;
    const int y0 = atTop ? 4 : H - bh - 4;
    tft.fillRect(0, y0, lw, bh, TFT_BLACK);
    const int cx = lw / 2;
    int y = y0 + 4;
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString(t, cx, y, font);
    y += th;
    if (pm) {
      tft.setTextColor(0xBDF7, TFT_BLACK);
      tft.drawString(ti.tm_hour < 12 ? "AM" : "PM", cx, y, 1);
      y += 14;
    }
    tft.setTextColor(0xBDF7, TFT_BLACK);
    tft.drawString(wd, cx, y + 2, dfont);
    tft.drawString(d, cx, y + 2 + dh, dfont);
    tft.drawString(yr, cx, y + 2 + 2 * dh, dfont);
  }

  if (rw >= SIDE_MIN && haveWx) {
    char tb[8], hb[12], lb[12];
    snprintf(tb, sizeof(tb), "%d", (int)lroundf(w.temp));
    snprintf(hb, sizeof(hb), "H %d", (int)lroundf(w.hi));
    snprintf(lb, sizeof(lb), "L %d", (int)lroundf(w.lo));
    const int tfont = tft.textWidth("-88C", 4) + 8 <= rw ? 4 : 2;
    const int th = tfont == 4 ? 26 : 16;
    const int bh = 30 + th + 34 + 6;
    const int y0 = atTop ? 4 : H - bh - 4;
    const int x0 = fit.vx1;
    tft.fillRect(x0, y0, rw, bh, TFT_BLACK);
    const int cx = x0 + rw / 2;
    wxIcon(w.code, cx, y0 + 18, w.day);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(0xFBE0, TFT_BLACK);
    char tc[12];
    snprintf(tc, sizeof(tc), "%sC", tb);
    tft.drawString(tc, cx, y0 + 34, tfont);
    tft.setTextColor(0xBDF7, TFT_BLACK);
    tft.drawString(hb, cx, y0 + 34 + th + 2, 2);
    tft.drawString(lb, cx, y0 + 34 + th + 18, 2);
  }
}

#define BAR_MIN 28
static bool barLine(int y0, int h, uint16_t bg) {
  const int W = tft.width();
  char t[16], d[20];
  const int yc = y0 + h / 2;
  struct tm ti;
  const bool haveTime = clockFields(ti);
  t[0] = d[0] = 0;
  if (!haveTime) {
  } else if (settings.clock24) snprintf(t, sizeof(t), "%02d:%02d", ti.tm_hour, ti.tm_min);
  else snprintf(t, sizeof(t), "%d:%02d", ti.tm_hour % 12 == 0 ? 12 : ti.tm_hour % 12, ti.tm_min);
  const char *ap = (!haveTime || settings.clock24) ? "" : (ti.tm_hour < 12 ? "AM" : "PM");
  char yr[8] = "";
  if (haveTime) {
    strftime(d, sizeof(d), "%a, %b ", &ti);
    snprintf(d + strlen(d), sizeof(d) - strlen(d), "%d", ti.tm_mday);
    snprintf(yr, sizeof(yr), "%d", 1900 + ti.tm_year);
  }

  const WxData &w = weatherGet();
  const bool haveWx = w.valid && millis() - w.at <= 3UL * 3600UL * 1000UL;
  char tb[8], hb[8], lb[8];
  snprintf(tb, sizeof(tb), "%d", (int)lroundf(w.temp));
  snprintf(hb, sizeof(hb), "%d", (int)lroundf(w.hi));
  snprintf(lb, sizeof(lb), "%d", (int)lroundf(w.lo));
  const uint16_t cTemp = 0xFBE0, cDim = 0x7BEF, cHL = 0xBDF7;
  auto run = [&](bool draw, int x) -> int {
    tft.setTextDatum(ML_DATUM);
    if (draw) wxIcon(w.code, x + 14, yc, w.day);
    x += 32;
    if (draw) { tft.setTextColor(cTemp, bg); tft.drawString(tb, x, yc, 4); }
    x += tft.textWidth(tb, 4);
    if (draw) tft.drawCircle(x + 4, yc - 7, 2, cTemp);
    x += 9;
    if (draw) tft.drawString("C", x, yc, 4);
    x += tft.textWidth("C", 4) + 10;
    for (int k = 0; k < 2; k++) {
      const char *label = k == 0 ? "H" : "L", *num = k == 0 ? hb : lb;
      if (draw) { tft.setTextColor(cDim, bg); tft.drawString(label, x, yc, 2); }
      x += tft.textWidth(label, 2) + 2;
      if (draw) { tft.setTextColor(cHL, bg); tft.drawString(num, x, yc, 2); }
      x += tft.textWidth(num, 2) + 8;
    }
    return x;
  };
  int wxW = 0;
  if (haveWx) {
    wxW = run(false, 0);
    run(true, W - 6 - wxW);
  }
  if (!haveTime) return haveWx;
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString(t, 8, yc, 4);
  int xe = 8 + tft.textWidth(t, 4);
  if (ap[0]) {
    tft.setTextColor(0xFD20, bg);
    tft.drawString(ap, xe + 3, yc + 5, 2);
    xe += 3 + tft.textWidth(ap, 2);
  }
  const int dw = max(tft.textWidth(d, 1), tft.textWidth(yr, 1));
  if (xe + 10 + dw < W - 6 - wxW - 4) {
    tft.setTextColor(0xBDF7, bg);
    tft.drawString(d, xe + 10, yc - 5, 1);
    tft.drawString(yr, xe + 10, yc + 6, 1);
  }
  return true;
}

void gfxClockOverlay() {
  struct tm ti;
  if (!settings.clock || !clockFields(ti)) return;
  const int W = tft.width(), H = tft.height();
  const int top = fit.vy0, bot = H - fit.vy1;
  const bool preferTop = (settings.clockPos & 2) != 0;
  int y0, h;
  if (preferTop && top >= BAR_MIN) { y0 = 0; h = top; }
  else if (!preferTop && bot >= BAR_MIN) { y0 = fit.vy1; h = bot; }
  else if (top >= BAR_MIN) { y0 = 0; h = top; }
  else if (bot >= BAR_MIN) { y0 = fit.vy1; h = bot; }
  else { sideBars(ti); return; }
  tft.fillRect(0, y0, W, h, TFT_BLACK);
  barLine(y0, h, TFT_BLACK);
}

bool gfxQuoteTop() {
  struct tm ti;
  const WxData &w = weatherGet();
  const bool haveWx = w.valid && millis() - w.at <= 3UL * 3600UL * 1000UL;
  if (!clockFields(ti) && !haveWx) return false;
  const int W = tft.width(), h = 34;
  tft.fillRect(0, 0, W, h, 0x0845);
  tft.drawFastHLine(0, h - 1, W, 0xC5A0);
  tft.drawFastHLine(0, h - 2, W, 0x4A20);
  barLine(0, h - 2, 0x0845);
  return true;
}

void gfxNightClock() {
  static int px = 0, pcy = 0, colorIdx = 0;
  const int W = tft.width(), H = tft.height();
  tft.fillScreen(TFT_BLACK);
  delay(450);
  struct tm ti;
  char t[8] = "--:--", wd[8] = "", md[16] = "", yr[8] = "";
  const char *ap = "";
  if (clockFields(ti)) {
    if (settings.clock24) {
      snprintf(t, sizeof(t), "%02d:%02d", ti.tm_hour, ti.tm_min);
    } else {
      snprintf(t, sizeof(t), "%d:%02d", ti.tm_hour % 12 == 0 ? 12 : ti.tm_hour % 12, ti.tm_min);
      ap = ti.tm_hour < 12 ? "AM" : "PM";
    }
    strftime(wd, sizeof(wd), "%a", &ti);
    strftime(md, sizeof(md), "%b %d,", &ti);
    snprintf(yr, sizeof(yr), "%d", 1900 + ti.tm_year);
  }
  tft.setTextSize(2);
  const int tw = tft.textWidth(t, 7);
  tft.setTextSize(1);
  const int apFont = (ap[0] && tw + 6 + tft.textWidth("AM", 4) <= W - 4) ? 4 : 2;
  const int aw = ap[0] ? 6 + tft.textWidth(ap, apFont) : 0;
  const int block = tw + aw;

  const int maxDx = max(0, min(30, (W - block) / 2 - 2));
  int ndx, ncy;
  for (int tries = 0; tries < 12; tries++) {
    ndx = maxDx ? (int)(esp_random() % (2 * maxDx + 1)) - maxDx : 0;
    ncy = 52 + (int)(esp_random() % 48);
    if (abs(ncy - pcy) >= 16 || abs(ndx - px) >= 12) break;
  }
  px = ndx;
  pcy = ncy;
  colorIdx = (colorIdx + 1) & 3;
  static const uint16_t COL[4] = {0xFBE0, 0xFD20, 0xFEA0, 0xFA40};
  const int x0 = (W - block) / 2 + ndx, cy = ncy;

  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(COL[colorIdx], TFT_BLACK);
  tft.setTextSize(2);
  tft.drawString(t, x0, cy, 7);
  tft.setTextSize(1);
  if (ap[0]) {
    tft.setTextDatum(BL_DATUM);
    tft.drawString(ap, x0 + tw + 6, cy + 44, apFont);
    tft.drawString(ap, x0 + tw + 7, cy + 44, apFont);
  }
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(0xDEFB, TFT_BLACK);
  int gap = 26;
  const int dY = cy + 68;
  int dw = tft.textWidth(wd, 4) + gap + tft.textWidth(md, 4) + 8 + tft.textWidth(yr, 4);
  if (dw > W - 8) { gap = 10; dw = tft.textWidth(wd, 4) + gap + tft.textWidth(md, 4) + 8 + tft.textWidth(yr, 4); }
  int dx = (W - dw) / 2 + ndx;
  dx = constrain(dx, 2, max(2, W - dw - 2));
  const char *parts[3] = {wd, md, yr};
  const int adv[3] = {tft.textWidth(wd, 4) + gap, tft.textWidth(md, 4) + 8, 0};
  for (int k = 0; k < 3; k++) {
    tft.drawString(parts[k], dx, dY, 4);
    tft.drawString(parts[k], dx + 1, dY, 4);
    dx += adv[k];
  }
  wxLine(cy + 124);
}
