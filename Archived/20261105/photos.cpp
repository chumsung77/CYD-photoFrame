// Random order without repeats, for any number of photos and without a list in memory: a "Feistel"
// permutation turns a counter k = 0, 1, 2 ... into slot numbers of the root folder (32 bytes each) that visit every
// slot exactly once. A slot that holds a photo is shown, other slots are skipped. So no photo comes twice until all
// have been shown; then a new seed starts a new round. Seed and counter are kept in flash (a restart continues).
#include <Preferences.h>
#include <SPI.h>
#include <SdFat.h>
#include <JPEGDEC.h>
#include "app.h"
#include "photos.h"
#include "gfx.h"
#include "photo_fit.h"

static SPIClass sdSpi(VSPI);
static SdFat sd;
static uint64_t cardBytes = 0;     // read from the card once (every read is a command on the SD bus)
static int32_t cardFree = -2;      // free clusters: -2 = not counted yet, -1 = failed
static SdBaseFile root;
static SdBaseFile mroot;   // separate handle for the date scan (raw directory read)
static bool ready = false;
static uint32_t span = 0;      
static char lastName[64] = "";

#define HIST 128
static uint32_t hist[HIST];
static int histCount = 0, histTop = 0;
static uint32_t curPos = 0xFFFFFFFFUL;


// ---- the permutation
static uint32_t shufN = 0, shufSeed = 0, shufK = 0, shufMask = 0, shufSaved = 0;
static uint32_t seqLast = 0xFFFFFFFFUL;   // the photo shown last (the folder-order mode continues after it)
static int sinceSave = 0;
static int shufHalf = 1;

static uint32_t mix32(uint32_t x) {
  x ^= x >> 16;
  x *= 0x7FEB352Du;
  x ^= x >> 15;
  x *= 0x846CA68Bu;
  x ^= x >> 16;
  return x;
}

static void shufSetup(uint32_t n, uint32_t seed, uint32_t k) {
  shufN = n;
  shufSeed = seed;
  shufK = k;
  int bits = 2;
  while (bits < 32 && (1UL << bits) < n) bits++;
  shufHalf = (bits + 1) / 2;
  shufMask = (1UL << shufHalf) - 1;
}

static uint32_t feistel(uint32_t x) {
  uint32_t l = (x >> shufHalf) & shufMask, r = x & shufMask;
  for (uint32_t round = 0; round < 4; round++) {
    const uint32_t t = r;
    r = l ^ (mix32(r + shufSeed * 0x9E3779B1u + round * 0x85EBCA6Bu) & shufMask);
    l = t;
  }
  return (l << shufHalf) | r;
}

static uint32_t permute(uint32_t k) {  // k in 0..n-1 -> a slot in 0..n-1, every slot exactly once
  uint32_t x = feistel(k);
  while (x >= shufN) x = feistel(x);
  return x;
}

static void shufSave() {
  Preferences p;
  if (!p.begin("cydshuf", false)) return;
  p.putUInt("n", shufN);
  p.putUInt("seed", shufSeed);
  p.putUInt("k", shufK);
  p.putUInt("seq", seqLast);
  p.end();
  shufSaved = shufK;
}

static void shufLoad(uint32_t n) {
  Preferences p;
  uint32_t sn = 0, seed = 0, k = 0;
  if (p.begin("cydshuf", true)) {
    sn = p.getUInt("n", 0);
    seed = p.getUInt("seed", 0);
    k = p.getUInt("k", 0);
    seqLast = p.getUInt("seq", 0xFFFFFFFFUL);
    p.end();
  }
  if (seqLast != 0xFFFFFFFFUL && seqLast >= n * 32UL) seqLast = 0xFFFFFFFFUL;
  if (sn == n && seed != 0 && k < n) {
    shufSetup(n, seed, k);
    shufSaved = k;
  } else {
    shufSetup(n, esp_random() | 1, 0);
    shufSave();
  }
}

int photosShufflePercent() {
  return shufN ? (int)((uint64_t)shufK * 100 / shufN) : 0;
}

