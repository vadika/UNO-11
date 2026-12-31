#pragma once
#include <stdint.h>

// Wait for the loader. Disk timing varies, and a stray Return at 70Boot
// selects the wrong drive. Both link states use the kernel named by /unix.
class AutoBoot {
  static constexpr const char* loader="70Boot\n: ";
  const char* command=nullptr;
  unsigned pos=0;
  bool waiting=false;
public:
  void start(){pos=0;waiting=true;}
  void observe(uint8_t c){
    if(!waiting || c=='\r')return;
    if(c!=loader[pos]){
      pos=c==loader[0] ? 1 : 0;
      return;
    }
    if(loader[++pos])return;
    waiting=false;
    command="rk(0,0)rkunix\r";
  }
  int next(){
    if(!command)return -1;
    int c=*command++;
    if(!*command)command=nullptr;
    return c;
  }
  void cancel(){waiting=false;}
};
