// Fits a decoded JPEG onto the screen: shrinks or enlarges it.
#pragma once
#include <stdint.h>
#include <math.h>

#define PHOTO_FIT_CONTAIN 1  // whole picture, as large as fits (bars where it does not fill the screen)
#define PHOTO_FIT_COVER 2    // fills the screen, the overflow is cropped
#define PHOTO_FIT_HEIGHT 3   // landscape screen: the picture's height always becomes the screen height (240);
                             // sides are cropped if too wide, bars if too narrow (portrait screen: same as COVER)

#ifndef PHOTO_FIT
#define PHOTO_FIT PHOTO_FIT_HEIGHT
#endif
#ifndef SPLASH_FIT
#define SPLASH_FIT PHOTO_FIT_CONTAIN  // start-up picture
#endif

struct PhotoFit {
  int div = 1;                             // JPEG decoder scale: 1, 2, 4 or 8
  int dw = 0, dh = 0;                      // size of the decoded (scaled) picture
  float fx = 1, fy = 1;                    // screen pixels per decoded pixel
  float ox = 0, oy = 0;                    // screen position of the decoded picture's corner
  int vx0 = 0, vy0 = 0, vx1 = 0, vy1 = 0;  // visible part of the screen that the picture covers
  bool covers = true;                      // the picture covers the whole screen
  bool identity = false;                   // decoded pixels go to the screen unchanged
};

typedef void (*PhotoPushFn)(int x, int y, int w, int h, uint16_t *pixels);

static inline void photoFitFinish(PhotoFit &p, int w, int h, int W, int H, float sx, float sy, float outW, float outH, bool snap) {
  p.div = 1;
  while (p.div < 8 && w / (p.div * 2) >= outW && h / (p.div * 2) >= outH) p.div *= 2;
  p.dw = (w + p.div - 1) / p.div;
  p.dh = (h + p.div - 1) / p.div;
  p.fx = sx * p.div;
  p.fy = sy * p.div;
  p.ox = (W - outW) * 0.5f;
  p.oy = (H - outH) * 0.5f;
  if (snap) {
    p.ox = floorf(p.ox);
    p.oy = floorf(p.oy);
  }
  const int x0 = (int)ceilf(p.ox - 0.5f), x1 = (int)ceilf(p.ox + outW - 0.5f);
  const int y0 = (int)ceilf(p.oy - 0.5f), y1 = (int)ceilf(p.oy + outH - 0.5f);
  p.vx0 = x0 < 0 ? 0 : x0;
  p.vy0 = y0 < 0 ? 0 : y0;
  p.vx1 = x1 > W ? W : x1;
  p.vy1 = y1 > H ? H : y1;
  p.covers = p.vx0 == 0 && p.vy0 == 0 && p.vx1 == W && p.vy1 == H;
  p.identity = p.div == 1 && p.fx == 1.0f && p.fy == 1.0f && p.ox == floorf(p.ox) && p.oy == floorf(p.oy);
}

// Plan for an explicit scale s (screen pixels per photo pixel, both axes), photo centred.
static inline void photoFitPlanScale(PhotoFit &p, int w, int h, int W, int H, float s) {
  photoFitFinish(p, w, h, W, H, s, s, w * s, h * s, false);
}

static inline void photoFitPlan(PhotoFit &p, int w, int h, int W, int H, int mode) {
  // 가로가 470 이상인 큰 사진은 화면 가로폭(W, 320)에 맞추어 비율을 유지하며 축소
  if (w >= 470) {
    float s = (float)W / w; // 화면 가로폭에 맞춘 축소 배율
    photoFitFinish(p, w, h, W, H, s, s, w * s, h * s, false);
    return;
  }

  if (mode == PHOTO_FIT_HEIGHT) {
    if (H <= W) {
      photoFitPlanScale(p, w, h, W, H, (float)H / h);
      return;
    }
    mode = PHOTO_FIT_COVER;
  }
  const float sx = (float)W / w, sy = (float)H / h;
  const float s = mode == PHOTO_FIT_COVER ? fmaxf(sx, sy) : fminf(sx, sy);
  if (mode == PHOTO_FIT_CONTAIN) {  // whole pixels, so the picture sits exactly on the pixel grid
    float outW = fminf(roundf(w * s), (float)W), outH = fminf(roundf(h * s), (float)H);
    if (outW < 1) outW = 1;
    if (outH < 1) outH = 1;
    photoFitFinish(p, w, h, W, H, outW / w, outH / h, outW, outH, true);
  } else {
    photoFitFinish(p, w, h, W, H, s, s, w * s, h * s, false);
  }
}

#define PHOTO_FIT_MAXD 340  // widest / tallest area one block may cover (the screens are at most 320 pixels)
#define PHOTO_FIT_TAPS 4    // most source pixels averaged into one screen pixel

struct PhotoFitAxis {
  bool bil;
  int16_t a[PHOTO_FIT_MAXD];                    // first source pixel
  uint8_t n[PHOTO_FIT_MAXD];                    // bilinear: step to the 2nd pixel; shrinking: number of pixels
  uint8_t w[PHOTO_FIT_MAXD];                    // bilinear: weight of the 2nd pixel (0..255)
  uint8_t wq[PHOTO_FIT_MAXD][PHOTO_FIT_TAPS];   // shrinking: weight of each pixel = its share of the screen pixel
};

