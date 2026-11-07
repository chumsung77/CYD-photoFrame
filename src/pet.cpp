// A cute pet marks the scheduled time: it moves or naps on a small stage for about five seconds, with the time.
// It plays on its own little stage (a strip at the bottom with its own
// background), and the photo is drawn again when it is over, so nothing of the photo has to be remembered.
#include <esp_system.h>
#include "app.h"
#include "gfx.h"

// 16 x 12 pixels, facing right.  . = nothing  o = dark outline  b = body  l = light  e = eye  n = nose  t = tail  d = dark ear
static const char *const CAT_A[12] = {
  "................",
  "................",
  "..........o...o.",
  "..t.......bbbbb.",
  "..t.......bebeb.",
  "..t.......bbnbb.",
  "..tbbbbbbbbbbbb.",
  "...bbbbbbbbbbbb.",
  "...bbbbbbbbbbbb.",
  "...bllllllllbbb.",
  "...bb.bb..bb.bb.",
  "...b..b....b..b."};
static const char *const CAT_B[12] = {
  "................",
  "................",
  "..........o...o.",
  "..t.......bbbbb.",
  "..t.......bebeb.",
  "..t.......bbnbb.",
  "..tbbbbbbbbbbbb.",
  "...bbbbbbbbbbbb.",
  "...bbbbbbbbbbbb.",
  "...bllllllllbbb.",
  "....bb.bb..bb.bb",
  "....b..b....b..b"};
static const char *const CAT_Z[12] = {  // asleep: curled up
  "................",
  "................",
  "................",
  "................",
  "....o....o......",
  "...bbbbbbbbbb...",
  "..bbbbbbbbbbbb..",
  ".bbebbbbbbbbbbb.",
  ".bbbbbbbbbbbbbbt",
  ".nbbbbbbbbbbbttt",
  "..bbbbbbbbbbbt..",
  "...llllllllll..."};
static const char *const DOG_A[12] = {
  "................",
  "................",
  "............bbb.",
  "...........bbbbb",
  "...........debbb",
  "...........dbbbn",
  "tt.bbbbbbbbbbbb.",
  ".t.bbbbbbbbbbb..",
  "...bbbbbbbbbbb..",
  "...bllllllllbb..",
  "...bb.bb..bb.bb.",
  "...b..b....b..b."};
static const char *const DOG_B[12] = {
  "................",
  "................",
  "............bbb.",
  "...........bbbbb",
  "...........debbb",
  "...........dbbbn",
  "tt.bbbbbbbbbbbb.",
  ".t.bbbbbbbbbbb..",
  "...bbbbbbbbbbb..",
  "...bllllllllbb..",
  "....bb.bb..bb.bb",
  "....b..b....b..b"};
static const char *const DOG_Z[12] = {
  "................",
  "................",
  "................",
  "................",
  "................",
  "...bbbbbbbbbb...",
  "..bbbbbbbbbbbb..",
  ".dbbbbbbbbbbbbt.",
  ".dbebbbbbbbbbbtt",
  ".bbbbbbbbbbbbbt.",
  ".nbbllllllllbb..",
  "..bbbbbbbbbbbb.."};

static const char *const RAB_A[12] = {
  "..........bb.bb.",
  "..........bd.bd.",
  "..........bbbbb.",
  "..........bebbn.",
  "..........bbbbb.",
  "..bbbbbbbbbbbbb.",
  ".tbbbbbbbbbbbbb.",
  "..bbbbbbbbbbbb..",
  "..bllllllllbbb..",
  "..bbbbbbbbbbbb..",
  "..bb..bb..bb.bb.",
  "..b...b....b..b."};
static const char *const RAB_B[12] = {
  "..........bb.bb.",
  "..........bd.bd.",
  "..........bbbbb.",
  "..........bebbn.",
  "..........bbbbb.",
  "..bbbbbbbbbbbbb.",
  ".tbbbbbbbbbbbbb.",
  "..bbbbbbbbbbbb..",
  "..bllllllllbbb..",
  "..bbbbbbbbbbbb..",
  "...bb..bb..bb.bb",
  "...b...b....b..b"};
static const char *const RAB_Z[12] = {
  "................",
  "................",
  "................",
  "................",
  "................",
  "..dd............",
  "..bbbbbbbbbb....",
  ".bbebbbbbbbbbb..",
  ".bbbbbbbbbbbbbbt",
  ".nbbbbbbbbbbbbt.",
  "..bllllllllbb...",
  "...bbbbbbbbbb..."};
