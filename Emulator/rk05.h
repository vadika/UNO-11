#pragma once
#include "machine.h"
namespace rk11 {
// The worker owns only this staged request between submit and completion.
struct Request {
  unsigned block,bytes;
  bool write;
  alignas(4) uint8_t data[4096];
  bool execute();
};
void submit(Request& request);
bool result(bool& ok,bool wait);
void poll();
bool busy();
void reset();
void write16(uint32_t a, uint16_t v);
uint16_t read16(uint32_t a);
};

enum {
  RKOVR = (1 << 14),
  RKNXD = (1 << 7),
  RKNXC = (1 << 6),
  RKNXS = (1 << 5)
  };
