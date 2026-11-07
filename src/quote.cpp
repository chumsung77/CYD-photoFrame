// Quotes: one line of comfort, a joke or a Bible verse from quotes.txt on the SD card (one entry per line,
// chosen at random), drawn in a band at the bottom of the screen in the font quotes.fnt (made on the PC with
// tools/make_font.py from any TTF, so a handwriting / calligraphy font can be used, Korean included).
// Without quotes.fnt the plain built-in font is used (English letters only).
#include <esp_system.h>
#include "app.h"
#include "gfx.h"
#include "photos.h"

// ---------------------------------------------------------------- the font file (CYF1)
// header: "CYF1", u16 line height, u16 ascent, u32 glyph count, u32 index offset
// index (sorted by code): u16 code, u8 w, u8 h, i8 xoff, i8 yoff, u8 advance, u8 0, u32 bitmap offset
// bitmap: w*h alpha values of 4 bits, two per byte (high nibble first)
static uint32_t qStart = 0;
#define Q_BUDGET_MS 4500   // everything for one quote must be done within this, else it is skipped (the boot must never wait)
static bool qLate() { return millis() - qStart > Q_BUDGET_MS; }

static SdBaseFile fnt;
static bool fntOk = false, fntTried = false;
static uint16_t lineH = 28, asc = 22;
static uint32_t gCount = 0, gIndex = 16;

struct Glyph {
  uint16_t code;
  uint8_t w, h;
  int8_t xo, yo;
  uint8_t adv;
  uint32_t off;
  bool ok;
};

static void fontOpen() {
  if (fntTried) return;
  fntTried = true;
  if (!photosOpenQuoteFile("quotes.fnt", fnt) && !photosOpenQuoteFile("fortune.fnt", fnt)) return;   // (fortune.fnt = the old name)
  uint8_t h[16];
  if (fnt.read(h, 16) != 16 || memcmp(h, "CYF1", 4) != 0) { fnt.close(); return; }
  lineH = h[4] | (h[5] << 8);
  asc = h[6] | (h[7] << 8);
  gCount = h[8] | (h[9] << 8) | (h[10] << 16) | ((uint32_t)h[11] << 24);
  gIndex = h[12] | (h[13] << 8) | (h[14] << 16) | ((uint32_t)h[15] << 24);
  fntOk = gCount > 0;
}

// The glyph index (12 bytes per glyph, about 30 KB) is read into RAM once per drawing: a search in the file costs
// a dozen SD reads for every letter, in RAM it costs nothing. (If there is no memory for it, the file is searched.)
static uint8_t *idxMem = nullptr;

static void indexLoad() {
  idxMem = nullptr;
  if (!fntOk) return;
  idxMem = (uint8_t *)malloc(12UL * gCount);
  if (!idxMem) return;
  if (!fnt.seekSet(gIndex)) { free(idxMem); idxMem = nullptr; return; }
  uint32_t left = 12UL * gCount, at = 0;
  while (left) {
    const int r = fnt.read(idxMem + at, left > 512 ? 512 : left);
    if (r <= 0) { free(idxMem); idxMem = nullptr; return; }
    at += r;
    left -= r;
  }
}

static void indexFree() {
  if (idxMem) free(idxMem);
  idxMem = nullptr;
}

#define GCACHE 48
static Glyph gc[GCACHE];  // small cache: the same letters come again and again

static bool glyphGet(uint16_t code, Glyph &g) {
  Glyph &c = gc[code % GCACHE];
  if (c.ok && c.code == code) { g = c; return true; }
  uint32_t lo = 0, hi = gCount;
  uint8_t e[12];
  while (lo < hi) {
    const uint32_t mid = (lo + hi) / 2;
    if (idxMem) memcpy(e, idxMem + 12UL * mid, 12);
    else if (!fnt.seekSet(gIndex + 12UL * mid) || fnt.read(e, 12) != 12) return false;
    const uint16_t cd = e[0] | (e[1] << 8);
    if (cd == code) {
      g.code = code;
      g.w = e[2];
      g.h = e[3];
      g.xo = (int8_t)e[4];
      g.yo = (int8_t)e[5];
      g.adv = e[6];
      g.off = e[8] | (e[9] << 8) | (e[10] << 16) | ((uint32_t)e[11] << 24);
      g.ok = true;
      c = g;
      return true;
    }
    if (cd < code) lo = mid + 1;
    else hi = mid;
  }
  return false;
}

// ---------------------------------------------------------------- the quote
static char quote[420];   // the entry as read: "text | who"

