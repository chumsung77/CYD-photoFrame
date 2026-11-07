#pragma once
#include <SdFat.h>

struct PhotoRef {
  uint32_t pos;  
};

struct PhotoListItem {
  uint32_t slot;
  uint32_t size;
  char name[64];
};

bool photosBegin();                       
bool photosReady();
bool photosOpenRootFile(const char *name, SdBaseFile &f, uint32_t budgetMs = 2500);   // a file of the root folder, by name
bool photosOpenQuoteFile(const char *name, SdBaseFile &f);   // quotes.txt / quotes.fnt: in the folder "quotes" (or at the root)
bool photosCardInfo(uint64_t &bytes, int &fatBits);
bool photosCardUsage(uint64_t &usedB, uint64_t &freeB);
bool photosCardUsageKnown();
bool photosNext(PhotoRef &r);             
bool photosPrev(PhotoRef &r);             
bool photosOpen(const PhotoRef &r, SdBaseFile &f);
bool photosOpenCurrent(SdBaseFile &f);
bool photosListPage(uint32_t startSlot, PhotoListItem *items, size_t capacity, size_t &count, uint32_t &nextSlot);
bool photosDeleteAt(uint32_t slot, const char *expectedName);
bool photosDateTaken(SdBaseFile &file, const char *filename, int &year, int &month, int &day,
                     double &latitude, double &longitude, bool &hasLocation);
uint32_t photosFolderBytes();
const char *photosLastName();             
bool showLogoFile();                      // logo.jpg 첫 화면 표시 함수 선언
int photosCount();                        // number of photos in the root folder; -1 while still counting
int photosCountPercent();                 // progress of the count, 0..100
void photosCountStep();                   // call often: counts a few entries at a time
struct MemInfo {
  int years;   // how many years ago
  int delta;   // days from today's date: 0 = today, otherwise the photo was taken that many days before / after (-n / +n)
};
void photosMemoryStep();                  // call often: looks through the folder for "this day in earlier years" photos
void photosMemoryRun(uint32_t ms);        // boot scan; ms == 0 waits for the full folder scan
bool photosMemoryNeedsScan();
int photosMemoryProgress();               // directory scan progress, 0..100
bool photosMemoryReady();                 // a memory photo is waiting to be shown
bool photosMemoryTake(PhotoRef &r, MemInfo &mi);
void photosMemoryRearm();                 // allow it to be shown again (after the night)
void photosJumpTo(const PhotoRef &r);     // make r the current photo (the one before stays in the history)
int photosShufflePercent();               // how much of the current shuffle round has been shown, 0..100
