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
static SdBaseFile exifRoot;  // opening individual photos must not move the raw scan cursor
static bool ready = false;
static bool sdMounted = false;   // the card is mounted (ready is false for a card without photos, uploads still work)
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

static bool sawTxt = false, sawFnt = false, sawDir = false, sawQDir = false;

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
    else if (e.isSubDir() && name[0] == 'q' && strcasecmp(name, "quote") == 0) { sawQDir = true; rootRemember("quote", e.dirIndex()); }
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
    if (!sawQDir) rootRemember("quote", -1);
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
  sdMounted = false;
  cardBytes = 0;
  cardFree = -2;
  root.close();
  if (!sd.begin(SdSpiConfig(SD_CS, SHARED_SPI, SD_SCK_MHZ(20), &sdSpi)) && !sd.begin(SdSpiConfig(SD_CS, SHARED_SPI, SD_SCK_MHZ(10), &sdSpi))) {
    Serial.println("SD: mount failed");
    return false;
  }
  sdMounted = true;
  root = sd.open("/"); 
  mroot.close();
  mroot = sd.open("/");
  exifRoot.close();
  exifRoot = sd.open("/");
  if (!root.isOpen()) return false;
  span = probeEnd();
  Serial.printf("SD: root folder entries end at %u bytes\n", (unsigned)span);
  ready = span >= 128;
  if (ready) shufLoad(span / 32);
  cntPos = 0;
  cntTotal = 0;
  sawTxt = sawFnt = sawDir = sawQDir = false;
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

