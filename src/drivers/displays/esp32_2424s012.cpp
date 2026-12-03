#include "displayDriver.h"

#ifdef ESP32_2424S012

#include <Arduino.h>
#include <WiFi.h>
#include <LovyanGFX.hpp>
#include <atomic>
#include "monitor.h"
#include "version.h"

namespace {
constexpr int W = 240;
constexpr int H = 240;
constexpr uint16_t ACCENT = 0xFD20;
constexpr int BACKLIGHT_PIN = 3;
constexpr uint16_t BLACK = 0x0000;
constexpr uint16_t WHITE = 0xFFFF;
constexpr uint16_t LIGHT_GREY = 0xC618;

class RoundDisplay : public lgfx::LGFX_Device {
  lgfx::Bus_SPI bus;
  lgfx::Panel_GC9A01 panel;

public:
  RoundDisplay()
  {
    auto spi = bus.config();
    spi.spi_host = SPI2_HOST;
    spi.spi_mode = 0;
    spi.freq_write = 20000000;
    spi.freq_read = 10000000;
    spi.pin_sclk = 6;
    spi.pin_mosi = 7;
    spi.pin_miso = -1;
    spi.pin_dc = 2;
    spi.dma_channel = SPI_DMA_CH_AUTO;
    bus.config(spi);
    panel.setBus(&bus);

    auto cfg = panel.config();
    cfg.pin_cs = 10;
    cfg.pin_rst = -1;
    cfg.pin_busy = -1;
    cfg.memory_width = W;
    cfg.memory_height = H;
    cfg.panel_width = W;
    cfg.panel_height = H;
    cfg.readable = false;
    cfg.invert = true;
    cfg.rgb_order = false;
    cfg.bus_shared = false;
    panel.config(cfg);
    setPanel(&panel);
  }
};

RoundDisplay tft;
std::atomic<bool> backlight{true};
std::atomic<unsigned> rotations{0};
unsigned rotation = 1;
int lastPage = -1;
bool displayReady = false;

void line(const String &value, int y, int width, int size = 1,
          uint16_t color = WHITE)
{
  tft.setTextColor(color, BLACK);
  tft.setTextSize(size);
  while (size > 1 && tft.textWidth(value, &lgfx::fonts::Font2) > width)
    tft.setTextSize(--size);
  tft.setTextPadding(width);
  tft.drawCentreString(value, W / 2, y, &lgfx::fonts::Font2);
  tft.setTextPadding(0);
}

void initRoundDisplay()
{
  Serial.println("[2424S012] Enabling backlight GPIO3");
  pinMode(BACKLIGHT_PIN, OUTPUT);
  digitalWrite(BACKLIGHT_PIN, HIGH);
  Serial.println("[2424S012] Initializing LovyanGFX / GC9A01 on SPI2");
  const bool ready = tft.init();
  displayReady = ready;
  Serial.printf("[2424S012] Display init: %s\n", ready ? "OK" : "FAILED");
  if (!ready) return;
  tft.setRotation(rotation);
  for (uint16_t color : {uint16_t(0xF800), uint16_t(0x07E0), uint16_t(0x001F)}) {
    tft.fillScreen(color);
    delay(250);
  }
  tft.fillScreen(BLACK);
  Serial.println("[2424S012] RGB test complete");
}

void toggleBacklight()
{
  backlight.store(!backlight.load());
  digitalWrite(BACKLIGHT_PIN, backlight.load() ? HIGH : LOW);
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
    tft.fillScreen(BLACK);
    tft.drawCircle(W / 2, H / 2, 116, ACCENT);
    lastPage = page;
  }
}

void loading()
{
  if (!displayReady) return;
  prepare(-2);
  line("NerdMiner", 75, 170, 2, ACCENT);
  line(CURRENT_VERSION, 116, 200);
  line("Starting...", 150, 160);
}

void setupScreen()
{
  if (!displayReady) return;
  prepare(-3);
  line("Wi-Fi setup", 59, 175, 2, ACCENT);
  line("NerdMinerAP", 103, 200, 1);
  line("192.168.4.1", 132, 190);
  line("See serial log for AP", 165, 165);
}

void minerScreen(unsigned long elapsed)
{
  const mining_data data = getMiningData(elapsed);
  if (!displayReady || !backlight.load()) return;
  prepare(0);
  line("NERDMINER", 29, 130, 1, ACCENT);
  line(data.currentHashRate, 57, 175, 3);
  line("KH/s", 105, 150, 1, ACCENT);
  line("Shares: " + data.completedShares, 130, 190);
  line("Best: " + data.bestDiff, 153, 175);
  line(WiFi.status() == WL_CONNECTED ? "Wi-Fi connected" : "Wi-Fi offline",
       182, 150, 1, LIGHT_GREY);
}

void statsScreen(unsigned long elapsed)
{
  const mining_data data = getMiningData(elapsed);
  if (!displayReady || !backlight.load()) return;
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
