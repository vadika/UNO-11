#include "machine.h"
#include "avr11.h"
#include "cpu.h"
#include "rk05.h"
#include "mmu.h"
#include "cons.h"

uint16_t *ram;
uint16_t ir, events;
BusDisplay bus;
bool waiting, stopped, bsd, rebootRequested;
jmp_buf trapbuf;
static bool trapping;
[[noreturn]] void panic(){ longjmp(trapbuf, 256); }

namespace cons {
static uint16_t rx, tx, data;
static int pending=-1;
static bool eraseEcho;
void clearterminal() {rx=0;tx=0200;pending=-1;}
void poll(){
  if(!(rx&0200)){
    int c=inputByte();
    // V6 uses DEL for interrupt. Both terminal erase keys send BS.
    if(bsd){
      if(c=='\b')c=127;
    }else if(c==127)c='\b';
    else if(c==3)c=127;
    if(c>=0){eraseEcho=c=='\b';data=c&127;rx|=0200;events|=EV_RX;if(rx&0100)cpu::interrupt(INTTTYIN,4);}
  }
  if(pending>=0){
    outputByte(pending);
    // Expand only the echoed erase. Programs may overstrike with BS.
    if(eraseEcho && pending=='\b'){
      outputByte(' ');outputByte('\b');eraseEcho=false;
    }
    pending=-1; tx|=0200; events|=EV_TX;
    if(tx&0100)cpu::interrupt(INTTTYOUT,4);
  }
}
uint16_t read16(uint32_t a){
  switch(a&6){
    case 0:return rx;
    case 2:rx&=~0200;return data;
    case 4:return tx;
    default:return 0;
  }
}
void write16(uint32_t a,uint16_t v){
  switch(a&6){
    case 0:rx=(rx&0200)|(v&0100); break;
    case 4:tx=(tx&0200)|(v&0100); break;
    case 6:pending=v&127; tx&=~0200; break;
  }
}
}
namespace rk11 {
static uint16_t cs,wc,da,er;
static uint32_t ba;
static Request request;
static unsigned first,second,split;
static bool active;

bool Request::execute(){
  if(!bsd && bytes<512){
    if(!write)return diskBlock(block,data,false);
    uint8_t sector[512];
    if(!diskBlock(block,sector,false))return false;
    memcpy(sector,data,bytes);
    return diskBlock(block,sector,true);
  }
  return diskBlock(block,data,write,bytes);
}

#if !defined(ESP_PLATFORM) || defined(ARDUINO_ARCH_ESP32)
// The host and Arduino builds service requests on the emulator thread.
static bool success;
void submit(Request& r){success=r.execute();}
bool result(bool& ok,bool){ok=success;return true;}
#endif

bool busy(){return active;}
void reset(){
  // Drain an outstanding write before reusing its buffer. Discard read DMA.
  bool ignored;
  if(active)result(ignored,true);
  active=false;
  cs=0200; da=er=wc=ba=0;
}
uint16_t read16(uint32_t a){
  switch(a&016){
    case 0:return active?04500:04700;
    case 2:return er;
    case 4:return cs|((ba>>12)&060);
    case 6:return wc;
    case 010:return ba;
    case 012:return da;
    default:return 0;
  }
}
static void finish(uint16_t error){
  active=false;
  er=error;
  cs|=0200;
  if(er)cs|=0140000;
  if(cs&0100)cpu::interrupt(INTRK,5);
}

static void issue(){
  unsigned n=((da&017777)>>4)*12+(da&15),unit=da>>13;
  if(unit>=(bsd?3u:1u))return finish(RKNXD);
  if((da&15)>11)return finish(RKNXS);
  if(n>=BLOCKS)return finish(RKOVR);
  // One pack page per request. A single sector can span two UNIBUS maps.
  unsigned left=8192-(ba&8191);
  unsigned limit=bsd?(8-n%8)*512:512;
  unsigned bytes=2*(65536u-wc);
  if(bytes>limit)bytes=limit;
  if(bytes>left && bytes>512)bytes=left<512?512:left/512*512;
  split=bytes<left?bytes:left;
  first=mmu::dma(ba);
  if((first&1)||first+split>RAM_SIZE)return finish(02000);
  if(bytes>split){
    second=mmu::dma(ba+split);
    if((second&1)||second+bytes-split>RAM_SIZE)return finish(02000);
  }
  request.block=unit*BLOCKS+n;
  request.bytes=bytes;
  if(request.write){
    memcpy(request.data,(uint8_t*)ram+first,split);
    if(bytes>split)memcpy(request.data+split,(uint8_t*)ram+second,bytes-split);
  }
  active=true;
  cs&=~0200;
  submit(request);
}

void poll(){
  if(!active)return;
  bool ok;
  if(!result(ok,false))return;
  if(!ok)return finish(040000);
  unsigned bytes=request.bytes;
  if(!request.write){
    memcpy((uint8_t*)ram+first,request.data,split);
    if(bytes>split)memcpy((uint8_t*)ram+second,request.data+split,bytes-split);
  }
  wc+=bytes/2;
  ba+=bytes;
  unsigned n=request.block%BLOCKS+(bytes+511)/512;
  da=(da&0160000)|(n/12)*16|(n%12);
  if(wc)issue();
  else finish(0);
}

void write16(uint32_t a,uint16_t v){
  if(active){
    if((a&016)==4){
      if((v&017)==1)reset();
      else cs=(cs&~0100)|(v&0100);
    }
    return;
  }
  switch(a&016){
    case 4:{
      ba=(ba&65535)|((v&060)<<12);
      cs=(v&017516)|0200;
      if(!(v&1))return;
      unsigned fn=(v>>1)&7;
      if(!fn){reset();return;}
      if(fn!=1&&fn!=2)return finish(fn==4||fn==6?0:040000);
      er=0;
      request.write=fn==1;
      events|=EV_DMA|(request.write?EV_DISKW:EV_DISKR);
      issue();
      break;
    }
    case 6:wc=v;break;
    case 010:ba=(ba&0600000)|v;break;
    case 012:da=v;break;
  }
}
}
void startCPU(){memset(ram,0,RAM_SIZE);cpu::reset();}
void cycleCPU(unsigned budget,bool tick){
  if(stopped)return;
  int vec=setjmp(trapbuf);
  if(vec){
    if(rebootRequested)return;
    if(vec==256 || trapping){stopped=true;reportFault();return;}
    trapping=true;events|=EV_TRAPPED;cpu::trapat(vec);trapping=false;
    return;
  }
  if(tick){
    cpu::LKS|=0200;
    if(cpu::LKS&0100)cpu::interrupt(INTCLOCK,6);
  }
  rk11::poll();
  cons::poll();
  while(budget){
    if(itab[0].vec && itab[0].pri>((cpu::PS>>5)&7)){
      trapping=true;cpu::handleinterrupt();trapping=false;
    }
    if(waiting)break;
#if defined(__XTENSA__) && defined(UNO11_44)
    budget=cpu::run(budget);
#else
    cpu::step();
    --budget;
#endif
    if(cons::pending>=0)cons::poll();
  }
}
void panelRows(uint16_t rows[8],bool registers){
  using namespace cpu;
  static uint16_t prev1,prev2;
  events|=bus.flags();
  bus.rd=bus.wr=0;
  uint16_t e=events|prev1|prev2;
  prev2=prev1;prev1=events;events=0;
  if(registers){for(int i=0;i<8;i++)rows[i]=R[i]&4095;return;}
  rows[0]=((bus.addr>>8)&255)*16+((bus.addr>>16)&3)*4+(!stopped&&!waiting)*2+waiting;
  rows[1]=(bus.addr&255)*16+(curuser?8:4)+(mmu::SR0&1)*2+stopped;
  rows[2]=(bus.data>>8)*16+!!(e&EV_RD)*8+!!(e&EV_WR)*4+!!(e&EV_DMA)*2+!!(e&EV_IRQ);
  rows[3]=(bus.data&255)*16+!!(e&EV_DISKR)*8+!!(e&EV_DISKW)*4+!!(e&EV_RX)*2+!!(e&EV_TX);
  rows[4]=(PC>>8)*16+(PS&15);
  rows[5]=(PC&255)*16+((PS>>4)&14)+!!(e&EV_TRAPPED);
  rows[6]=(ir>>8)*16+((R[6]>>12)&15);
  rows[7]=(ir&255)*16+((R[6]>>8)&15);
}