// Picking does not count or walk through the file (a file with 10000 entries is about 1 MB: that would take
// seconds on every power-on). A random place in the file is chosen, the rest of that line is skipped, and the next
// whole line is the quote. Empty lines and lines starting with # are skipped (a new random place is tried).
static bool readLine(SdBaseFile &f, char *out, int cap, bool keep) {  // reads up to the end of a line; returns false at the end of the file
  int len = 0, guard = 0;
  uint8_t c;
  for (;;) {
    if (++guard > 3000 || ((guard & 255) == 0 && qLate())) return len > 0;   // (no line is that long: a damaged file must not hang the frame)
    if (f.read(&c, 1) != 1) return len > 0;
    if (c == '\n') return true;
    if (c == '\r') continue;
    if (keep && len < cap - 1) { out[len++] = (char)c; out[len] = 0; }
    else if (!keep) len = 1;
  }
}

static bool quotePick() {
  SdBaseFile f;
  if (!photosOpenQuoteFile("quotes.txt", f)) return false;
  const uint32_t size = f.fileSize();
  if (size < 2) { f.close(); return false; }
  static char prev[40] = "";
  bool ok = false;
  for (int tries = 0; tries < 30 && !ok; tries++) {
    const uint32_t pos = esp_random() % size;
    f.seekSet(pos);
    if (pos > 0) readLine(f, nullptr, 0, false);        // the rest of the line that was hit
    quote[0] = 0;
    if (f.curPosition() >= size) {                      // it was the last line: start again from the top
      f.seekSet(0);
    }
    readLine(f, quote, sizeof(quote), true);
    // a UTF-8 byte order mark at the very beginning of the file
    if ((uint8_t)quote[0] == 0xEF && (uint8_t)quote[1] == 0xBB && (uint8_t)quote[2] == 0xBF) memmove(quote, quote + 3, strlen(quote) - 2);
    if (quote[0] == 0 || quote[0] == '#') continue;
    if (strncmp(prev, quote, sizeof(prev) - 1) == 0 && tries < 10) continue;  // not the same one twice in a row
    ok = true;
  }
  f.close();
  if (ok) { strncpy(prev, quote, sizeof(prev) - 1); prev[sizeof(prev) - 1] = 0; }
  return ok;
}

// ---------------------------------------------------------------- layout and drawing
struct Item {
  uint16_t code;
  uint8_t adv;
  bool author;
};
#define MAXC 240
static Item items[MAXC];
static int nItems;

static int advOf(uint16_t code) {
  if (fntOk) {
    Glyph g;
    if (glyphGet(code, g)) return g.adv;
    if (code == ' ') return lineH / 3;
    return lineH / 2;
  }
  char s[2] = {(char)(code < 128 ? code : '?'), 0};
  return tft.textWidth(s, 2);
}

static uint16_t nextCode(const char *&p) {  // UTF-8 -> code point (BMP only)
  const uint8_t c = (uint8_t)*p++;
  if (c < 0x80) return c;
  if ((c & 0xE0) == 0xC0 && *p) { const uint8_t d = *p++; return ((c & 0x1F) << 6) | (d & 0x3F); }
  if ((c & 0xF0) == 0xE0 && p[0] && p[1]) {
    const uint8_t d = *p++, e = *p++;
    return ((c & 0x0F) << 12) | ((d & 0x3F) << 6) | (e & 0x3F);
  }
  while (((uint8_t)*p & 0xC0) == 0x80) p++;  // something longer (4 bytes): skipped
  return '?';
}

static uint16_t bgCol = 0x0845, fgCol = 0xFFF5, whoCol = 0xCE79, lineCol = 0xC5A0;
static uint16_t lut[16];

static void makeLut(uint16_t fg) {
  const int fr = (fg >> 11) & 31, fgn = (fg >> 5) & 63, fb = fg & 31;
  const int br = (bgCol >> 11) & 31, bgn = (bgCol >> 5) & 63, bb = bgCol & 31;
  for (int a = 0; a < 16; a++) {
    const int r = br + (fr - br) * a / 15, g = bgn + (fgn - bgn) * a / 15, b = bb + (fb - bb) * a / 15;
    lut[a] = (r << 11) | (g << 5) | b;
  }
}

static uint16_t gbuf[40 * 40];

static void drawGlyph(uint16_t code, int x, int y) {  // x = pen position, y = top of the line
  if (!fntOk) {
    char s[2] = {(char)(code < 128 ? code : '?'), 0};
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(tft.color565(255, 255, 245), bgCol);
    tft.drawString(s, x, y + 2, 2);
    return;
  }
  Glyph g;
  if (!glyphGet(code, g) || g.w == 0 || g.h == 0 || g.off == 0 || g.w > 40 || g.h > 40) return;
  static uint8_t bm[40 * 40 / 2 + 2];
  const int nbytes = (g.w * g.h + 1) / 2;
  if (!fnt.seekSet(g.off) || fnt.read(bm, nbytes) != nbytes) return;
  for (int p = 0; p < g.w * g.h; p++) {
    const uint8_t a = (p & 1) ? (bm[p >> 1] & 15) : (bm[p >> 1] >> 4);
    gbuf[p] = lut[a];
  }
  tft.pushImage(x + g.xo, y + g.yo, g.w, g.h, gbuf);
}