static const char *const CHK_A[12] = {
  "................",
  "................",
  "................",
  "..........bbbb..",
  ".........bbbbbb.",
  ".........bbebbbn",
  "..bbbb...bbbbbb.",
  ".bbbbbbbbbbbbbb.",
  "tbbbbbbbbbbbbb..",
  ".bbllllllllbbb..",
  "..bbbbbbbbbbb...",
  "......n..n......"};
static const char *const CHK_B[12] = {
  "................",
  "................",
  "................",
  "..........bbbb..",
  ".........bbbbbb.",
  ".........bbebbbn",
  "..bbbb...bbbbbb.",
  ".bbbbbbbbbbbbbb.",
  "tbbbbbbbbbbbbb..",
  ".bbllllllllbbb..",
  "..bbbbbbbbbbb...",
  ".....n....n....."};
static const char *const CHK_Z[12] = {
  "................",
  "................",
  "................",
  "................",
  "................",
  "................",
  "....bbbbbbbb....",
  "..bbbbbbbbbbbb..",
  ".bbbebbbbbbbbbb.",
  ".nbbbbbbbbbbbbb.",
  "..bllllllllllb..",
  "...bbbbbbbbbb..."};

struct Look {
  const char *const *a, *const *b, *const *z;
  uint16_t body, light, dark, nose;
  const char *cry;
};
static const Look CAT = {CAT_A, CAT_B, CAT_Z, 0xFD20, 0xFFB4, 0x8A20, 0xF81F, "Meow!"};   // orange cat
static const Look DOG = {DOG_A, DOG_B, DOG_Z, 0xCC80, 0xF7BA, 0x7240, 0xF81F, "Woof!"};   // brown dog
static const Look RAB = {RAB_A, RAB_B, RAB_Z, 0xDEFB, 0xFFFF, 0xFBB5, 0xF81F, "Hop hop!"};  // white rabbit
static const Look CHK = {CHK_A, CHK_B, CHK_Z, 0xFFE0, 0xFFF3, 0xCC00, 0xFD20, "Peep peep!"};  // yellow chick
static const Look *const LOOKS[4] = {&CAT, &DOG, &RAB, &CHK};

#define SC 3
#define SPR_W (16 * SC)
#define SPR_H (12 * SC)
#define MARGIN 12
#define HOPMAX 8
static uint16_t buf[SPR_W * SPR_H];

static uint16_t colorOf(const Look &lk, char c, uint16_t bg) {
  switch (c) {
    case 'b': return lk.body;
    case 'l': return lk.light;
    case 't': return lk.body;
    case 'd': return lk.dark;
    case 'o': return lk.dark;
    case 'e': return 0x0000;
    case 'n': return lk.nose;
    default: return bg;
  }
}

// draws the sprite into buf (margin on the side it came from, room above for hops) and pushes it to the screen
static int stageY = 0;
static int previousX = 0, previousY = 0;
static bool previousFrame = false;

static void resetFrame() {
  previousFrame = false;
}

static void drawHead(const Look &lk, int x, int y, bool faceRight, bool sleeping) {
  const bool cat = &lk == &CAT, dog = &lk == &DOG, rabbit = &lk == &RAB;
  const int cx = x + (sleeping ? 8 : faceRight ? 12 : 4) * SC;
  const int top = y + (sleeping ? 4 : 3) * SC;
  const uint16_t outline = lk.dark, inner = lk.body;

  if (cat) {
    tft.fillTriangle(cx - 12, top + 5, cx - 9, top - 8, cx - 1, top + 3, outline);
    tft.fillTriangle(cx + 1, top + 3, cx + 9, top - 8, cx + 12, top + 5, outline);
    tft.fillTriangle(cx - 9, top + 2, cx - 8, top - 3, cx - 4, top + 2, lk.nose);
    tft.fillTriangle(cx + 4, top + 2, cx + 8, top - 3, cx + 9, top + 2, lk.nose);
  } else if (dog) {
    tft.fillRoundRect(cx - 15, top + 1, 9, 18, 5, outline);
    tft.fillRoundRect(cx + 6, top + 1, 9, 18, 5, outline);
  } else if (rabbit) {
    tft.fillRoundRect(cx - 10, top - 20, 8, 24, 4, outline);
    tft.fillRoundRect(cx + 2, top - 20, 8, 24, 4, outline);
    tft.fillRoundRect(cx - 8, top - 16, 3, 16, 2, lk.light);
    tft.fillRoundRect(cx + 4, top - 16, 3, 16, 2, lk.light);
  } else {
    tft.fillTriangle(cx - 3, top + 2, cx, top - 7, cx + 4, top + 2, outline);
  }

  tft.fillRoundRect(cx - 13, top, 26, 22, 9, outline);
  tft.fillRoundRect(cx - 10, top + 2, 20, 17, 7, inner);

  if (dog) {
    tft.fillRoundRect(cx + (faceRight ? 2 : -14), top + 10, 14, 9, 4, lk.light);
    tft.fillCircle(cx + (faceRight ? 12 : -12), top + 12, 3, lk.nose);
  } else if (cat || rabbit) {
    tft.fillCircle(cx - 4, top + 13, 4, lk.light);
    tft.fillCircle(cx + 4, top + 13, 4, lk.light);
    tft.fillTriangle(cx - 2, top + 10, cx + 2, top + 10, cx, top + 14, lk.nose);
    if (cat) {
      tft.drawLine(cx - 7, top + 14, cx - 15, top + 12, lk.light);
      tft.drawLine(cx - 7, top + 17, cx - 15, top + 18, lk.light);
      tft.drawLine(cx + 7, top + 14, cx + 15, top + 12, lk.light);
      tft.drawLine(cx + 7, top + 17, cx + 15, top + 18, lk.light);
    }
  } else {
    tft.fillTriangle(cx - 2, top + 10, cx + 11, top + 13, cx - 2, top + 16, lk.nose);
  }

  if (sleeping) {
    tft.drawLine(cx - 8, top + 7, cx - 3, top + 7, TFT_BLACK);
    tft.drawLine(cx + 3, top + 7, cx + 8, top + 7, TFT_BLACK);
  } else {
    tft.fillCircle(cx - 5, top + 7, 2, TFT_BLACK);
    tft.fillCircle(cx + 5, top + 7, 2, TFT_BLACK);
    tft.drawPixel(cx - 5, top + 6, TFT_WHITE);
    tft.drawPixel(cx + 5, top + 6, TFT_WHITE);
  }
}

