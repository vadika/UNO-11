#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#ifdef UNO11_44
constexpr bool model44 = true;
#else
constexpr bool model44 = false;
#endif
// The Arduino runtime leaves less contiguous internal RAM than native IDF.
constexpr uint32_t wifiRAM = 264*1024;
#ifdef UNO11_WIFI
extern uint32_t RAM_SIZE;
#elif defined(UNO11_44) && defined(UNO11_NET_TEST)
constexpr uint32_t RAM_SIZE = wifiRAM;
#elif defined(ARDUINO_ARCH_ESP32)
constexpr uint32_t RAM_SIZE = (model44 ? 268 : 192)*1024;
#else
constexpr uint32_t RAM_SIZE = (model44 ? 320 : 192)*1024;
#endif
constexpr uint32_t IOBASE = model44 ? 017760000 : 0760000;
constexpr uint32_t BLOCKS = 203*24;
extern uint16_t *ram;
extern bool waiting, stopped, bsd, rebootRequested;
extern uint16_t ir, events;
enum Event { EV_RD=1, EV_WR=2, EV_DMA=4, EV_IRQ=8, EV_DISKR=16, EV_DISKW=32, EV_RX=64, EV_TX=128, EV_TRAPPED=256 };
// Independent latches avoid a read/modify/write of the event word on
// every memory access. Combine them only when the panel samples the bus.
struct BusDisplay {
  uint32_t addr;
  uint16_t data;
  uint8_t rd,wr;
  uint16_t flags()const{return rd|wr;}
};
extern BusDisplay bus;
bool diskBlock(unsigned block, uint8_t *data, bool write, unsigned bytes=512);
int inputByte();
void outputByte(uint8_t c);
void reportFault();
void startCPU();
void cycleCPU(unsigned budget, bool tick);
void panelRows(uint16_t rows[8], bool registers);