// ---- counting the photos, a few entries at a time (the slideshow goes on meanwhile)
static uint32_t cntPos = 0, cntTotal = 0;
static bool cntDone = false;

int photosCount() {
  return cntDone ? (int)cntTotal : -1;
}

int photosCountPercent() {
  if (cntDone) return 100;
  return span ? (int)((uint64_t)cntPos * 100 / span) : 0;
}

static bool isPhotoName(const char *n);

// The place (entry number) of quotes.txt / quotes.fnt in the root folder is kept in flash, so that the next power-on
// opens them at once. It is noted here while the photos are counted in the background (the whole folder is read
// then anyway); the whole count also tells for sure when a file is NOT there.
static void rootKey(const char *name, char key[16]) {
  uint32_t h = 5381;
  for (const char *p = name; *p; p++) h = h * 33 + (uint8_t)tolower(*p);
  snprintf(key, 16, "f%08lx", (unsigned long)h);
}

static void rootRemember(const char *name, int32_t slot) {
  char key[16];
  rootKey(name, key);
  const String ks = String(key) + "s";
  Preferences pr;
  if (!pr.begin("cydroot", false)) return;
  if (pr.getInt(key, -2) != slot || (slot < 0 && pr.getUInt(ks.c_str(), 0) != span)) {
    pr.putInt(key, slot);
    pr.putUInt(ks.c_str(), span);
  }
  pr.end();
}

static bool sawTxt = false, sawFnt = false, sawDir = false;

void photosCountStep() {
  if (cntDone || !ready) return;
  SdBaseFile e;
  char name[64];
  if (!root.seekSet(cntPos)) { cntDone = true; return; }
  for (int k = 0; k < 10; k++) {
    if (!e.openNext(&root, O_RDONLY)) {
      cntDone = true;
      break;
    }
    name[0] = 0;
    e.getName(name, sizeof(name));
    if (!e.isSubDir() && isPhotoName(name)) cntTotal++;
    else if (e.isSubDir() && name[0] == 'q' && strcasecmp(name, "quotes") == 0) { sawDir = true; rootRemember("quotes", e.dirIndex()); }
    else if (!e.isSubDir() && name[0] == 'q') {
      if (strcasecmp(name, "quotes.txt") == 0) { sawTxt = true; rootRemember("quotes.txt", e.dirIndex()); }
      else if (strcasecmp(name, "quotes.fnt") == 0) { sawFnt = true; rootRemember("quotes.fnt", e.dirIndex()); }
    }
    e.close();
    cntPos = root.curPosition();
  }
  if (cntDone) {  // the whole folder was read: what was not seen is not there
    Serial.printf("SD: folder count done: quotes.txt %s, quotes.fnt %s\n", sawTxt ? "seen" : "NOT seen", sawFnt ? "seen" : "NOT seen");
    if (!sawDir) rootRemember("quotes", -1);
    Serial.printf("SD: quotes folder %s\n", sawDir ? "seen" : "NOT seen");
    if (!sawTxt) rootRemember("quotes.txt", -1);
    if (!sawFnt) rootRemember("quotes.fnt", -1);
    rootRemember("fortune.fnt", -1);
  }
}

static bool isPhotoName(const char *n) {
  if (!n || n[0] == '.' || n[0] == '_') return false;
  if (strcasecmp(n, "logo.jpg") == 0) return false;
  const char *dot = strrchr(n, '.');
  return dot && (strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0 || strcasecmp(dot, ".jpe") == 0);  // .jpe = short name of .jpeg
}

static uint32_t probeEnd() {
  SdBaseFile e;
  auto hasEntryFrom = [&](uint32_t p) -> bool {
    yield();
    if (!root.seekSet(p)) return false;
    const bool ok = e.openNext(&root, O_RDONLY);
    if (ok) e.close();
    return ok;
  };
  if (!hasEntryFrom(0)) return 0;
  uint32_t lo = 0, hi = 65536;
  while (hi < (128UL << 20) && hasEntryFrom(hi)) {
    yield();
    lo = hi;
    hi *= 2;
  }
  while (hi - lo > 4096) {
    yield();
    const uint32_t mid = ((lo + hi) / 2) & ~31UL;
    if (hasEntryFrom(mid)) lo = mid;
    else hi = mid;
  }
  return hi;
}

