#pragma once
#include "machine.h"
#include <setjmp.h>

extern jmp_buf trapbuf;

namespace pdp11 {
struct intr {
  uint8_t vec;
  uint8_t pri;
};
};

#define ITABN 8

extern pdp11::intr itab[ITABN];


enum {
  FLAGN = 8,
  FLAGZ = 4,
  FLAGV = 2,
  FLAGC = 1
};

namespace cpu {

extern uint16_t R[8];

extern uint16_t PC;
extern uint16_t PS;
extern uint16_t USP;
extern uint16_t KSP;
extern uint16_t LKS;
extern bool curuser;
extern bool prevuser;

void step();
#if defined(__XTENSA__) && defined(UNO11_44)
unsigned run(unsigned budget);
#endif
void reset(void);
void switchmode(bool newm);

void trapat(uint16_t vec);
void interrupt(uint8_t vec, uint8_t pri);
void handleinterrupt();

static inline bool N() {
  return (uint8_t)PS & FLAGN;
}

static inline bool Z() {
  return (uint8_t)PS & FLAGZ;
}

static inline bool V() {
  return (uint8_t)PS & FLAGV;
}

static inline bool C() {
  return (uint8_t)PS & FLAGC;
}

};