static inline void photoFitBuildAxis(PhotoFitAxis &ax, int d0, int d1, float off, float f, int b0, int bn, int dn) {
  const int lo = b0 > 0 ? b0 : 0;
  const int hi = (b0 + bn < dn ? b0 + bn : dn) - 1;
  ax.bil = f > 1.0f;
  for (int d = d0; d < d1; d++) {
    const int k = d - d0;
    if (ax.bil) {
      float x = (d + 0.5f - off) / f - 0.5f;
      int i0 = (int)floorf(x);
      float t = x - i0;
      int i1 = i0 + 1;
      int c0 = i0 < lo ? lo : (i0 > hi ? hi : i0);
      int c1 = i1 < lo ? lo : (i1 > hi ? hi : i1);
      int wt = (int)(t * 256.0f + 0.5f);
      ax.a[k] = (int16_t)c0;
      ax.n[k] = (uint8_t)(c1 - c0);
      ax.w[k] = (uint8_t)(wt > 255 ? 255 : wt);
    } else {
      // Shrinking: the screen pixel covers the source span u0..u1 (more than one source pixel when the
      // scale is not 1:1). Each source pixel is weighted by how much of that span it covers (area average);
      // counting every pixel equally makes a 0.75 scale look uneven and soft.
      const float u0 = (d - off) / f, u1 = (d + 1 - off) / f;
      int i0 = (int)floorf(u0 + 0.001f);
      int i1 = (int)ceilf(u1 - 0.001f) - 1;
      if (i1 < i0) i1 = i0;
      if (i1 > i0 + PHOTO_FIT_TAPS - 1) i1 = i0 + PHOTO_FIT_TAPS - 1;
      int first = -1, cnt = 0;
      float tot = 0;
      float ov[PHOTO_FIT_TAPS];
      for (int i = i0; i <= i1; i++) {
        float o = fminf(u1, (float)(i + 1)) - fmaxf(u0, (float)i);
        if (o < 0) o = 0;
        ov[i - i0] = (i < lo || i > hi) ? 0.0f : o;  // pixels outside this block are left out
        tot += ov[i - i0];
      }
      if (tot <= 0) {  // span entirely outside the block: take the nearest pixel
        const int c = i0 < lo ? lo : hi;
        ax.a[k] = (int16_t)c;
        ax.n[k] = 1;
        ax.wq[k][0] = 255;
        continue;
      }
      for (int i = i0; i <= i1; i++) {
        if (ov[i - i0] <= 0) continue;
        if (first < 0) first = i;
        ax.wq[k][i - first] = (uint8_t)(ov[i - i0] * 255.0f / tot + 0.5f);
        cnt = i - first + 1;
      }
      ax.a[k] = (int16_t)first;
      ax.n[k] = (uint8_t)cnt;
    }
  }
}

static PhotoFitAxis photoFitX, photoFitY;

static inline void photoFitDrawBlock(const PhotoFit &p, int bx, int by, int bw, int bh, const uint16_t *src, uint16_t *buf, int bufPixels, PhotoPushFn push) {
  int dx0 = (int)ceilf(p.ox + bx * p.fx - 0.5f), dx1 = (int)ceilf(p.ox + (bx + bw) * p.fx - 0.5f);
  int dy0 = (int)ceilf(p.oy + by * p.fy - 0.5f), dy1 = (int)ceilf(p.oy + (by + bh) * p.fy - 0.5f);
  if (dx0 < p.vx0) dx0 = p.vx0;
  if (dy0 < p.vy0) dy0 = p.vy0;
  if (dx1 > p.vx1) dx1 = p.vx1;
  if (dy1 > p.vy1) dy1 = p.vy1;
  if (dx1 <= dx0 || dy1 <= dy0) return;
  const int cols = dx1 - dx0, rows = dy1 - dy0;
  if (cols > PHOTO_FIT_MAXD || rows > PHOTO_FIT_MAXD) return;

  if (p.identity && cols == bw && rows == bh) {
    push(dx0, dy0, bw, bh, (uint16_t *)src);
    return;
  }

  photoFitBuildAxis(photoFitX, dx0, dx1, p.ox, p.fx, bx, bw, p.dw);
  photoFitBuildAxis(photoFitY, dy0, dy1, p.oy, p.fy, by, bh, p.dh);
  const PhotoFitAxis &X = photoFitX, &Y = photoFitY;

  int rowsPer = bufPixels / cols;
  if (rowsPer < 1) return;
  for (int r0 = 0; r0 < rows; r0 += rowsPer) {
    int r1 = r0 + rowsPer < rows ? r0 + rowsPer : rows;
    uint16_t *out = buf;
    for (int j = r0; j < r1; j++) {
      const int ny = Y.bil ? 2 : Y.n[j];
      for (int i = 0; i < cols; i++) {
        const int nx = X.bil ? 2 : X.n[i];
        uint32_t R = 0, G = 0, B = 0, T = 0;
        for (int ky = 0; ky < ny; ky++) {
          const int iy = (Y.bil ? (ky ? Y.a[j] + Y.n[j] : Y.a[j]) : Y.a[j] + ky) - by;
          const uint32_t wy = Y.bil ? (ky ? Y.w[j] : 256 - Y.w[j]) : Y.wq[j][ky];
          const uint16_t *row = src + iy * bw;
          for (int kx = 0; kx < nx; kx++) {
            const int ix = (X.bil ? (kx ? X.a[i] + X.n[i] : X.a[i]) : X.a[i] + kx) - bx;
            const uint32_t wx = X.bil ? (kx ? X.w[i] : 256 - X.w[i]) : X.wq[i][kx];
            const uint32_t wgt = wx * wy;
            const uint16_t px = row[ix];
            R += wgt * (px >> 11);
            G += wgt * ((px >> 5) & 63);
            B += wgt * (px & 31);
            T += wgt;
          }
        }
        const uint32_t h = T >> 1;
        *out++ = (uint16_t)((((R + h) / T) << 11) | (((G + h) / T) << 5) | ((B + h) / T));
      }
    }
    push(dx0, dy0 + r0, cols, r1 - r0, buf);
  }
}