bool photosBegin() {
  ready = false;
  cardBytes = 0;
  cardFree = -2;
  root.close();
  if (!sd.begin(SdSpiConfig(SD_CS, SHARED_SPI, SD_SCK_MHZ(20), &sdSpi)) && !sd.begin(SdSpiConfig(SD_CS, SHARED_SPI, SD_SCK_MHZ(10), &sdSpi))) {
    Serial.println("SD: mount failed");
    return false;
  }
  root = sd.open("/"); 
  mroot.close();
  mroot = sd.open("/");
  if (!root.isOpen()) return false;
  span = probeEnd();
  Serial.printf("SD: root folder entries end at %u bytes\n", (unsigned)span);
  ready = span >= 128;
  if (ready) shufLoad(span / 32);
  cntPos = 0;
  cntTotal = 0;
  sawTxt = sawFnt = false;
  cntDone = !ready;
  return ready;
}

// opens a file of the root folder by name (quotes.txt, fortune.fnt)
// A lookup by name reads the root folder from its start until it finds the name. With 15000 photos that is
// megabytes (many seconds), and for a name that is not there it is the whole folder, every time. So:
//  1. the place (entry number) found last time is kept in flash and opened directly;
//  2. a name that was not found is remembered too, as long as the folder has not grown;
//  3. otherwise only the end of the folder (the newest files, where a file copied last is) is searched,
//     and only if that fails, the whole folder once.
static bool nameIs(SdBaseFile &e, const char *name) {
  char n[40];
  n[0] = 0;
  e.getName(n, sizeof(n));
  return strcasecmp(n, name) == 0;
}

// (no whole-folder lookup by name any more: on a folder with 15000 photos it can take many seconds per name)
bool photosOpenRootFile(const char *name, SdBaseFile &f, uint32_t budgetMs) {
  // (a name search at the end of the folder; the count in the background finds the place for good)
  if (!ready) return false;
  if (f.isOpen()) f.close();
  const uint32_t t0 = millis();
  char key[16];
  rootKey(name, key);
  Preferences pr;
  int32_t slot = -2;
  uint32_t seenSpan = 0;
  if (pr.begin("cydroot", true)) {
    slot = pr.getInt(key, -2);
    seenSpan = pr.getUInt((String(key) + "s").c_str(), 0);
    pr.end();
  }
  bool found = false;
  if (slot >= 0 && f.open(&root, (uint16_t)slot, O_RDONLY)) {
    if (nameIs(f, name)) found = true;
    else f.close();
  }
  if (!found && slot == -1 && seenSpan == span) {  // not there last time, and nothing was added since
    Serial.printf("SD: %s not found (remembered)\n", name);
    return false;
  }
  if (!found && budgetMs == 0) return false;   // (only the remembered place was wanted)
  if (!found) {
    // the newest part of the folder (6000 entries = about 190 KB), within the time budget
    const uint32_t endSlot = span / 32;
    const uint32_t from = endSlot > 2000 ? endSlot - 2000 : 0;
    const uint32_t ts = millis();
    root.seekSet(from * 32);
    Serial.printf("SD: seek to entry %lu took %lu ms\n", (unsigned long)from, (unsigned long)(millis() - ts));
    SdBaseFile e;
    bool timeUp = false;
    uint32_t n = 0;
    while (e.openNext(&root, O_RDONLY)) {
      // name of the entry (a name longer than the buffer just fails to match)
      char sfn[48];
      sfn[0] = 0;
      e.getName(sfn, sizeof(sfn));
      if (n < 12) Serial.printf("SD:   #%lu slot %lu '%s' at %lu ms\n", (unsigned long)n, (unsigned long)e.dirIndex(), sfn, (unsigned long)(millis() - t0));
      const bool hit = strcasecmp(sfn, name) == 0;
      if (hit) {
        slot = e.dirIndex();
        e.close();
        found = f.open(&root, (uint16_t)slot, O_RDONLY);
        break;
      }
      e.close();
      ++n;
      if (millis() - t0 > budgetMs) { timeUp = true; break; }
      if ((n & 255) == 0) yield();
    }
    if (found) rootRemember(name, f.dirIndex());   // (only a find is remembered here: the search covers just the end of the folder)
    if (timeUp) Serial.printf("SD: search for %s stopped after %lu ms (%lu entries)\n", name, (unsigned long)(millis() - t0), (unsigned long)n);
  }
  Serial.printf("SD: %s %s in %lu ms\n", name, found ? "opened" : "not found", (unsigned long)(millis() - t0));
  return found;
}

