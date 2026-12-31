#pragma once
#include "machine.h"

namespace unibus {
uint16_t read8(uint32_t addr);
void write8(uint32_t a, uint16_t v);
uint16_t readIO(uint32_t a);
void writeIO(uint32_t a, uint16_t v);

inline uint16_t read16(uint32_t a) {
  if ((a&1) || a>=RAM_SIZE) return readIO(a);
  bus.addr=a;
  bus.rd=EV_RD;
  return bus.data=ram[a/2];
}

inline void write16(uint32_t a,uint16_t v) {
  if ((a&1) || a>=RAM_SIZE) return writeIO(a,v);
  bus.addr=a;
  bus.wr=EV_WR;
  ram[a/2]=bus.data=v;
}
}
