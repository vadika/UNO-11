#include "Link.h"
#include <cassert>
#include <cstdio>
int main(){
 uint16_t rows[8]={};
 panel::Decoder rx;
 for(int k=0;k<96;k++){
   memset(rows,0,sizeof rows);rows[k/12]=1<<(11-k%12);
   uint8_t b[panel::N];panel::pack(rows,b);
   for(auto x:b)if(rx.push(x))assert(x==b[14]);
   for(int j=0;j<12;j++)assert(rx.b[j+2]==(j==k/8?128>>(k%8):0));
   b[6]^=1;for(auto x:b)assert(!rx.push(x));
   for(int j=0;j<7;j++)rx.push(b[j]);
   b[6]^=1;bool ok=false;for(auto x:b)ok=rx.push(x);assert(ok);
 }
 puts("PASS 96 LEDs, damaged packets, lost bytes and frame recovery");
}