// quotes.txt / quotes.fnt: first in the folder "quotes" (a small folder: opens at once), else in the root folder
// (there only at a remembered place, no slow search)
static SdBaseFile qdir;
static int qdirState = 0;   // 0 not tried, 1 open, 2 not there
bool photosOpenQuoteFile(const char *name, SdBaseFile &f) {
  if (!ready) return false;
  if (qdirState == 0) {
    qdirState = photosOpenRootFile("quotes", qdir, 2500) && qdir.isDir() ? 1 : 2;
    Serial.printf("SD: quotes folder %s\n", qdirState == 1 ? "found" : "not found");
  }
  if (f.isOpen()) f.close();
  if (qdirState == 1 && f.open(&qdir, name, O_RDONLY)) {
    Serial.printf("SD: %s opened from the quotes folder\n", name);
    return true;
  }
  return photosOpenRootFile(name, f, 0);
}

bool photosCardInfo(uint64_t &bytes, int &fatBits) {
  if (!ready) return false;
  if (cardBytes == 0) {
    SdCard *c = sd.card();
    if (!c) return false;
    cardBytes = (uint64_t)c->sectorCount() * 512ULL;
  }
  bytes = cardBytes;
  fatBits = sd.fatType();  // 16 or 32 (this SdFat type does not do exFAT)
  return true;
}

// Used and free space (counted once: the card's file table is read, a few seconds on a big card).
bool photosCardUsage(uint64_t &usedB, uint64_t &freeB) {
  if (!ready) return false;
  if (cardFree == -2) cardFree = sd.vol()->freeClusterCount();
  if (cardFree < 0) return false;
  const uint64_t bpc = sd.vol()->bytesPerCluster();
  const uint64_t total = sd.vol()->clusterCount();
  freeB = (uint64_t)cardFree * bpc;
  usedB = (total - (uint64_t)cardFree) * bpc;
  return true;
}

bool photosCardUsageKnown() {
  return cardFree != -2;
}

bool photosReady() {
  return ready;
}

uint32_t photosFolderBytes() {
  return span;
}

const char *photosLastName() {
  return lastName;
}

#include "logo_data.h" // 빌드 시 자동 생성되는 내장 로고 헤더

bool showLogoFile() {
  if (LOGO_JPG_LEN == 0) {
    Serial.println("Logo data is empty. Please check if logo.jpg exists next to platformio.ini.");
    return false;
  }

  static PhotoFit logoFit;
  static uint16_t logoRsBuf[512];
  static JPEGDEC logoDec;  // static: the decoder object is too big for the 8 KB task stack

  auto jDraw = [](JPEGDRAW *d) -> int {
    if (!d || !d->pPixels) return 0;
    yield();
    photoFitDrawBlock(logoFit, d->x, d->y, d->iWidth, d->iHeight, d->pPixels, logoRsBuf, sizeof(logoRsBuf) / sizeof(logoRsBuf[0]),
                      [](int x, int y, int w, int h, uint16_t *px) {
                        if (px) tft.pushImage(x, y, w, h, px);
                      });
    return 1;
  };

  // decoded straight from flash: no RAM copy (the logo is ~70 KB)
  if (!logoDec.openRAM((uint8_t *)LOGO_JPG, LOGO_JPG_LEN, jDraw)) {
    Serial.println("Failed to open the logo (must be a baseline JPEG, not progressive).");
    return false;
  }

  bool ok = false;
  const int jw = logoDec.getWidth(), jh = logoDec.getHeight();
  if (jw > 0 && jh > 0) {
    photoFitPlan(logoFit, jw, jh, tft.width(), tft.height(), PHOTO_FIT_CONTAIN);
    const int option = logoFit.div == 2 ? JPEG_SCALE_HALF : logoFit.div == 4 ? JPEG_SCALE_QUARTER : logoFit.div == 8 ? JPEG_SCALE_EIGHTH : 0;
    tft.fillScreen(TFT_BLACK);
    ok = logoDec.decode(0, 0, option) == 1;
  }
  logoDec.close();
  Serial.println(ok ? "Logo displayed from firmware flash memory." : "Logo decode failed.");
  return ok;
}