static void push(const Look &lk, const char *const *rows, int x, int hop, bool faceRight, uint16_t bg) {
  const int y = stageY - hop;
  if (previousFrame) tft.fillRect(previousX - 16, previousY - 14, SPR_W + 32, SPR_H + 20, bg);
  for (int i = 0; i < SPR_W * SPR_H; i++) buf[i] = bg;
  for (int r = 0; r < 12; r++)
    for (int c = 0; c < 16; c++) {
      const char ch = rows[r][faceRight ? c : 15 - c];
      if (ch == '.') continue;
      const uint16_t col = colorOf(lk, ch, bg);
      for (int dy = 0; dy < SC; dy++)
        for (int dx = 0; dx < SC; dx++) buf[(r * SC + dy) * SPR_W + c * SC + dx] = col;
    }
  tft.pushImage(x, y, SPR_W, SPR_H, buf);
  drawHead(lk, x, y, faceRight, rows == lk.z);
  previousX = x;
  previousY = y;
  previousFrame = true;
}

static bool tapped() {
  int tx, ty;
  return touchPoll(tx, ty) == G_TAP;
}

// walks (or runs, or hops) from x0 to x1 in ms milliseconds; false when a tap ended it
static bool moveTo(const Look &lk, int x0, int x1, uint32_t ms, bool hop, uint16_t bg) {
  const bool right = x1 >= x0;
  const uint32_t t0 = millis();
  uint32_t frame = 0;
  for (;;) {
    const uint32_t el = millis() - t0;
    if (el >= ms) return true;
    const int x = x0 + (int)((int64_t)(x1 - x0) * el / ms);
    int h = 0;
    if (hop) {
      const float ph = (float)(el % 560) / 560.0f;
      h = (int)(4.0f * ph * (1.0f - ph) * HOPMAX);
    }
    push(lk, ((frame++ / 3) & 1) ? lk.b : lk.a, x, h, right, bg);
    if (tapped()) return false;
    delay(24);
  }
}

// stands still for ms milliseconds (a little hop now and then when it is happy)
static bool stay(const Look &lk, int x, bool right, uint32_t ms, bool hops, uint16_t bg) {
  const uint32_t t0 = millis();
  while (millis() - t0 < ms) {
    const uint32_t el = millis() - t0;
    int h = 0;
    if (hops && (el % 1200) < 300) {
      const float ph = (float)(el % 1200) / 300.0f;
      h = (int)(4.0f * ph * (1.0f - ph) * (HOPMAX - 2));
    }
    push(lk, lk.a, x, h, right, bg);
    if (tapped()) return false;
    delay(32);
  }
  return true;
}