// Draws the band at the bottom, bottomMargin pixels above the edge. Returns false if there is nothing to show.
static bool quoteDraw2(int bottomMargin);

bool quoteDraw(int bottomMargin) {
  const uint32_t t0 = millis();
  qStart = t0;
  Serial.println("Quotes: start");
  fontOpen();
  Serial.printf("Quotes: font %s after %lu ms\n", fntOk ? "found" : "missing", (unsigned long)(millis() - t0));
  if (!quotePick()) { Serial.println("Quotes: no quote could be read"); return false; }
  Serial.printf("Quotes: picked after %lu ms\n", (unsigned long)(millis() - t0));
  if (qLate()) return false;
  indexLoad();
  const bool ok = quoteDraw2(bottomMargin);
  indexFree();
  Serial.printf("Quotes: ready in %lu ms\n", (unsigned long)(millis() - t0));
  return ok;
}

static bool quoteDraw2(int bottomMargin) {
  const int W = tft.width(), H = tft.height();
  const int lh = fntOk ? lineH : 20;
  const int maxW = W - 22;

  // text and who
  char *who = strstr(quote, " | ");
  if (who) { *who = 0; who += 3; }
  nItems = 0;
  const char *p = quote;
  while (*p && nItems < MAXC - 40) {
    const uint16_t c = nextCode(p);
    if (c < ' ') continue;
    items[nItems++] = {c, (uint8_t)advOf(c), false};
  }
  const int textEnd = nItems;
  if (who) {
    p = who;
    const uint16_t dash = 0x2014;  // "— "
    Glyph gd;
    bool hasDash = fntOk && glyphGet(dash, gd);
    items[nItems++] = {hasDash ? dash : (uint16_t)'-', (uint8_t)advOf(hasDash ? dash : '-'), true};
    items[nItems++] = {' ', (uint8_t)advOf(' '), true};
    while (*p && nItems < MAXC) {
      const uint16_t c = nextCode(p);
      if (c < ' ') continue;
      items[nItems++] = {c, (uint8_t)advOf(c), true};
    }
  }

  // break into lines (at spaces; a word that is too long is broken anywhere)
  int lineStart[8], lineEnd[8], lineW[8], lines = 0;
  int i = 0;
  while (i < nItems && lines < 6) {
    const bool au = items[i].author;
    int w = 0, j = i, lastSpace = -1, wAtSpace = 0;
    while (j < nItems && items[j].author == au) {
      if (w + items[j].adv > maxW && j > i) break;
      if (items[j].code == ' ') { lastSpace = j; wAtSpace = w; }
      w += items[j].adv;
      j++;
    }
    int e = j, ew = w;
    if (j < nItems && items[j].author == au && lastSpace > i) { e = lastSpace; ew = wAtSpace; }  // break at the last space
    lineStart[lines] = i;
    lineEnd[lines] = e;
    lineW[lines] = ew;
    lines++;
    i = e;
    while (i < nItems && items[i].code == ' ' && items[i].author == au) i++;  // the space at the break is dropped
  }
  (void)textEnd;
  if (lines == 0) return false;

  const int bandH = lines * lh + 12;
  const int y0 = H - bottomMargin - bandH;
  tft.fillRect(0, y0, W, bandH, bgCol);
  tft.drawFastHLine(0, y0, W, lineCol);
  tft.drawFastHLine(0, y0 + 1, W, 0x4A20);
  for (int l = 0; l < lines; l++) {
    const bool au = items[lineStart[l]].author;
    makeLut(au ? whoCol : fgCol);
    int x = au ? W - 10 - lineW[l] : (W - lineW[l]) / 2;
    const int y = y0 + 7 + l * lh;
    for (int k = lineStart[l]; k < lineEnd[l]; k++) {
      drawGlyph(items[k].code, x, y);
      x += items[k].adv;
    }
    yield();
  }
  Serial.printf("Quotes: %d lines, font %s\n", lines, fntOk ? "quotes.fnt" : "built-in");
  return true;
}

// ---- short texts in the quotes.fnt font (used by the "years ago" badge)
bool quoteFontAvailable() {
  fontOpen();
  return fntOk;
}

int quoteLineHeight() {
  fontOpen();
  return fntOk ? lineH : 20;
}

int quoteTextWidth(const char *s) {
  fontOpen();
  int w = 0;
  while (*s) {
    const uint16_t c = nextCode(s);
    if (c < ' ') continue;
    w += advOf(c);
  }
  return w;
}

void quoteTextDraw(const char *s, int x, int yTop, uint16_t fg, uint16_t bg) {
  fontOpen();
  const uint16_t oldBg = bgCol;
  bgCol = bg;
  makeLut(fg);
  while (*s) {
    const uint16_t c = nextCode(s);
    if (c < ' ') continue;
    drawGlyph(c, x, yTop);
    x += advOf(c);
  }
  bgCol = oldBg;
}