// Slot s holds a photo when a read starting exactly there returns a photo entry that sits exactly at s.
// (A slot inside a long name returns the entry after it, a deleted slot something later: both are no.)
static bool slotIsPhoto(uint32_t s) {
  SdBaseFile e;
  char name[64];
  if (!root.seekSet(s * 32UL)) return false;
  if (!e.openNext(&root, O_RDONLY)) return false;
  const bool here = root.curPosition() == (s + 1) * 32UL;
  name[0] = 0;
  e.getName(name, sizeof(name));
  const bool ok = here && !e.isSubDir() && isPhotoName(name);
  e.close();
  return ok;
}

// Shuffle off: the next photo in the order of the folder (after the one shown last; the end leads back to the start).
static bool seqNext(uint32_t &pos) {
  SdBaseFile e;
  char name[64];
  const uint32_t from = curPos != 0xFFFFFFFFUL ? curPos : seqLast;
  uint32_t start = from == 0xFFFFFFFFUL ? 0 : from + 32;
  for (int lap = 0; lap < 2; lap++) {
    if (root.seekSet(start)) {
      for (int k = 0; k < 20000; k++) {
        if ((k & 31) == 31) yield();
        if (!e.openNext(&root, O_RDONLY)) break;
        const uint32_t at = root.curPosition() - 32;
        name[0] = 0;
        e.getName(name, sizeof(name));
        const bool ok = !e.isSubDir() && isPhotoName(name);
        e.close();
        if (ok && at != curPos) {
          pos = at;
          return true;
        }
      }
    }
    start = 0;  // past the last file: start again at the first
  }
  return false;
}

bool photosNext(PhotoRef &r) {
  if (!ready || shufN == 0) return false;
  uint32_t pick = 0xFFFFFFFFUL;
  if (!settings.shuffle) {
    uint32_t p;
    if (seqNext(p)) pick = p;
  } else {
    for (int step = 0; step < 600 && pick == 0xFFFFFFFFUL; step++) {
      if ((step & 31) == 31) yield();
      if (shufK >= shufN) {  // every slot visited: a new round with a new order
        shufSetup(shufN, esp_random() | 1, 0);
        shufSave();
      }
      const uint32_t s = permute(shufK++);
      if (s * 32UL != curPos && slotIsPhoto(s)) pick = s * 32UL;
    }
  }
  if (pick == 0xFFFFFFFFUL) {
    shufSave();
    return false;
  }
  if (curPos != 0xFFFFFFFFUL) {
    hist[histTop] = curPos;
    histTop = (histTop + 1) % HIST;
    if (histCount < HIST) histCount++;
  }
  curPos = pick;
  seqLast = pick;
  r.pos = pick;
  if (++sinceSave >= 3) {
    sinceSave = 0;
    shufSave();
  }
  return true;
}

