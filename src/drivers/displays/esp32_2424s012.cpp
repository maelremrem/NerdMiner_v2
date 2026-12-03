#include "displayDriver.h"

#ifdef ESP32_2424S012

#include <Arduino.h>
#include <WiFi.h>
#include <TFT_eSPI.h>
#include <atomic>
#include "monitor.h"
#include "version.h"

namespace {
constexpr int W = 240;
constexpr int H = 240;
constexpr uint16_t ACCENT = 0xFD20;
TFT_eSPI tft;
std::atomic<bool> backlight{true};
std::atomic<unsigned> rotations{0};
unsigned rotation = 1;
int lastPage = -1;

void line(const String &value, int y, int width, int size = 1,
          uint16_t color = TFT_WHITE)
{
  tft.setTextColor(color, TFT_BLACK);
  tft.setTextSize(size);
  while (size > 1 && tft.textWidth(value, 2) > width)
    tft.setTextSize(--size);
  tft.setTextPadding(width);
  tft.drawCentreString(value, W / 2, y, 2);
  tft.setTextPadding(0);
}

void initRoundDisplay()
{
  tft.init();
  tft.setRotation(rotation);
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, TFT_BACKLIGHT_ON);
  tft.fillScreen(TFT_BLACK);
}

void toggleBacklight()
{
  backlight.store(!backlight.load());
  digitalWrite(TFT_BL, backlight.load() ? TFT_BACKLIGHT_ON : !TFT_BACKLIGHT_ON);
}

void rotate()
{
  rotations.fetch_add(1);
}

void prepare(int page)
{
  const unsigned steps = rotations.exchange(0);
  if (steps) {
    rotation = (rotation + steps) % 4;
    tft.setRotation(rotation);
    lastPage = -1;
  }
  if (lastPage != page) {
    tft.fillScreen(TFT_BLACK);
    tft.drawCircle(W / 2, H / 2, 116, ACCENT);
    lastPage = page;
  }
}

void loading()
{
  prepare(-2);
  line("NerdMiner", 75, 170, 2, ACCENT);
  line(CURRENT_VERSION, 116, 200);
  line("Starting...", 150, 160);
}

void setupScreen()
{
  prepare(-3);
  line("Wi-Fi setup", 59, 175, 2, ACCENT);
  line("NerdMinerAP", 103, 200, 1);
  line("192.168.4.1", 132, 190);
  line("See serial log for AP", 165, 165);
}

void minerScreen(unsigned long elapsed)
{
  const mining_data data = getMiningData(elapsed);
  if (!backlight.load()) return;
  prepare(0);
  line("NERDMINER", 29, 130, 1, ACCENT);
  line(data.currentHashRate, 57, 175, 3);
  line("KH/s", 105, 150, 1, ACCENT);
  line("Shares: " + data.completedShares, 130, 190);
  line("Best: " + data.bestDiff, 153, 175);
  line(WiFi.status() == WL_CONNECTED ? "Wi-Fi connected" : "Wi-Fi offline",
       182, 150, 1, TFT_LIGHTGREY);
}

void statsScreen(unsigned long elapsed)
{
  const mining_data data = getMiningData(elapsed);
  if (!backlight.load()) return;
  prepare(1);
  line("STATISTICS", 28, 135, 1, ACCENT);
  line(data.currentTime, 53, 170, 2);
  line("Valid blocks: " + data.valids, 94, 195);
  line("Total KH: " + data.totalKHashes, 117, 200);
  line("Jobs: " + data.templates, 140, 180);
  line("Uptime", 165, 160, 1, ACCENT);
  line(data.timeMining, 185, 140);
}

void noop(unsigned long) {}
CyclicScreenFunction screens[] = {minerScreen, statsScreen};
}

DisplayDriver esp32_2424S012Driver = {
    initRoundDisplay, toggleBacklight, rotate, loading, setupScreen, screens, noop, noop,
    SCREENS_ARRAY_SIZE(screens), 0, W, H};

#endif
