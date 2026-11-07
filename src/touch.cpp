// Resistive touch (XPT2046) read over its own bit-banged pins, so it cannot disturb the display or SD
// buses; plus gesture recognition (tap, long press, swipes) and the touch calibration.
//
// The panels differ between board revisions (axes swapped, skewed, other ranges), so the first start asks for
// five touches and fits a transform from raw readings to screen pixels (least squares).
#include <math.h>
#include "app.h"
#include "gfx.h"

static float aff[6];
static bool haveAff = false;

struct Raw {
  uint16_t x, y, z;
};

static void xptWrite(uint8_t cmd) {
  for (int i = 7; i >= 0; i--) {
    digitalWrite(XPT2046_MOSI, cmd & (1 << i));
    digitalWrite(XPT2046_CLK, LOW);
    delayMicroseconds(5);
    digitalWrite(XPT2046_CLK, HIGH);
    delayMicroseconds(5);
  }
  digitalWrite(XPT2046_MOSI, LOW);
  digitalWrite(XPT2046_CLK, LOW);
}

static uint16_t xptConvert(uint8_t cmd) {
  xptWrite(cmd);
  uint16_t v = 0;
  for (int i = 15; i >= 0; i--) {
    digitalWrite(XPT2046_CLK, HIGH);
    delayMicroseconds(5);
    digitalWrite(XPT2046_CLK, LOW);
    delayMicroseconds(5);
    v |= digitalRead(XPT2046_MISO) << i;
  }
  return v >> 4;
}

static uint16_t median3(uint16_t a, uint16_t b, uint16_t c) {
  if (a > b) { uint16_t t = a; a = b; b = t; }
  if (b > c) b = c;
  return a > b ? a : b;
}

static bool rawTouched(Raw &p) {
  digitalWrite(XPT2046_CS, LOW);
  const int z = xptConvert(0xB1) + 4095 - xptConvert(0xC1);  // pressure
  if (z < 400) {
    digitalWrite(XPT2046_CS, HIGH);
    return false;
  }
  xptConvert(0x91);  // the first conversion after a channel change is unreliable
  xptConvert(0xD1);
  uint16_t x[3], y[3];
  for (int k = 0; k < 3; k++) {
    y[k] = xptConvert(0xD1);
    x[k] = xptConvert(0x91);
  }
  xptConvert(0xD0);  // power down
  digitalWrite(XPT2046_CS, HIGH);
  p.x = median3(x[0], x[1], x[2]);
  p.y = median3(y[0], y[1], y[2]);
  p.z = z;
  return true;
}

// ---------------------------------------------------------------- calibration math
static bool solve3(const double A[3][3], const double b[3], double out[3]) {
  auto det = [](const double m[3][3]) {
    return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
           m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
  };
  const double d = det(A);
  if (fabs(d) < 1e-6) return false;
  for (int c = 0; c < 3; c++) {
    double M[3][3];
    memcpy(M, A, sizeof(M));
    for (int r = 0; r < 3; r++) M[r][c] = b[r];
    out[c] = det(M) / d;
  }
  return true;
}

// sx = a*rx + b*ry + c and sy = d*rx + e*ry + f, least squares; returns the RMS error in pixels.
static bool fitAffine(const double *rx, const double *ry, const double *sx, const double *sy, int n, float out[6], double &rms) {
  double A[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, (double)n}};
  double bx[3] = {0, 0, 0}, by[3] = {0, 0, 0};
  for (int i = 0; i < n; i++) {
    A[0][0] += rx[i] * rx[i];
    A[0][1] += rx[i] * ry[i];
    A[0][2] += rx[i];
    A[1][1] += ry[i] * ry[i];
    A[1][2] += ry[i];
    bx[0] += rx[i] * sx[i]; bx[1] += ry[i] * sx[i]; bx[2] += sx[i];
    by[0] += rx[i] * sy[i]; by[1] += ry[i] * sy[i]; by[2] += sy[i];
  }
  A[1][0] = A[0][1];
  A[2][0] = A[0][2];
  A[2][1] = A[1][2];
  double px[3], py[3];
  if (!solve3(A, bx, px) || !solve3(A, by, py)) return false;
  double sum = 0;
  for (int i = 0; i < n; i++) {
    const double ex = px[0] * rx[i] + px[1] * ry[i] + px[2] - sx[i];
    const double ey = py[0] * rx[i] + py[1] * ry[i] + py[2] - sy[i];
    sum += ex * ex + ey * ey;
  }
  rms = sqrt(sum / n);
  for (int k = 0; k < 3; k++) {
    out[k] = (float)px[k];
    out[3 + k] = (float)py[k];
  }
  return true;
}

static void prompt(const char *a, const char *b, uint16_t color) {
  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(color, TFT_BLACK);
  tft.drawString(a, tft.width() / 2, tft.height() / 2 - 14, 4);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString(b, tft.width() / 2, tft.height() / 2 + 20, 2);
}