// ---------------------------------------------------------------- "N years ago today"
// The date is read from the file name: the first run of 8 digits that is a date, YYYYMMDD (20091010.jpg, IMG_20091010_1.jpg).
// A photo of the same day in an earlier year is the best; else one within a week of today's date; else within 4 weeks.
// One is picked at random from the best group. The folder is read once a day (10-20 s), the result is kept in flash,
// so a restart on the same day does not read it again.
static bool parseNameDate(const char *n, int &y, int &m, int &d) {
  for (const char *p = n; *p; p++) {
    if (!isdigit((unsigned char)*p) || (p > n && isdigit((unsigned char)p[-1]))) continue;  // only where a run of digits starts
    int k = 0;
    while (k < 8 && isdigit((unsigned char)p[k])) k++;
    if (k < 8) continue;
    y = (p[0] - '0') * 1000 + (p[1] - '0') * 100 + (p[2] - '0') * 10 + (p[3] - '0');
    m = (p[4] - '0') * 10 + (p[5] - '0');
    d = (p[6] - '0') * 10 + (p[7] - '0');
    if (y >= 1970 && y <= 2100 && m >= 1 && m <= 12 && d >= 1 && d <= 31) return true;
  }
  return false;
}

static int dayOfYear(int m, int d) {
  static const int16_t cum[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
  return cum[m - 1] + d;
}

static int memKey = 0;
static bool memScanning = false, memDone = false, memUsed = false, memHave = false;
static uint32_t memScanPos = 0;
static uint32_t candPos[3];
static uint16_t candN[3];
static int16_t candYears[3], candDelta[3];
static uint32_t pickPos;
static MemInfo pickInfo;

static char lname[80];
static bool haveLfn = false;
static void lfnReset() { haveLfn = false; lname[0] = 0; }

// (memChoose, memLoad, memSave stay as they are)

static int keyOf(const struct tm &t) {
  return (t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday;
}

bool memLoad(const char* key);
void memChoose();
void memSave(const char* key);

// false = the clock is not set yet (or memory is off)
static bool memDayInit(struct tm &t) {
  if (!ready || !settings.memory) return false;
  const time_t now = time(nullptr);
  if (now < 1700000000) return false;
  localtime_r(&now, &t);
  const int key = keyOf(t);
  if (key != memKey) {
    memKey = key;
    memUsed = false;
    memDone = false;
    memScanning = false;
    memHave = false;
    memset(candN, 0, sizeof(candN));
    char keyStr[16];
   snprintf(keyStr, sizeof(keyStr), "%d", key);
  if (memLoad(keyStr)) {
      memDone = true;
      Serial.printf("Memory: today's pick from flash (%s)\n", memHave ? "photo" : "none");
    } else {
      memScanPos = 0;
      lfnReset();
      memScanning = mroot.isOpen() && mroot.seekSet(0);
    }
  }
  return true;
}

static void memFinish(int key) {
  memScanning = false;
  memDone = true;
  memChoose();
  char keyStr[16];
  snprintf(keyStr, sizeof(keyStr), "%d", key);
  memSave(keyStr);
  Serial.printf("Memory: scan done, today %u, week %u, 4 weeks %u -> %s\n", candN[0], candN[1], candN[2], memHave ? "photo found" : "none");
}

// Reads raw 32-byte directory entries (long names are rebuilt from the LFN entries): no open/close per file.
static void memScanChunk(const struct tm &t, int bytes) {
  static uint8_t buf[512];
  const int key = keyOf(t), cy = t.tm_year + 1900, today = dayOfYear(t.tm_mon + 1, t.tm_mday);
  if (bytes > (int)sizeof(buf)) bytes = sizeof(buf);
  const int n = mroot.read(buf, bytes);
  if (n < 32) { memFinish(key); return; }
  static const uint8_t off[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
  for (int o = 0; o + 32 <= n; o += 32) {
    const uint8_t *e = buf + o;
    const uint32_t at = memScanPos + o;
    if (e[0] == 0x00) { memFinish(key); return; }
    if (e[0] == 0xE5) { lfnReset(); continue; }
    const uint8_t attr = e[11];
    if (attr == 0x0F) {
      const int ord = e[0] & 0x1F;
      if (ord < 1 || ord > 6) { lfnReset(); continue; }
      if (e[0] & 0x40) { memset(lname, 0, sizeof(lname)); haveLfn = true; }
      if (!haveLfn) continue;
      for (int i = 0; i < 13; i++) {
        const uint16_t ch = e[off[i]] | (e[off[i] + 1] << 8);
        if (ch == 0 || ch == 0xFFFF) break;
        lname[(ord - 1) * 13 + i] = ch < 128 ? (char)ch : '?';
      }
      continue;
    }
    if (attr & 0x18) { lfnReset(); continue; }  // volume label / folder
    char name[80];
    if (haveLfn && lname[0]) {
      strncpy(name, lname, sizeof(name) - 1);
      name[sizeof(name) - 1] = 0;
    } else {
      int k = 0;
      for (int i = 0; i < 8 && e[i] != ' '; i++) name[k++] = e[i];
      if (e[8] != ' ') {
        name[k++] = '.';
        for (int i = 8; i < 11 && e[i] != ' '; i++) name[k++] = e[i];
      }
      name[k] = 0;
    }
    lfnReset();
    if (!isPhotoName(name)) continue;
    int y, m, d;
    if (!parseNameDate(name, y, m, d)) continue;
    const int years = cy - y;
    if (years < 1) continue;
    int diff = dayOfYear(m, d) - today;
    int ad = abs(diff);
    if (ad > 182) { diff += diff > 0 ? -365 : 365; ad = abs(diff); }
    if (ad > 28) continue;
    const int tier = ad == 0 ? 0 : (ad <= 7 ? 1 : 2);
    if (esp_random() % ++candN[tier] == 0) {
      candPos[tier] = at;
      candYears[tier] = years;
      candDelta[tier] = diff;
    }
  }
  memScanPos += n;
}

void photosMemoryStep() {
  struct tm t;
  if (!memDayInit(t) || !memScanning) return;
  memScanChunk(t, 2048);
}

// Boot: scan at full speed for up to ms milliseconds (the logo stays on the screen).
void photosMemoryRun(uint32_t ms) {
  struct tm t;
  if (!memDayInit(t)) return;
  const uint32_t t0 = millis();
  while (memScanning && millis() - t0 < ms) {
    memScanChunk(t, 2048);
    yield();
  }
}

bool photosMemoryReady() {
  return settings.memory && ready && memDone && memHave && !memUsed;
}

bool photosMemoryTake(PhotoRef &r, MemInfo &mi) {
  if (!photosMemoryReady()) return false;
  memUsed = true;
  r.pos = pickPos;
  mi = pickInfo;
  return true;
}

void photosMemoryRearm() {
  memUsed = false;
}

void photosJumpTo(const PhotoRef &r) {
  if (curPos != 0xFFFFFFFFUL) {
    hist[histTop] = curPos;
    histTop = (histTop + 1) % HIST;
    if (histCount < HIST) histCount++;
  }
  curPos = r.pos;
  seqLast = r.pos;
}


bool photosPrev(PhotoRef &r) {
  if (!ready || histCount == 0) return false;
  histTop = (histTop - 1 + HIST) % HIST;
  histCount--;
  curPos = hist[histTop];
  seqLast = curPos;
  r.pos = curPos;
  return true;
}

bool photosOpen(const PhotoRef &r, SdBaseFile &f) {
  if (!ready) return false;
  if (f.isOpen()) f.close();
  if (!root.seekSet(r.pos) || !f.openNext(&root, O_RDONLY)) return false;
  lastName[0] = 0;
  f.getName(lastName, sizeof(lastName));
  if (f.isSubDir() || !isPhotoName(lastName)) {
    f.close();
    return false;
  }
  return true;
}

#include <Preferences.h>

static Preferences memPrefs;

bool memLoad(const char* key) {
  memPrefs.begin("photos_mem", true); // Read-only
  bool val = memPrefs.getBool(key, false);
  memPrefs.end();
  return val;
}

void memChoose() {
  // Reset or select memory state if needed
}

void memSave(const char* key) {
  memPrefs.begin("photos_mem", false); // Read-write
  memPrefs.putBool(key, true);
  memPrefs.end();
}