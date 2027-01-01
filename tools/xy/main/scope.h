#pragma once
#include "trace.h"
#include <initializer_list>
#include "esp_cpu.h"
#include "esp_attr.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "soc/gpio_reg.h"
#include "soc/io_mux_reg.h"

namespace xy {
// UNO R4 WiFi J6 pins 1 and 2. Never enable the output drivers.
// A 1x probe's capacitance and the internal pulls form a low-pass filter.
constexpr unsigned xPin = 1u << (42-32), yPin = 1u << (41-32);
constexpr unsigned pins = xPin | yPin;
constexpr unsigned mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ;
constexpr unsigned gpio = FUNC_MTDI_GPIO41 << MCU_SEL_S;
static_assert(FUNC_MTMS_GPIO42 == FUNC_MTDI_GPIO41);
static_assert(FUN_PU == 2*FUN_PD);

inline bool checkPulls() {
  REG_WRITE(GPIO_ENABLE1_W1TC_REG, pins);
  for (unsigned pull : {FUN_PD, FUN_PU}) {
    REG_WRITE(IO_MUX_GPIO42_REG, gpio | FUN_IE | pull);
    REG_WRITE(IO_MUX_GPIO41_REG, gpio | FUN_IE | pull);
    esp_rom_delay_us(300);
    if ((REG_READ(GPIO_IN1_REG) & pins) != (pull == FUN_PD ? 0u : pins))
      return false;
  }
  return true;
}

inline void release() {
  REG_WRITE(IO_MUX_GPIO42_REG, gpio);
  REG_WRITE(IO_MUX_GPIO41_REG, gpio);
}

// Keep the timed loop in instruction RAM even when its only caller is in flash.
static unsigned IRAM_ATTR __attribute__((noinline)) scanFrame(const Frame &frame) {
  unsigned ax = 0, ay = 0, pulses = 0;
  constexpr unsigned cycles = mhz * sampleUs;
  unsigned deadline = esp_cpu_get_cycle_count();
  for (auto p : frame) {
    // A preempted pull charges the probe to a rail. Protect just one point
    // and float both pins before letting pending local interrupts run.
    auto level = portSET_INTERRUPT_MASK_FROM_ISR();
    unsigned now = esp_cpu_get_cycle_count();
    if (int32_t(now - deadline) >= int32_t(cycles)) deadline = now;
    deadline += cycles;
    do {
      // Pulse density: carry selects pull-up, no carry selects pull-down.
      ax = (ax & 255) + p.x;
      ay = (ay & 255) + p.y;
      REG_WRITE(IO_MUX_GPIO42_REG, gpio | (FUN_PD << (ax >> 8)));
      REG_WRITE(IO_MUX_GPIO41_REG, gpio | (FUN_PD << (ay >> 8)));
      ++pulses;
    } while (int32_t(esp_cpu_get_cycle_count() - deadline) < 0);
    release();
    portCLEAR_INTERRUPT_MASK_FROM_ISR(level);
  }
  return pulses;
}
}
