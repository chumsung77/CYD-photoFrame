// A small pixel pet that marks the full hour: it walks across the bottom of the screen or takes a nap in a corner
// for about 10 seconds, with the time. It plays on its own little stage (a strip at the bottom with its own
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

#define SC 2
#define SPR_W (16 * SC)
#define SPR_H (12 * SC)
#define MARGIN 8
#define HOPMAX 10
static uint16_t buf[(SPR_W + MARGIN) * (SPR_H + HOPMAX)];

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
static void push(const Look &lk, const char *const *rows, int x, int hop, bool faceRight, uint16_t bg) {
  const int bw = SPR_W + MARGIN, bh = SPR_H + HOPMAX;
  const int ox = faceRight ? MARGIN : 0;
  for (int i = 0; i < bw * bh; i++) buf[i] = bg;
  const int oy = HOPMAX - hop;
  for (int r = 0; r < 12; r++)
    for (int c = 0; c < 16; c++) {
      const char ch = rows[r][faceRight ? c : 15 - c];
      if (ch == '.') continue;
      const uint16_t col = colorOf(lk, ch, bg);
      for (int dy = 0; dy < SC; dy++)
        for (int dx = 0; dx < SC; dx++) buf[(oy + r * SC + dy) * bw + ox + c * SC + dx] = col;
    }
  tft.pushImage(x - ox, stageY - HOPMAX, bw, bh, buf);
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
    delay(35);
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
    delay(40);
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
  const int bandH = 56, by = H - bandH;
  const uint16_t BG = 0x0841, EDGE = 0x39E7, GROUND = 0x3A87;
  stageY = H - 4 - SPR_H;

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
  const int act = esp_random() % 6;
  Serial.printf("Mascot: animal %d, action %d\n", idx, act);

  switch (act) {
    case 0: moveTo(lk, from, to, 9000, false, BG); break;
    case 1: moveTo(lk, from, to, 4500, false, BG); break;
    case 2: moveTo(lk, from, to, 8000, true, BG); break;
    case 3: {
      const int mid = W / 2 - SPR_W / 2 + (int)(esp_random() % 61) - 30;
      if (!moveTo(lk, from, mid, 3500, false, BG)) break;
      if (!stay(lk, mid, right, 3000, true, BG)) break;
      if (!stay(lk, mid, !right, 1000, false, BG)) break;   // turns round
      moveTo(lk, mid, to, 3000, false, BG);
      break;
    }
    case 4: {
      const bool left = (esp_random() & 1) != 0;
      const int x = left ? 14 : W - SPR_W - 14;
      push(lk, lk.z, x, 0, true, BG);
      int z = 0;
      const uint32_t t0 = millis();
      while (millis() - t0 < 10000) {
        // Zzz drifting up from the head
        if (((millis() - t0) / 700) != (uint32_t)z) {
          z = (millis() - t0) / 700;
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
    default: {
      const int far = right ? W - SPR_W - 10 : 10;
      const int near = right ? 10 : W - SPR_W - 10;
      if (!moveTo(lk, from, far, 3000, false, BG)) break;
      if (!moveTo(lk, far, near, 4000, false, BG)) break;
      moveTo(lk, near, from, 3000, false, BG);
      break;
    }
  }
}
