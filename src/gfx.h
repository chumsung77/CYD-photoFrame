#pragma once
#include "app.h"
#include "photos.h"
// gfx.h 파일에 추가
#include "photo_fit.h"
extern PhotoFit fit;

void gfxBegin();
void gfxApplyRotation();
void gfxApplyColor();
void gfxSplash();

void gfxBrightnessNow(uint8_t percent);
void gfxBrightnessTick(uint8_t target);
uint8_t gfxBrightness();

bool gfxShowPhoto(const PhotoRef &r, int transition);
void gfxMessage(const char *title, const char *l1 = nullptr, const char *l2 = nullptr, uint16_t color = TFT_WHITE);
void gfxMemoryProgress(int percent, uint32_t elapsedSec, bool reset);
void gfxToast(const char *text);
void gfxPauseIcon();
void gfxClockOverlay();
void gfxNightClock();
void gfxShowIPOverlay(const String &ipText); // 부팅 후 IP 표시 기능