// quotes.txt / quotes.fnt: /quotes is canonical; read the old /quote directory as a compatibility fallback.
// (there only at a remembered place, no slow search)
static SdBaseFile qdir;
static int qdirState = 0;   // 0 not tried, 1 open, 2 not there
static bool qdirLegacy = false;
bool photosOpenQuoteFile(const char *name, SdBaseFile &f) {
  if (!ready) return false;
  if (qdirState == 0) {
    qdirState = 2;
    qdirLegacy = false;
    if (photosOpenRootFile("quotes", qdir, 0) && qdir.isDir()) qdirState = 1;
    else {
      qdir.close();
      if (photosOpenRootFile("quote", qdir, 2500) && qdir.isDir()) { qdirState = 1; qdirLegacy = true; }
      else qdir.close();
    }
    Serial.printf("SD: quotes folder %s%s\n", qdirState == 1 ? "found" : "not found", qdirLegacy ? " (legacy /quote)" : "");
  }
  if (f.isOpen()) f.close();
  if (qdirState == 1 && f.open(&qdir, name, O_RDONLY)) {
    Serial.printf("SD: %s opened from the quotes folder\n", name);
    return true;
  }
  if (qdirState == 1 && qdirLegacy) {
    const char *legacy = strcasecmp(name, "quotes.fnt") == 0 ? "Quote.fnt" :
                         strcasecmp(name, "quotes.txt") == 0 ? "quote.txt" : nullptr;
    if (legacy && f.open(&qdir, legacy, O_RDONLY)) {
      Serial.printf("SD: legacy %s opened from /quote\n", legacy);
      return true;
    }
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
// EXIF capture dates take priority; YYYYMMDD in the filename is the fallback.
// Prefer the same calendar day, otherwise pick from previous years within two weeks.
static bool parseNameDate(const char *n, int &y, int &m, int &d) {
  for (const char *p = n; *p; p++) {
    if (!isdigit((unsigned char)*p) || (p > n && isdigit((unsigned char)p[-1]))) continue;  // only where a run of digits starts
    int k = 0;
    while (k < 8 && isdigit((unsigned char)p[k])) k++;
    if (k < 8) continue;
    y = (p[0] - '0') * 1000 + (p[1] - '0') * 100 + (p[2] - '0') * 10 + (p[3] - '0');
    m = (p[4] - '0') * 10 + (p[5] - '0');
    d = (p[6] - '0') * 10 + (p[7] - '0');
    if (y < 1970 || y > 2100 || m < 1 || m > 12) continue;
    static const uint8_t monthDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    const int maxDay = m == 2 && leap ? 29 : monthDays[m - 1];
    if (d >= 1 && d <= maxDay) return true;
  }
  return false;
}

static bool isLeapYear(int y) {
  return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

static int dayOfYear(int y, int m, int d) {
  static const int16_t cum[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
  if (m == 2 && d == 29 && !isLeapYear(y)) d = 28;
  return cum[m - 1] + d + (m > 2 && isLeapYear(y) ? 1 : 0);
}

static int memKey = 0;
static bool memScanning = false, memDone = false, memHave = false;
static uint32_t memScanPos = 0;
struct MemoryPhoto {
  uint32_t pos;
  int16_t years, delta;
};
static MemoryPhoto *memoryPhotos = nullptr;
static uint32_t memoryCount = 0, memoryNext = 0, memoryCapacity = 0;
static int memoryTargetDelta = 0, memoryTargetDistance = 1000;
static bool memoryListFailed = false;
static const char MEMORY_CACHE_NAME[] = "CYDMEM.BIN";

struct MemoryCacheHeader {
  char magic[4];
  uint16_t version;
  uint8_t window;
  uint8_t reserved;
  uint32_t day;
  uint32_t dirSpan;
  uint32_t count;
  int16_t delta;
  uint16_t reserved2;
  uint32_t crc;
};

static char lname[80];
static bool haveLfn = false;
static void lfnReset() { haveLfn = false; lname[0] = 0; }

static int keyOf(const struct tm &t) {
  return (t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday;
}

static int memScanId(const struct tm &t) {
  return keyOf(t) * 3 + settings.memoryWindow;
}

static void memoryListClear() {
  free(memoryPhotos);
  memoryPhotos = nullptr;
  memoryCount = memoryNext = memoryCapacity = 0;
  memoryTargetDelta = 0;
  memoryTargetDistance = 1000;
  memoryListFailed = false;
}

static void memoryListAppend(uint32_t pos, int years, int delta) {
  if (memoryListFailed) return;
  if (memoryCount == memoryCapacity) {
    const uint32_t nextCapacity = memoryCapacity ? memoryCapacity * 2 : 16;
    MemoryPhoto *next = (MemoryPhoto *)realloc(memoryPhotos, (size_t)nextCapacity * sizeof(MemoryPhoto));
    if (!next) {
      memoryListClear();
      memoryListFailed = true;
      return;
    }
    memoryPhotos = next;
    memoryCapacity = nextCapacity;
  }
  memoryPhotos[memoryCount++] = {pos, (int16_t)years, (int16_t)delta};
}

static uint32_t memoryCrcUpdate(uint32_t crc, const uint8_t *data, size_t size) {
  for (size_t i = 0; i < size; i++) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; bit++) crc = (crc >> 1) ^ (0xEDB88320UL & (0UL - (crc & 1)));
  }
  return crc;
}

static bool memoryCacheLoad(const struct tm &t) {
  SdBaseFile file;
  if (!file.open(&root, MEMORY_CACHE_NAME, O_RDONLY)) return false;
  MemoryCacheHeader header;
  if (file.read(&header, sizeof(header)) != sizeof(header) || memcmp(header.magic, "CYDM", 4) || header.version != 1 ||
      header.window != settings.memoryWindow || header.day != (uint32_t)keyOf(t) || header.dirSpan != span || header.count > span / 32 ||
      file.fileSize() != sizeof(header) + (uint64_t)header.count * sizeof(MemoryPhoto) ||
      (uint64_t)header.count * sizeof(MemoryPhoto) > ESP.getFreeHeap() * 3ULL / 4) {
    file.close();
    return false;
  }
  MemoryPhoto *photos = header.count ? (MemoryPhoto *)malloc((size_t)header.count * sizeof(MemoryPhoto)) : nullptr;
  if (header.count && (!photos || file.read(photos, (size_t)header.count * sizeof(MemoryPhoto)) != (int)(header.count * sizeof(MemoryPhoto)))) {
    free(photos);
    file.close();
    return false;
  }
  file.close();
  const uint32_t crc = ~memoryCrcUpdate(0xFFFFFFFFUL, (const uint8_t *)photos, (size_t)header.count * sizeof(MemoryPhoto));
  if (crc != header.crc) { free(photos); return false; }
  for (uint32_t i = 0; i < header.count; i++) {
    if (photos[i].pos >= span || photos[i].years < 1 || abs(photos[i].delta) > settings.memoryWindow * 7) {
      free(photos);
      return false;
    }
  }
  memoryListClear();
  memoryPhotos = photos;
  memoryCount = memoryCapacity = header.count;
  memoryTargetDelta = header.delta;
  memoryTargetDistance = abs(header.delta);
  memHave = memoryCount > 0;
  return true;
}

static bool memoryCacheSave(const struct tm &t) {
  if (memoryListFailed) return false;
  SdBaseFile file;
  if (!file.open(&root, MEMORY_CACHE_NAME, O_RDWR | O_CREAT | O_TRUNC)) return false;
  const uint32_t currentSpan = probeEnd();
  if (!currentSpan) { file.close(); return false; }
  span = currentSpan;
  MemoryCacheHeader header = {};
  memcpy(header.magic, "CYDM", 4);
  header.version = 1;
  header.window = settings.memoryWindow;
  header.day = keyOf(t);
  header.dirSpan = span;
  header.count = memoryCount;
  header.delta = memoryTargetDelta;
  header.crc = ~memoryCrcUpdate(0xFFFFFFFFUL, (const uint8_t *)memoryPhotos, (size_t)memoryCount * sizeof(MemoryPhoto));
  bool ok = file.write(&header, sizeof(header)) == sizeof(header);
  if (ok && memoryCount) ok = file.write(memoryPhotos, (size_t)memoryCount * sizeof(MemoryPhoto)) == (int)(memoryCount * sizeof(MemoryPhoto));
  ok = file.sync() && ok;
  file.close();
  return ok;
}

void memChoose();

// false = the clock is not set yet (or memory is off)
static bool memDayInit(struct tm &t) {
  if (!ready || !settings.memory) return false;
  const time_t now = time(nullptr);
  if (now < 1700000000) return false;
  localtime_r(&now, &t);
  const int key = memScanId(t);
  if (key != memKey) {
    memKey = key;
    memDone = false;
    memScanning = false;
    memHave = false;
    memoryListClear();
    if (memoryCacheLoad(t)) {
      memDone = true;
      memScanning = false;
      Serial.printf("Memory: loaded %lu photos from SD cache\n", (unsigned long)memoryCount);
    } else {
      memScanPos = 0;
      lfnReset();
      memScanning = mroot.isOpen() && mroot.seekSet(0);
    }
  }
  return true;
}

static void memFinish(const struct tm &t) {
  memScanning = false;
  memDone = true;
  memChoose();
  const bool cached = memoryCacheSave(t);
  if (!cached) Serial.println("Memory: SD cache write failed");
  Serial.printf("Memory: scan done, %lu photos for delta %d days -> %s\n", (unsigned long)memoryCount, memoryTargetDelta, memHave ? "photo found" : "none");
}

void memChoose() {
  memHave = memoryCount > 0 && !memoryListFailed;
}

// Reads raw 32-byte directory entries (long names are rebuilt from the LFN entries): no open/close per file.
static bool memReadAt(SdBaseFile &file, uint32_t pos, void *data, size_t size) {
  return file.seekSet(pos) && file.read(data, size) == (int)size;
}

static uint16_t exifU16(const uint8_t *p, bool little) {
  return little ? (uint16_t)p[0] | ((uint16_t)p[1] << 8) : ((uint16_t)p[0] << 8) | p[1];
}

static uint32_t exifU32(const uint8_t *p, bool little) {
  if (little) return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static bool tiffRead(SdBaseFile &file, uint32_t base, uint32_t length, uint32_t offset, void *data, size_t size) {
  return offset <= length && size <= length - offset && memReadAt(file, base + offset, data, size);
}

static bool tiffFindTag(SdBaseFile &file, uint32_t base, uint32_t length, uint32_t ifd, bool little, uint16_t wanted, uint8_t out[12]) {
  uint8_t countBytes[2];
  if (!tiffRead(file, base, length, ifd, countBytes, sizeof(countBytes))) return false;
  const uint16_t count = exifU16(countBytes, little);
  if (ifd > length || length - ifd < 2 || count > 512 || count > (length - ifd - 2) / 12) return false;
  for (uint16_t i = 0; i < count; i++) {
    uint8_t entry[12];
    if (!tiffRead(file, base, length, ifd + 2 + (uint32_t)i * 12, entry, sizeof(entry))) return false;
    if (exifU16(entry, little) == wanted) {
      memcpy(out, entry, sizeof(entry));
      return true;
    }
  }
  return false;
}

static bool tiffDateTag(SdBaseFile &file, uint32_t base, uint32_t length, uint32_t ifd, bool little,
                        uint16_t tag, int &year, int &month, int &day) {
  uint8_t entry[12], raw[10];
  if (!tiffFindTag(file, base, length, ifd, little, tag, entry) || exifU16(entry + 2, little) != 2 || exifU32(entry + 4, little) < 10) return false;
  const uint32_t offset = exifU32(entry + 8, little);
  if (!tiffRead(file, base, length, offset, raw, sizeof(raw)) || raw[4] != ':' || raw[7] != ':') return false;
  char compact[9] = { (char)raw[0], (char)raw[1], (char)raw[2], (char)raw[3],
                      (char)raw[5], (char)raw[6], (char)raw[8], (char)raw[9], 0 };
  return parseNameDate(compact, year, month, day);
}

static bool exifTiffDate(SdBaseFile &file, uint32_t base, uint32_t length, int &year, int &month, int &day) {
  uint8_t header[8];
  if (!tiffRead(file, base, length, 0, header, sizeof(header))) return false;
  const bool little = header[0] == 'I' && header[1] == 'I';
  if ((!little && !(header[0] == 'M' && header[1] == 'M')) || exifU16(header + 2, little) != 42) return false;
  const uint32_t ifd0 = exifU32(header + 4, little);
  uint8_t entry[12];
  if (tiffFindTag(file, base, length, ifd0, little, 0x8769, entry) &&
      exifU16(entry + 2, little) == 4 && exifU32(entry + 4, little) == 1) {
    const uint32_t exifIfd = exifU32(entry + 8, little);
    if (tiffDateTag(file, base, length, exifIfd, little, 0x9003, year, month, day) ||
        tiffDateTag(file, base, length, exifIfd, little, 0x9004, year, month, day)) return true;
  }
  return tiffDateTag(file, base, length, ifd0, little, 0x0132, year, month, day);
}

static bool tiffAsciiRef(SdBaseFile &file, uint32_t base, uint32_t length, uint32_t ifd, bool little,
                         uint16_t tag, char &value) {
  uint8_t entry[12], raw;
  if (!tiffFindTag(file, base, length, ifd, little, tag, entry) || exifU16(entry + 2, little) != 2 || exifU32(entry + 4, little) < 1)
    return false;
  if (exifU32(entry + 4, little) <= 4) raw = entry[8];
  else if (!tiffRead(file, base, length, exifU32(entry + 8, little), &raw, 1)) return false;
  value = (char)toupper((unsigned char)raw);
  return true;
}

static bool tiffGpsCoord(SdBaseFile &file, uint32_t base, uint32_t length, uint32_t ifd, bool little,
                         uint16_t tag, double &degrees) {
  uint8_t entry[12], raw[24];
  if (!tiffFindTag(file, base, length, ifd, little, tag, entry) || exifU16(entry + 2, little) != 5 || exifU32(entry + 4, little) != 3 ||
      !tiffRead(file, base, length, exifU32(entry + 8, little), raw, sizeof(raw))) return false;
  double part[3];
  for (int i = 0; i < 3; i++) {
    const uint32_t numerator = exifU32(raw + i * 8, little);
    const uint32_t denominator = exifU32(raw + i * 8 + 4, little);
    if (!denominator) return false;
    part[i] = (double)numerator / denominator;
  }
  degrees = part[0] + part[1] / 60.0 + part[2] / 3600.0;
  return true;
}

static bool exifTiffGps(SdBaseFile &file, uint32_t base, uint32_t length, double &latitude, double &longitude) {
  uint8_t header[8], entry[12];
  if (!tiffRead(file, base, length, 0, header, sizeof(header))) return false;
  const bool little = header[0] == 'I' && header[1] == 'I';
  if ((!little && !(header[0] == 'M' && header[1] == 'M')) || exifU16(header + 2, little) != 42) return false;
  const uint32_t ifd0 = exifU32(header + 4, little);
  if (!tiffFindTag(file, base, length, ifd0, little, 0x8825, entry) || exifU16(entry + 2, little) != 4 || exifU32(entry + 4, little) != 1)
    return false;
  const uint32_t gpsIfd = exifU32(entry + 8, little);
  char latRef, lonRef;
  if (!tiffAsciiRef(file, base, length, gpsIfd, little, 1, latRef) || !tiffAsciiRef(file, base, length, gpsIfd, little, 3, lonRef) ||
      !tiffGpsCoord(file, base, length, gpsIfd, little, 2, latitude) ||
      !tiffGpsCoord(file, base, length, gpsIfd, little, 4, longitude)) return false;
  if (latRef == 'S') latitude = -latitude;
  else if (latRef != 'N') return false;
  if (lonRef == 'W') longitude = -longitude;
  else if (lonRef != 'E') return false;
  return latitude >= -90 && latitude <= 90 && longitude >= -180 && longitude <= 180;
}

static bool jpegExifData(SdBaseFile &file, int &year, int &month, int &day,
                         double *latitude, double *longitude, bool *hasLocation) {
  if (hasLocation) *hasLocation = false;
  bool hasDate = false;
  uint8_t soi[2];
  const uint32_t size = file.fileSize();
  if (size < 4 || !memReadAt(file, 0, soi, sizeof(soi)) || soi[0] != 0xFF || soi[1] != 0xD8) return false;
  uint32_t pos = 2;
  while (pos + 4 <= size) {
    uint8_t marker[2], lenBytes[2];
    if (!memReadAt(file, pos, marker, sizeof(marker)) || marker[0] != 0xFF) return false;
    while (marker[1] == 0xFF) {
      pos++;
      if (pos + 2 >= size || !memReadAt(file, pos + 1, marker + 1, 1)) return false;
    }
    if (marker[1] == 0xDA || marker[1] == 0xD9) break;
    if (marker[1] == 0x01 || (marker[1] >= 0xD0 && marker[1] <= 0xD8)) { pos += 2; continue; }
    if (!memReadAt(file, pos + 2, lenBytes, sizeof(lenBytes))) return false;
    const uint16_t segmentLength = exifU16(lenBytes, false);
    const uint32_t next = pos + 2 + segmentLength;
    if (segmentLength < 2 || next > size) return false;
    if (marker[1] == 0xE1 && segmentLength >= 16) {
      uint8_t signature[6];
      if (memReadAt(file, pos + 4, signature, sizeof(signature)) && !memcmp(signature, "Exif\0\0", sizeof(signature))) {
        const uint32_t tiffBase = pos + 10;
        const uint32_t tiffLength = next - tiffBase;
        if (!hasDate) hasDate = exifTiffDate(file, tiffBase, tiffLength, year, month, day);
        if (latitude && longitude && hasLocation && !*hasLocation)
          *hasLocation = exifTiffGps(file, tiffBase, tiffLength, *latitude, *longitude);
      }
    }
    pos = next;
  }
  return hasDate;
}

static bool jpegExifDate(SdBaseFile &file, int &year, int &month, int &day) {
  return jpegExifData(file, year, month, day, nullptr, nullptr, nullptr);
}

bool photosDateTaken(SdBaseFile &file, const char *filename, int &year, int &month, int &day,
                     double &latitude, double &longitude, bool &hasLocation) {
  hasLocation = false;
  latitude = longitude = 0;
  const bool hasExifDate = jpegExifData(file, year, month, day, &latitude, &longitude, &hasLocation);
  return hasExifDate || parseNameDate(filename, year, month, day);
}

static bool memoryPhotoDate(uint32_t pos, const char *name, int &year, int &month, int &day) {
  if (exifRoot.isOpen() && pos / 32 <= UINT16_MAX) {
    SdBaseFile file;
    if (file.open(&exifRoot, (uint16_t)(pos / 32), O_RDONLY)) {
      const bool found = jpegExifDate(file, year, month, day);
      file.close();
      if (found) return true;
    }
  }
  return parseNameDate(name, year, month, day);
}

static void memScanChunk(const struct tm &t, int bytes) {
  static uint8_t buf[2048];
  const int key = memScanId(t), cy = t.tm_year + 1900, today = dayOfYear(cy, t.tm_mon + 1, t.tm_mday);
  if (bytes > (int)sizeof(buf)) bytes = sizeof(buf);
  const int n = mroot.read(buf, bytes);
  if (n < 32) { memFinish(t); return; }
  static const uint8_t off[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
  for (int o = 0; o + 32 <= n; o += 32) {
    const uint8_t *e = buf + o;
    const uint32_t at = memScanPos + o;
    if (e[0] == 0x00) { memFinish(t); return; }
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
    if (!memoryPhotoDate(at, name, y, m, d)) continue;
    const int years = cy - y;
    if (years < 1) continue;
    int diff = dayOfYear(cy, m, d) - today;
    int ad = abs(diff);
    const int yearDays = isLeapYear(cy) ? 366 : 365;
    if (ad > yearDays / 2) { diff += diff > 0 ? -yearDays : yearDays; ad = abs(diff); }
    const int windowDays = settings.memoryWindow * 7;
    if (ad > windowDays) continue;
    if (ad < memoryTargetDistance || (ad == memoryTargetDistance && diff < memoryTargetDelta)) {
      memoryTargetDistance = ad;
      memoryTargetDelta = diff;
      memoryCount = 0;
      memoryNext = 0;
    }
    if (diff == memoryTargetDelta) memoryListAppend(at, years, diff);
  }
  memScanPos += n;
}

void photosMemoryStep() {
  struct tm t;
  if (!memDayInit(t) || !memScanning) return;
  memScanChunk(t, 2048);
}

bool photosMemoryNeedsScan() {
  struct tm t;
  return memDayInit(t) && memScanning;
}

int photosMemoryProgress() {
  struct tm t;
  if (!memDayInit(t) || memDone || !memScanning) return 100;
  return span ? (int)((uint64_t)memScanPos * 100 / span) : 0;
}

// Boot: scan at full speed; ms == 0 waits for the full folder scan.
void photosMemoryRun(uint32_t ms) {
  struct tm t;
  if (!memDayInit(t)) return;
  const uint32_t t0 = millis();
  uint32_t lastDraw = t0;
  while (memScanning && (ms == 0 || millis() - t0 < ms)) {
    memScanChunk(t, 2048);
    const uint32_t now = millis();
    if (now - lastDraw >= 250) {
      gfxMemoryProgress(photosMemoryProgress(), (now - t0) / 1000, false);
      lastDraw = now;
    }
    yield();
  }
  gfxMemoryProgress(100, (millis() - t0) / 1000, false);
}

bool photosMemoryReady() {
  return settings.memory && ready && memDone && memHave && memoryNext < memoryCount;
}

bool photosMemoryTake(PhotoRef &r, MemInfo &mi) {
  if (!photosMemoryReady()) return false;
  const MemoryPhoto &photo = memoryPhotos[memoryNext++];
  r.pos = photo.pos;
  mi.years = photo.years;
  mi.delta = photo.delta;
  return true;
}

void photosMemoryRearm() {
  memoryNext = 0;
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

static uint8_t fatLfnChecksum(const uint8_t *entry) {
  uint8_t sum = 0;
  for (int i = 0; i < 11; i++) sum = ((sum & 1) ? 0x80 : 0) + (sum >> 1) + entry[i];
  return sum;
}

static bool longNameAt(uint32_t pos, char *name, size_t cap) {
  static const uint8_t offsets[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
  uint8_t shortEntry[32];
  if (!name || cap < 2 || pos < 32 || !mroot.seekSet(pos) || mroot.read(shortEntry, sizeof(shortEntry)) != sizeof(shortEntry)) return false;
  const uint8_t checksum = fatLfnChecksum(shortEntry);
  char decoded[261] = {};
  uint8_t count = 0;
  bool foundLast = false;
  for (uint8_t order = 1; order <= 20; order++) {
    const uint32_t back = (uint32_t)order * 32;
    if (pos < back) break;
    uint8_t entry[32];
    if (!mroot.seekSet(pos - back) || mroot.read(entry, sizeof(entry)) != sizeof(entry) || entry[11] != 0x0F ||
        (entry[0] & 0x1F) != order || entry[13] != checksum) return false;
    count = order;
    if (entry[0] & 0x40) { foundLast = true; break; }
  }
  if (!foundLast) return false;

  bool ended = false;
  for (uint8_t order = 1; order <= count && !ended; order++) {
    uint8_t entry[32];
    const uint32_t back = (uint32_t)order * 32;
    if (!mroot.seekSet(pos - back) || mroot.read(entry, sizeof(entry)) != sizeof(entry)) return false;
    for (int i = 0; i < 13; i++) {
      const uint16_t code = entry[offsets[i]] | ((uint16_t)entry[offsets[i] + 1] << 8);
      const size_t at = (size_t)(order - 1) * 13 + i;
      if (code == 0 || code == 0xFFFF) { decoded[at] = 0; ended = true; break; }
      decoded[at] = code < 0x80 ? (char)code : '?';
    }
  }
  decoded[sizeof(decoded) - 1] = 0;
  if (!decoded[0]) return false;
  strncpy(name, decoded, cap - 1);
  name[cap - 1] = 0;
  return true;
}

bool photosOpenCurrent(SdBaseFile &f) {
  if (!ready || curPos == 0xFFFFFFFFUL || curPos / 32 > UINT16_MAX) return false;
  if (f.isOpen()) f.close();
  return f.open(&root, (uint16_t)(curPos / 32), O_RDONLY) && !f.isSubDir() && isPhotoName(lastName);
}

bool photosListPage(uint32_t startSlot, PhotoListItem *items, size_t capacity, size_t &count, uint32_t &nextSlot) {
  count = 0;
  nextSlot = startSlot;
  if (!ready || !items || !capacity || !root.seekSet(startSlot * 32UL)) return false;
  SdBaseFile entry;
  uint32_t examined = 0;
  while (count < capacity && examined < 8192 && entry.openNext(&root, O_RDONLY)) {
    const uint32_t slot = entry.dirIndex();
    nextSlot = root.curPosition() / 32;
    examined++;
    char name[64] = "";
    entry.getName(name, sizeof(name));
    if (!entry.isSubDir() && isPhotoName(name)) {
      items[count].slot = slot;
      items[count].size = entry.fileSize();
      strncpy(items[count].name, name, sizeof(items[count].name) - 1);
      items[count].name[sizeof(items[count].name) - 1] = 0;
      count++;
    }
    entry.close();
    if ((examined & 255) == 0) yield();
  }
  return true;
}

bool photosDeleteAt(uint32_t slot, const char *expectedName) {
  if (!ready || !expectedName || !isPhotoName(expectedName) || slot > UINT16_MAX) return false;
  SdBaseFile entry;
  if (!entry.open(&root, (uint16_t)slot, O_RDWR) || entry.isSubDir()) return false;
  char actual[64] = "";
  entry.getName(actual, sizeof(actual));
  const bool matches = strcasecmp(actual, expectedName) == 0 && isPhotoName(actual);
  const bool removed = matches && entry.remove();
  entry.close();
  if (!removed) return false;

  memoryListClear();
  memKey = 0;
  memDone = memScanning = memHave = false;
  sd.remove("/CYDMEM.BIN");
  rootRemember("CYDMEM.BIN", -1);
  return true;
}

bool photosOpen(const PhotoRef &r, SdBaseFile &f) {
  if (!ready) return false;
  if (f.isOpen()) f.close();
  if (!root.seekSet(r.pos) || !f.openNext(&root, O_RDONLY)) return false;
  lastName[0] = 0;
  f.getName(lastName, sizeof(lastName));
  char longName[sizeof(lastName)];
  if (longNameAt(r.pos, longName, sizeof(longName))) strcpy(lastName, longName);
  if (f.isSubDir() || !isPhotoName(lastName)) {
    f.close();
    return false;
  }
  return true;
}

// ---------------------------------------------------------------- uploads from the web page (net.cpp)
// The web page must NOT mount the card itself: this file owns the card (SdFat). All writes go through here.
// A photo is written straight to its final name (the root folder holds thousands of entries, a temp file plus a
// rename would read it twice). A quote file goes to a temp file in the small quote folder and replaces the old
// file only when it is complete, so a broken transfer never destroys a good file.
static SdBaseFile upF;
static char upFinal[96] = "";     // final path, relative to the root folder
static char upPartial[96] = "";   // what to delete when the transfer fails ("/..." from the root)
static bool upIsQuote = false;

static bool upEnsureMounted() {
  if (!sdMounted) photosBegin();   // (the card may have been put in after the start)
  return sdMounted;
}

void photosUploadAbort() {
  if (upF.isOpen()) upF.close();
  if (upPartial[0] && sdMounted) sd.remove(upPartial);
  upPartial[0] = 0;
  upFinal[0] = 0;
}

// dir == nullptr: a photo in the root folder. dir = "quote": a file of that folder (created when missing).
bool photosUploadBegin(const char *dir, const char *name, String &err) {
  photosUploadAbort();
  if (!upEnsureMounted()) {
    err = "SD card not found - check the card";
    return false;
  }
  upIsQuote = dir && dir[0];
  char rel[96];
  if (upIsQuote) {
    SdBaseFile d;
    if (!d.open(&root, dir, O_RDONLY) || !d.isDir()) {
      d.close();
      char p[48];
      snprintf(p, sizeof(p), "/%s", dir);
      if (!sd.mkdir(p) || !d.open(&root, dir, O_RDONLY)) {
        err = "Cannot create the folder on the SD card";
        return false;
      }
    }
    rootRemember(dir, (int32_t)d.dirIndex());   // so the quote code finds the new folder at once
    d.close();
    if (qdir.isOpen()) qdir.close();
    qdirState = 0;                              // the quote code looks again
    snprintf(upFinal, sizeof(upFinal), "%s/%s", dir, name);
    snprintf(rel, sizeof(rel), "%s/upload.tmp", dir);
  } else {
    snprintf(upFinal, sizeof(upFinal), "%s", name);
    snprintf(rel, sizeof(rel), "%s", name);
  }
  snprintf(upPartial, sizeof(upPartial), "/%s", rel);
  if (upIsQuote && sd.exists(upPartial)) sd.remove(upPartial);
  if (!upF.open(&root, rel, O_WRONLY | O_CREAT | O_TRUNC)) {
    upPartial[0] = 0;
    err = "Cannot create the file on the SD card";
    return false;
  }
  return true;
}

bool photosUploadWrite(const uint8_t *data, size_t len) {
  return upF.isOpen() && upF.write(data, len) == len;
}

bool photosUploadFinish(String &err) {
  if (!upF.isOpen()) {
    err = "No file open";
    return false;
  }
  bool ok = upF.sync();
  if (ok && upIsQuote) {
    char absFinal[100];
    snprintf(absFinal, sizeof(absFinal), "/%s", upFinal);
    if (sd.exists(absFinal)) sd.remove(absFinal);
    ok = upF.rename(&root, upFinal);
  }
  upF.close();
  if (!ok) {
    err = "Could not save the file on the SD card";
    photosUploadAbort();
    return false;
  }
  upPartial[0] = 0;   // finished: nothing to clean up
  upFinal[0] = 0;
  return true;
}

// size of a file given by its path from the root folder: -1 = not there, -2 = no card
static const char *legacyQuotePath(const char *rel) {
  if (strcmp(rel, "quotes/quotes.fnt") == 0) return "quote/Quote.fnt";
  if (strcmp(rel, "quotes/quotes.txt") == 0) return "quote/quote.txt";
  return nullptr;
}

static bool openRootCompat(const char *rel, SdBaseFile &file) {
  if (file.open(&root, rel, O_RDONLY) && !file.isDir()) return true;
  if (file.isOpen()) file.close();
  const char *legacy = legacyQuotePath(rel);
  return legacy && file.open(&root, legacy, O_RDONLY) && !file.isDir();
}

long photosFileSize(const char *rel) {
  if (!upEnsureMounted()) return -2;
  SdBaseFile f;
  if (!openRootCompat(rel, f)) return -1;
  const long n = (long)f.fileSize();
  f.close();
  return n;
}

// whole small text file: 0 ok, 1 not there, 2 bigger than maxBytes, 3 no card / read error
int photosReadText(const char *rel, String &out, size_t maxBytes) {
  out = "";
  if (!upEnsureMounted()) return 3;
  SdBaseFile f;
  if (!openRootCompat(rel, f)) return 1;
  if ((size_t)f.fileSize() > maxBytes) {
    f.close();
    return 2;
  }
  out.reserve((unsigned int)f.fileSize());
  uint8_t b[256];
  int n, rc = 0;
  while ((n = f.read(b, sizeof(b))) > 0) out.concat((const char *)b, (unsigned int)n);
  if (n < 0) rc = 3;
  f.close();
  return rc;
}
