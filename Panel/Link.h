#pragma once
#include <stdint.h>
#include <string.h>
namespace panel {
constexpr int N=15;
inline uint8_t crc(const uint8_t *b,int n){
  uint8_t c=0;
  while(n--){
    c^=*b++;
    for(int k=0;k<8;k++) c=(c<<1)^((c&128)?7:0);
  }
  return c;
}
inline void pack(const uint16_t rows[8],uint8_t b[N]){
  b[0]=0x50;b[1]=0x11;
  for(int i=0;i<4;i++){
    uint16_t a=rows[2*i],d=rows[2*i+1];
    b[2+i*3]=a>>4;b[3+i*3]=(a<<4)|(d>>8);b[4+i*3]=d;
  }
  b[14]=crc(b,14);
}
struct Decoder {
  uint8_t b[N]={};
  bool push(uint8_t v){
    memmove(b,b+1,N-1);b[N-1]=v;
    return b[0]==0x50&&b[1]==0x11&&crc(b,14)==b[14];
  }
};
}
