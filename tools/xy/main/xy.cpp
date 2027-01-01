#include "lander.h"
#include <atomic>
#include <cstdio>
#include "scope.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/usb_serial_jtag_ll.h"

#if !CONFIG_APP_BUILD_TYPE_PURE_RAM_APP || !CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG_ENABLED
#error "Build the RAM demo with the USB serial console enabled"
#endif

using namespace xy;
static xy::Frame frames[2];
static std::atomic<bool> ready;
static std::atomic<unsigned> frameCount, pulseCount;
static std::atomic<bool> testing;
static std::atomic<unsigned> xRise, yRise;

// A 1x probe adds capacitance and slows the rising edge. Measure time to
// the digital input threshold in tenths of a microsecond, capped at 100 us.
static unsigned rise(unsigned mux, unsigned pin) {
  unsigned start = esp_cpu_get_cycle_count();
  REG_WRITE(mux, gpio | FUN_IE | FUN_PU);
  while (!(REG_READ(GPIO_IN1_REG) & pin))
    if (esp_cpu_get_cycle_count() - start >= 100 * mhz) return 1000;
  return (esp_cpu_get_cycle_count() - start) / (mhz / 10);
}

static void testWaves() {
  // Stagger the rising edges so each can be timed independently.
  unsigned start = esp_cpu_get_cycle_count();
  for (unsigned phase = 0; phase < 4; ++phase) {
    if (phase == 0) REG_WRITE(IO_MUX_GPIO41_REG, gpio | FUN_PD);
    if (phase == 2) yRise.store(rise(IO_MUX_GPIO41_REG, yPin));
    if (phase & 1) xRise.store(rise(IO_MUX_GPIO42_REG, xPin));
    else REG_WRITE(IO_MUX_GPIO42_REG, gpio | FUN_PD);
    while (esp_cpu_get_cycle_count() - start < (phase + 1) * 2000 * mhz) {}
  }
}

static void scan(void *) {
  int front = 0;
  unsigned pulses = 0;
  for (;;) {
    if (testing.load()) {
      testWaves();
      continue;
    }
    if (ready.load()) {
      front ^= 1;
      ready.store(false);
    }
    pulses += scanFrame(frames[front]);
    pulseCount.store(pulses);
    ++frameCount;
  }
}

extern "C" void app_main() {
  bool ok = checkPulls();
  if (ok) {
    xy::draw(frames[0], 1, 0);
    ok = xTaskCreatePinnedToCore(scan, "xy", 3072, nullptr, 5, nullptr, 1) == pdPASS;
  }
  if (!ok) xy::release();

  constexpr int flight = 4, diagnostics = 5;
  xy::Lander ship;
  bool swap = false;
  int back = 1, mode = flight, last = 0;
  unsigned prevFrames = 0, prevPulses = 0;
  int64_t start = esp_timer_get_time(), report = start;
  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    int64_t now = esp_timer_get_time();
    uint8_t key;
    if (usb_serial_jtag_ll_read_rxfifo(&key, 1)) {
      if (key >= 'A' && key <= 'Z') key += 'a'-'A';
      if (key >= '1' && key <= '3') mode = key - '0';
      else if (key == 'a') { mode = 0; start = now; }
      else if (key == 't') mode = diagnostics;
      else if (key == '4') { mode = flight; ship = {}; }
      else if (key == 'v') swap = !swap;
      else if (mode == flight) ship.key(key);
      testing.store(mode == diagnostics);
    }
    if (mode == flight) ship.tick();
    int pattern = mode ? mode : 1 + ((now-start)/8000000) % 3;
    if (ok && mode != diagnostics && !ready.load() && (pattern != 1 || last != 1)) {
      if (mode == flight) ship.draw(frames[back], swap);
      else xy::draw(frames[back], pattern, (now-start)*.000001f);
      back ^= 1;
      ready.store(true);
      last = pattern;
    }
    if (now-report >= (mode == flight ? 250000 : 1000000) && usb_serial_jtag_ll_txfifo_writable()) {
      unsigned f = frameCount.load(), p = pulseCount.load();
      unsigned fps = unsigned((f-prevFrames)*1000000LL/(now-report));
      char line[64];
      int len;
      if (ok && mode == flight) {
        len = snprintf(line, sizeof line, "XY %s x%d vx%d h%d vy%d F%d %uHz %s\r\n",
                       ship.status(), int(roundf(ship.x-15)), int(ship.vx),
                       int(roundf(ship.y)), int(roundf(ship.vy)), ship.fuel, fps,
                       ship.demo ? "R play V swap" : "J/L Space P R 4");
      } else if (ok && mode == diagnostics) {
        unsigned x = xRise.load(), y = yRise.load();
        len = snprintf(line, sizeof line, "XY TEST X250 %u.%uus Y125 %u.%uus (1-4/A/T)\r\n",
                       x/10, x%10, y/10, y%10);
      } else {
        len = snprintf(line, sizeof line, "XY %s %d %u fps, %u kHz (1-4/A/T)\r\n",
                       ok ? "OK" : "STOP", pattern, fps,
                       unsigned((p-prevPulses)*1000LL/(now-report)));
      }
      usb_serial_jtag_ll_write_txfifo((uint8_t*)line, std::min(len, int(sizeof line)-1));
      usb_serial_jtag_ll_txfifo_flush();
      prevFrames = f;
      prevPulses = p;
      report = now;
    }
    xTaskDelayUntil(&wake, pdMS_TO_TICKS(20));
  }
}