// kind: 1 cat, 2 dog, 3 any of the four, 4 rabbit, 5 chick.  A different animal / action every time.
void petPlay(int hour24, int minute, int petKind) {
  int idx;
  switch (petKind) {
    case 1: idx = 0; break;
    case 2: idx = 1; break;
    case 4: idx = 2; break;
    case 5: idx = 3; break;
    default: idx = (int)(esp_random() % 4); break;
  }
  const Look &lk = *LOOKS[idx];
  const int W = tft.width(), H = tft.height();
  const int bandH = 72, by = H - bandH;
  const uint16_t BG = 0x0841, EDGE = 0x39E7, GROUND = 0x3A87;
  stageY = H - 4 - SPR_H;
  resetFrame();

  tft.fillRect(0, by, W, bandH, BG);
  tft.drawFastHLine(0, by, W, EDGE);
  tft.drawFastHLine(0, H - 4, W, GROUND);
  tft.fillRect(0, H - 3, W, 3, 0x1A04);

  char tm[16];
  if (settings.clock24) snprintf(tm, sizeof(tm), "%02d:%02d", hour24, minute);
  else snprintf(tm, sizeof(tm), "%d:%02d %s", hour24 % 12 == 0 ? 12 : hour24 % 12, minute, hour24 < 12 ? "AM" : "PM");
  char msg[48];
  snprintf(msg, sizeof(msg), "%s  %s", lk.cry, tm);
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(TFT_WHITE, BG);
  tft.drawString(msg, W / 2, by + 3, 2);

  const int outL = -SPR_W - MARGIN, outR = W + MARGIN;
  const bool right = (esp_random() & 1) != 0;
  const int from = right ? outL : outR, to = right ? outR : outL;
  // the action: 0 walk, 1 run, 2 hop along, 3 stop in the middle and look around, 4 nap, 5 there and back
  const int act = esp_random() % 8;
  Serial.printf("Mascot: animal %d, action %d\n", idx, act);

  switch (act) {
    case 0: moveTo(lk, from, to, 5200, false, BG); break;
    case 1: moveTo(lk, from, to, 3000, false, BG); break;
    case 2: moveTo(lk, from, to, 4800, true, BG); break;
    case 3: {
      const int mid = W / 2 - SPR_W / 2 + (int)(esp_random() % 61) - 30;
      if (!moveTo(lk, from, mid, 1700, false, BG)) break;
      if (!stay(lk, mid, right, 1200, true, BG)) break;
      if (!stay(lk, mid, !right, 500, false, BG)) break;
      moveTo(lk, mid, to, 1700, false, BG);
      break;
    }
    case 4: {
      const bool left = (esp_random() & 1) != 0;
      const int x = left ? 14 : W - SPR_W - 14;
      push(lk, lk.z, x, 0, true, BG);
      const uint32_t t0 = millis();
      uint32_t lastBreath = t0;
      int z = 0;
      while (millis() - t0 < 6000) {
        const uint32_t elapsed = millis() - t0;
        if (elapsed - lastBreath >= 650) {
          lastBreath = elapsed;
          push(lk, lk.z, x, ((elapsed / 650) & 1) ? 1 : 0, true, BG);
        }
        // Zzz drifting up from the head
        if ((elapsed / 700) != (uint32_t)z) {
          z = elapsed / 700;
          tft.fillRect(x + SPR_W + 2, by + 22, 40, 22, BG);
          tft.setTextDatum(BL_DATUM);
          tft.setTextColor(0xBDF7, BG);
          const int k = z % 3;
          tft.drawString("z", x + SPR_W + 4, by + 40 - k * 4, 2);
          if (k >= 1) tft.drawString("Z", x + SPR_W + 14, by + 34 - k * 4, 2);
          if (k >= 2) tft.drawString("Z", x + SPR_W + 26, by + 28 - k * 3, 4);
        }
        if (tapped()) break;
        delay(40);
      }
      break;
    }
    case 5: {
      const int far = right ? W - SPR_W - 10 : 10;
      const int near = right ? 10 : W - SPR_W - 10;
      if (!moveTo(lk, from, far, 1600, false, BG)) break;
      if (!moveTo(lk, far, near, 2000, true, BG)) break;
      moveTo(lk, near, from, 1600, false, BG);
      break;
    }
    case 6: {
      const int mid = W / 2 - SPR_W / 2;
      if (!moveTo(lk, from, mid, 1700, true, BG)) break;
      if (!stay(lk, mid, right, 900, true, BG)) break;
      moveTo(lk, mid, to, 2200, true, BG);
      break;
    }
    default: {
      const int mid = W / 2 - SPR_W / 2;
      if (!moveTo(lk, from, mid, 1700, false, BG)) break;
      if (!stay(lk, mid, right, 2300, true, BG)) break;
      moveTo(lk, mid, to, 1700, false, BG);
      break;
    }
  }
}