// 현재 화면의 실제 해상도(width/height)를 기준으로 캘리브레이션 수행
void touchCalibrate() {
  const int W = tft.width(), H = tft.height(), inset = 30;
  const int tx[5] = {inset, W - inset, W - inset, inset, W / 2};
  const int ty[5] = {inset, inset, H - inset, H - inset, H / 2};
  double rx[5], ry[5], sx[5], sy[5];
  float fit[6];
  double rms = 0;
  bool ok = false;
  prompt("Touch calibration", "Touch each crosshair", TFT_CYAN);
  delay(1800);
  Raw p;
  for (int attempt = 0; attempt < 3 && !ok; attempt++) {
    for (int i = 0; i < 5; i++) {
      tft.fillScreen(TFT_BLACK);
      tft.drawFastHLine(tx[i] - 14, ty[i], 29, TFT_WHITE);
      tft.drawFastVLine(tx[i], ty[i] - 14, 29, TFT_WHITE);
      tft.drawCircle(tx[i], ty[i], 8, TFT_GREEN);
      tft.setTextDatum(MC_DATUM);
      tft.setTextColor(TFT_YELLOW, TFT_BLACK);
      tft.drawString(String("Touch the crosshair ") + (i + 1) + "/5", W / 2, i == 4 ? H / 2 + 36 : H / 2, 2);
      while (rawTouched(p)) delay(10);
      delay(250);
      while (!rawTouched(p)) delay(10);
      double sumX = 0, sumY = 0;
      int n = 0;
      delay(60);
      for (int k = 0; k < 24 && rawTouched(p); k++) {
        sumX += p.x;
        sumY += p.y;
        n++;
        delay(8);
      }
      if (n == 0) { i--; continue; }
      rx[i] = sumX / n;
      ry[i] = sumY / n;
      sx[i] = tx[i];
      sy[i] = ty[i];
    }
    ok = fitAffine(rx, ry, sx, sy, 5, fit, rms) && rms <= 12.0;
    Serial.printf("Touch calibration: %s, rms %.1f px\n", ok ? "ok" : "inconsistent", rms);
    if (!ok) {
      prompt("Taps were not consistent", "Let's try again", TFT_ORANGE);
      delay(1500);
    }
  }
  tft.fillScreen(TFT_BLACK);
  if (ok) {
    memcpy(aff, fit, sizeof(aff));
    haveAff = true;
    settingsSaveAff(aff, settings.rotation);
  }
}

void touchBegin() {
  pinMode(XPT2046_MOSI, OUTPUT);
  pinMode(XPT2046_MISO, INPUT);
  pinMode(XPT2046_CLK, OUTPUT);
  pinMode(XPT2046_CS, OUTPUT);
  digitalWrite(XPT2046_CS, HIGH);
  digitalWrite(XPT2046_CLK, LOW);
  haveAff = settingsLoadAff(aff, settings.rotation);
  if (!haveAff) touchCalibrate();
}

// Every rotation has its own calibration (the screen is calibrated as it is turned).
bool touchRotationChanged() {
  haveAff = settingsLoadAff(aff, settings.rotation);
  return haveAff;
}

static bool readXY(int &x, int &y) {
  Raw p;
  if (!rawTouched(p)) return false;
  
  if (haveAff) {
    x = lroundf(aff[0] * p.x + aff[1] * p.y + aff[2]);
    y = lroundf(aff[3] * p.x + aff[4] * p.y + aff[5]);
  } else {
    x = map(p.x, 0, 4095, 0, tft.width() - 1);
    y = map(p.y, 0, 4095, 0, tft.height() - 1);
  }
  x = constrain(x, 0, tft.width() - 1);
  y = constrain(y, 0, tft.height() - 1);
  return true;
}

// ---------------------------------------------------------------- gestures
static bool down = false, longFired = false;
static int gx0, gy0, xl, yl;
static uint32_t tDown = 0, tUp = 0, lastPoll = 0;

bool touchHeld() {
  return down;
}

// Polls the panel every 10 ms. A touch that stays near where it began and is let go is a TAP at once
// (30 ms contact-bounce wait only); a longer move is a swipe; 0.7 s without moving is LONG (while still down).
static Gesture pollRaw(int &x, int &y) {
  const uint32_t now = millis();
  if (now - lastPoll < 10) return G_NONE;
  lastPoll = now;
  int cx, cy;
  const bool t = readXY(cx, cy);
  if (t) {
    tUp = now;
    if (!down) {
      down = true;
      longFired = false;
      gx0 = xl = cx;
      gy0 = yl = cy;
      tDown = now;
    } else {
      xl = cx;
      yl = cy;
      if (!longFired && now - tDown > 700 && abs(xl - gx0) < 20 && abs(yl - gy0) < 20) {
        longFired = true;
        x = gx0;
        y = gy0;
        return G_LONG;
      }
    }
    return G_NONE;
  }
  if (!down || now - tUp < 30) return G_NONE;  // released (ignoring contact bounce)
  down = false;
  if (longFired) return G_NONE;
  const int dx = xl - gx0, dy = yl - gy0;
  x = gx0;
  y = gy0;
  if (abs(dx) < 45 && abs(dy) < 45) return G_TAP;
  if (abs(dx) > abs(dy) * 3 / 2) return dx < 0 ? G_SWIPE_L : G_SWIPE_R;
  if (abs(dy) > abs(dx) * 3 / 2) return dy < 0 ? G_SWIPE_U : G_SWIPE_D;
  return G_NONE;
}

// A touch during a long job (decoding a photo takes up to a second) is not lost: the drawing code calls
// touchBackground() now and then, and the result waits here until touchPoll() hands it over.
static Gesture pendG = G_NONE;
static int pendX = 0, pendY = 0;

void touchBackground() {
  if (pendG != G_NONE) return;
  int x = 0, y = 0;
  const Gesture g = pollRaw(x, y);
  if (g != G_NONE) {
    pendG = g;
    pendX = x;
    pendY = y;
  }
}

Gesture touchPoll(int &x, int &y) {
  if (pendG != G_NONE) {
    const Gesture g = pendG;
    pendG = G_NONE;
    x = pendX;
    y = pendY;
    return g;
  }
  return pollRaw(x, y);
}
