#pragma once
#include "machine.h"

namespace mmu {
struct Page {
  uint32_t bias;
  uint16_t first, length, par, pdr;
};
extern Page pages[model44 ? 32 : 16];
extern uint16_t SR0, SR1, SR2, SR3;
void setSR3(uint16_t value);
uint32_t dma(uint32_t addr);
uint32_t decode(uint16_t a, bool w, bool user, bool data=true);
uint16_t read16(uint32_t a);
void write16(uint32_t a, uint16_t v);

inline void delta(unsigned reg, int change) {
  if (model44 && !(SR0 & 0160000) && reg != 7) {
    unsigned code = ((change & 31) << 3) | reg;
    SR1 |= SR1 ? code << 8 : code;
  }
}

// A negative offset underflows, so one comparison checks both limits.
inline uint32_t physical(uint16_t a,bool write,bool user,bool data) {
  bool split=model44 && data && (SR3 & (user ? 1 : 4));
  Page &p=pages[(a>>13)+(user?8:0)+(split?16:0)];
  if((SR0&1) && unsigned(a)-p.first<p.length && (!write || (p.pdr&4))){
    if(write)p.pdr|=0100;
    return p.bias+a;
  }
  return decode(a,write,user,data);
}
}
