// System information for the Info page 2 (like the Performance tab of a task manager):
// CPU load per core (measured with the idle task), internet speed test.
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <esp_freertos_hooks.h>
#include "app.h"

static volatile uint32_t idleCnt[2] = {0, 0};
static bool idle0() { idleCnt[0]++; return true; }
static bool idle1() { idleCnt[1]++; return true; }

static uint32_t lastSample = 0, lastCnt[2] = {0, 0};
static float maxRate[2] = {0, 0};
static int load[2] = {-1, -1};
static bool hooked = false;

void sysinfoBegin() {
  hooked = esp_register_freertos_idle_hook_for_cpu(idle0, 0) == ESP_OK;
  esp_register_freertos_idle_hook_for_cpu(idle1, 1);
  lastSample = millis();
}

// The idle task of a core runs when nothing else does. Its loops per second are counted; the best rate seen so far
// stands for "100 % idle", so the load is 100 - (rate / best rate). It is an estimate, good to a few percent.
void sysinfoTick() {
  if (!hooked) return;
  const uint32_t now = millis();
  if (now - lastSample < 1000) return;
  const float dt = (now - lastSample) / 1000.0f;
  lastSample = now;
  for (int c = 0; c < 2; c++) {
    const uint32_t n = idleCnt[c];
    const float rate = (n - lastCnt[c]) / dt;
    lastCnt[c] = n;
    if (rate > maxRate[c]) maxRate[c] = rate;
    if (maxRate[c] > 0) {
      int l = (int)lroundf(100.0f - 100.0f * rate / maxRate[c]);
      load[c] = constrain(l, 0, 100);
    }
  }
}

int sysCpuLoad(int core) {
  return (core >= 0 && core < 2) ? load[core] : -1;
}

// ---------------------------------------------------------------- internet speed
static char spd[44] = "not tested (press Speed test)";

const char *sysSpeedText() {
  return spd;
}

bool sysSpeedTest(bool cancelable) {
  if (netBusy()) { snprintf(spd, sizeof(spd), "WiFi busy, try again"); return false; }
  const bool wasOn = WiFi.status() == WL_CONNECTED;
  if (!wasOn) {
    if (!settings.ssid[0]) { snprintf(spd, sizeof(spd), "no WiFi set"); return false; }
    snprintf(spd, sizeof(spd), "connecting...");
    WiFi.mode(WIFI_STA);
    netPickBest();
    WiFi.begin(settings.ssid, settings.pass);
    for (uint32_t t0 = millis(); WiFi.status() != WL_CONNECTED && millis() - t0 < 12000;) {
      delay(100);
      yield();
      int x, y;
      if (cancelable && touchPoll(x, y) == G_TAP) { snprintf(spd, sizeof(spd), "cancelled"); wifiOff(); return false; }
    }
    if (WiFi.status() != WL_CONNECTED) { snprintf(spd, sizeof(spd), "WiFi not reachable"); wifiOff(); return false; }
  }
  bool ok = false;
  if (ESP.getMaxAllocHeap() < 40000) {
    snprintf(spd, sizeof(spd), "low memory (%u KB)", (unsigned)(ESP.getMaxAllocHeap() / 1024));
  } else {
    const int want = 400000;  // downloads 400 KB from Cloudflare's speed server and times it
    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    const uint32_t t0 = millis();
    if (!http.begin(client, "https://speed.cloudflare.com/__down?bytes=400000")) {
      snprintf(spd, sizeof(spd), "cannot start");
    } else {
      http.setTimeout(6000);
      http.setConnectTimeout(6000);
      http.setUserAgent("Mozilla/5.0 (X11; Linux x86_64) Chrome/120 Safari/537.36");
      const int code = http.GET();
      const uint32_t ping = millis() - t0;  // connection + first answer
      if (code != 200) {
        snprintf(spd, sizeof(spd), "failed (HTTP %d)", code);
      } else {
        WiFiClient *s = http.getStreamPtr();
        static uint8_t buf[1024];
        uint32_t got = 0, t1 = millis();
        bool cancel = false;
        while (s && got < (uint32_t)want && millis() - t1 < 10000 && (http.connected() || s->available())) {
          const int n = s->available();
          if (n > 0) {
            got += s->read(buf, n > (int)sizeof(buf) ? sizeof(buf) : n);
          } else {
            delay(1);
          }
          int x, y;
          if (cancelable && touchPoll(x, y) == G_TAP) { cancel = true; break; }
        }
        const uint32_t ms = millis() - t1;
        if (cancel) {
          snprintf(spd, sizeof(spd), "cancelled");
        } else if (got < 20000 || ms == 0) {
          snprintf(spd, sizeof(spd), "too little data (%u KB)", (unsigned)(got / 1024));
        } else {
          const float mbit = got * 8.0f / (ms * 1000.0f);
          snprintf(spd, sizeof(spd), "%.1f Mbit/s  latency %u ms", (double)mbit, (unsigned)ping);
          ok = true;
        }
      }
      http.end();
    }
  }
  if (!wasOn) wifiOff();
  Serial.printf("Speed test: %s\n", spd);
  return ok;
}
