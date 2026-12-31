#include "avr11.h"
#include "cpu.h"
#include "mmu.h"
#include "rk05.h"
#include "unibus.h"
#include "../idf/main/autoboot.h"
#include <cassert>
#include <initializer_list>
#include <cstdio>

static uint16_t memory[RAM_SIZE/2];
static uint8_t disk[8192];
static unsigned transfers;
static bool failIO;
int inputByte(){return -1;}
void outputByte(uint8_t){}
void reportFault(){assert(false);}
bool diskBlock(unsigned n,uint8_t* data,bool write,unsigned bytes){
  assert(n*512+bytes<=sizeof disk);
  ++transfers;
  if(failIO)return false;
  if(write)memcpy(disk+n*512,data,bytes);
  else memcpy(data,disk+n*512,bytes);
  return true;
}

static void issue(unsigned fn,unsigned ba,unsigned words){
  rk11::write16(012,0);
  rk11::write16(010,ba);
  rk11::write16(006,-words);
  rk11::write16(004,fn);
  assert(rk11::busy() && !(rk11::read16(004)&0200));
}
static void transfer(unsigned fn,unsigned ba,unsigned words){
  issue(fn,ba,words);
  while(rk11::busy())rk11::poll();
  assert(!rk11::read16(002) && !rk11::read16(006));
}

static void checkAutoboot(){
  AutoBoot boot;
  auto exchange=[&](const char* output,const char* expected){
    while(*output)boot.observe(*output++);
    while(*expected)assert(boot.next()==*expected++);
    assert(boot.next()==-1);
  };
  const char* loader=">boot\r\n\n\r70Boot\n\r: ";
  const char* mounted="Mounted /user on /dev/rk2  \r\n# ";
  exchange(loader,""); // manual mode
  boot.start();
  exchange("error: ","");
  exchange(loader,"rk(0,0)rkunix\r");
  exchange(mounted,"");
  exchange(loader,""); // Never inject shell commands after boot.
  boot.start();
  boot.cancel();
  exchange(loader,"");
}

