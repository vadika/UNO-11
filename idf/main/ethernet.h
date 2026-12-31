#pragma once
#include <stdint.h>
namespace ethernet {
bool loadProfile();
bool forget();
bool setup(bool configure,bool clientsOnly);
uint16_t read(unsigned off);
void write(unsigned off,uint16_t value);
}
