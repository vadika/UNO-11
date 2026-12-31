#pragma once
#include "machine.h"
enum {
  INTBUS=0004, INTINVAL=0010, INTDEBUG=0014, INTIOT=0020,
  INTTTYIN=0060, INTTTYOUT=0064, INTFAULT=0250,
  INTCLOCK=0100, INTRK=0220
};
[[noreturn]] void panic();