int main(){
  checkAutoboot();
  ram=memory;
  bsd=true;
  startCPU();
  uint16_t panel[8];
  for(int i=0;i<3;i++)panelRows(panel,false);
  unibus::write16(0x1234,0xabcd);
  assert(unibus::read16(0x1234)==0xabcd);
  for(int frame=0;frame<4;frame++){
    panelRows(panel,false);
    assert(panel[0]>>4==0x12 && panel[1]>>4==0x34);
    assert(panel[2]>>4==0xab && panel[3]>>4==0xcd);
    assert((panel[2]&12)==(frame<3?12:0));
  }
  unibus::write8(0x1235,0x33);
  panelRows(panel,false);
  assert((panel[2]&12)==4 && panel[3]>>4==0x33);
  // Both set gives V=0, even though N and C occupy different bit positions.
  for(unsigned op:{006000u,006200u,0106000u,0106200u}){
    ram[0]=op;
    cpu::R[7]=0;cpu::R[0]=0xffff;cpu::PS=FLAGC;
    cpu::step();
    assert(cpu::R[0]==0xffff && cpu::PS==(FLAGN|FLAGC));
  }
  mmu::SR0=1;
  mmu::write16(0772340,0200);
  mmu::write16(0772300,077406);
  mmu::write16(0772360,0400);
  mmu::write16(0772320,077406);
  assert(mmu::physical(12,false,false,true)==8204);
  mmu::setSR3(065);
  assert(mmu::physical(12,false,false,false)==8204);
  assert(mmu::physical(12,true,false,true)==16396);
  assert(mmu::read16(0772320)&0100);
  // Only the upper half of this unaligned page aliases I/O in 18-bit mode.
  mmu::write16(0772360,07500);
  assert(mmu::physical(4094,false,false,true)==0757776);
  assert(mmu::physical(4096,false,false,true)==0760000);
  mmu::setSR3(4);
  assert(mmu::physical(4094,false,false,true)==0757776);
  assert(mmu::physical(4096,false,false,true)==IOBASE);
  mmu::setSR3(065);
  mmu::write16(0772360,07600);
  assert(mmu::physical(0,false,false,true)==0760000);
  mmu::setSR3(4);
  assert(mmu::physical(0,false,false,true)==IOBASE);
  mmu::write16(0772360,0400);
  mmu::write16(0772320,0412); // Read-only, downward from click 1.
  assert(mmu::physical(64,false,false,true)==16448);
  for(unsigned test=0;test<2;test++){
    mmu::SR0=1;
    int vec=setjmp(trapbuf);
    if(!vec){
      mmu::physical(test?64:62,test,false,true);
      assert(false);
    }
    assert(vec==INTFAULT && (mmu::SR0&(test?020000:040000)));
  }

  // BSD grows the stack, undoes the recorded SP change and retries JSR.
  auto code=ram+4096;
  code[4]=004567; // JSR R5,4(PC)
  code[5]=4;
  code[8]=000205; // RTS R5
  mmu::write16(0772320,0416);
  mmu::SR0=1;
  cpu::R[5]=01234;cpu::R[6]=64;cpu::R[7]=8;
  int fault=setjmp(trapbuf);
  if(!fault){cpu::step();assert(false);}
  assert(fault==INTFAULT && (mmu::SR0&040000));
  assert(mmu::SR2==8 && mmu::SR1==0366 && cpu::R[6]==62);
  mmu::write16(0772320,016);
  mmu::SR0=1;
  cpu::R[6]-=int8_t(mmu::SR1)>>3;
  cpu::R[7]=mmu::SR2;
  cpu::step();
  assert(cpu::R[7]==16 && cpu::R[5]==12 && cpu::R[6]==62);
  cpu::step();
  assert(cpu::R[7]==12 && cpu::R[5]==01234 && cpu::R[6]==64);

  mmu::setSR3(060);
  mmu::write16(0770200,0);
  mmu::write16(0770204,040000);
  for(unsigned i=0;i<sizeof disk;++i)disk[i]=uint8_t(i*3+i/512);
  transfer(5,0,4096);
  assert(transfers==2 && !memcmp(ram,disk,sizeof disk));
  // The first sector straddles a noncontiguous DMA boundary. The last
  // is a short transfer and must preserve bytes beyond the word count.
  auto p=reinterpret_cast<uint8_t*>(ram);
  transfer(5,8100,900);
  assert(!memcmp(p+8100,disk,92) && !memcmp(p+16384,disk+92,1708));
  memset(p+8100,1,92);
  memset(p+16384,2,1708);
  uint8_t end=disk[1800];
  transfer(3,8100,900);
  assert(disk[91]==1 && disk[92]==2 && disk[1799]==2 && disk[1800]==end);
  // Reach the last sector of extended RAM through the 18-bit UNIBUS.
  constexpr unsigned top=RAM_SIZE-8192;
  mmu::write16(0770200,top&0xffff);
  mmu::write16(0770202,top>>16);
  transfer(5,8192-512,256);
  assert(!memcmp(p+RAM_SIZE-512,disk,512));
  // Hold off DMA and the interrupt until the last chunk completes.
  memset(p+top,0,8192);
  issue(0105,0,4096);
  assert(!p[top] && !itab[0].vec);
  rk11::poll();
  assert(!memcmp(p+top,disk,4096) && rk11::busy() && !itab[0].vec);
  mmu::write16(0770202,0);
  rk11::poll();
  assert(!memcmp(p+top,disk,8192) && !rk11::busy() && itab[0].vec==INTRK);
  itab[0]={};
  mmu::write16(0770200,0);
  ram[0]=01234;
  issue(0105,0,256);
  rk11::reset();
  rk11::poll();
  assert(ram[0]==01234 && !itab[0].vec && rk11::read16(004)==0200);
  failIO=true;
  issue(0103,0,256);
  rk11::poll();
  assert(rk11::read16(002)==040000 && rk11::read16(004)&0100000);
  assert(itab[0].vec==INTRK && rk11::read16(006)==uint16_t(-256));
  puts("PASS MMU remapping, protection, grouped disk I/O and split DMA");
}
