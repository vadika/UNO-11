#include "cpu.h"
#include "mmu.h"
#include <Arduino.h>
#undef PS

bool diskBlock(unsigned,uint8_t*,bool,unsigned){return false;}
int inputByte(){return -1;}
void outputByte(uint8_t){}
void reportFault(){abort();}
void boardLoop(){delay(100);}

struct State {
  uint16_t r[8],ps,pc,ins,sr0,sr1,sr2,events,data;
  uint32_t addr,trap;
  uint16_t pdr,words[17],prior[10],ioPdr,ksp,usp,mode;
};
static unsigned cases,slices;
static uint16_t fallback;
static const uint16_t normal[]={0,1,0x7fff,0x8000,0xffff,0xaaaa,0x5555};
static const uint16_t *initial=normal;
static uint16_t protection=077406;
static uint16_t ioProtection;
static uint16_t previousProtection;
static bool previousUser;
static State runOne(bool fast,uint16_t start,unsigned count,unsigned flags,bool user,uint16_t sr0) {
  using namespace cpu;
  memcpy(R,initial,sizeof normal);
  R[7]=start;
  curuser=user;
  prevuser=previousUser;
  KSP=0x4560;USP=0x3450;
  PS=flags|(user?0140000:0)|(prevuser?030000:0);
  PC=0x7890;ir=0x1234;events=0x80;bus={0x4abce,0x3421,0,0};
  mmu::SR0=sr0;mmu::SR1=01234;mmu::SR2=04321;mmu::setSR3(025);
  const unsigned pd=user?0777620:0772320;
  mmu::write16(pd,protection);
  if(ioProtection)mmu::write16(pd+016,ioProtection);
  const unsigned pi=prevuser?0777602:0772302;
  auto priorI=ram+98304+32,priorD=priorI+4096;
  if(previousProtection){
    mmu::write16(pi+040,3072);
    mmu::write16(pi+060,3200);
    mmu::write16(pi,previousProtection);
    mmu::write16(pi+020,previousProtection);
    for(unsigned i=0;i<4;i++){priorI[i]=0x8000+i;priorD[i]=i;}
  }
  auto mem=ram+65536+30;
  for(unsigned i=0;i<17;i++)mem[i]=uint16_t(0x8001+(i-2)*0x1237);
  int trap=setjmp(trapbuf);
  if(!trap){
    if(fast){
      slices=0;
      while(count){
        count=run(count);
        if(!slices)fallback=ir;
        ++slices;
      }
    }
    else while(count--)step();
  }else if(fast){slices=0;fallback=ir;}
  State out={{},PS,PC,ir,mmu::SR0,mmu::SR1,mmu::SR2,uint16_t(events|bus.flags()),bus.data,bus.addr,unsigned(trap),
             mmu::read16(pd),{}};
  memcpy(out.words,mem,sizeof out.words);
  memcpy(out.r,R,sizeof R);
  out.ioPdr=mmu::read16(pd+016);
  out.ksp=KSP;out.usp=USP;out.mode=curuser|(prevuser<<1);
  if(previousProtection){
    memcpy(out.prior,priorI,8);
    memcpy(out.prior+4,priorD,8);
    out.prior[8]=mmu::read16(pi);
    out.prior[9]=mmu::read16(pi+020);
  }
  return out;
}
static void check(uint16_t start,unsigned count,unsigned flags,bool user=false,uint16_t sr0=1){
  ++cases;
  auto ref=runOne(false,start,count,flags,user,sr0);
  auto fast=runOne(true,start,count,flags,user,sr0);
  if(memcmp(&ref,&fast,sizeof ref)){
    Serial.printf("FAIL case %u instruction %06o count %u flags %o pc %o vs %o trap %o vs %o\n",
                  cases,ref.ins,count,flags,ref.pc,fast.pc,ref.trap,fast.trap);
    for(;;)delay(100);
  }
}
static void checkNative(uint16_t *p,const uint16_t *program,unsigned bytes,bool user){
  memcpy(p,program,bytes);
  for(unsigned n=1;n<=32;n++){
    check(0,n,0317,user);
    if(slices!=1){
      Serial.printf("FAIL native instruction %06o at step %u\n",fallback,n);
      for(;;)delay(100);
    }
  }
}
void boardStart(){
  Serial.begin(115200);
  ram=new uint16_t[RAM_SIZE/2];
  startCPU();
  for(unsigned i=0;i<8;i++){
    mmu::write16(0772340+i*2,i*128);
    mmu::write16(0772300+i*2,077406);
    mmu::write16(0777640+i*2,1024+i*128);
    mmu::write16(0777600+i*2,077406);
  }
  for(unsigned user=0;user<2;user++){
    auto p=ram+user*32768;
    mmu::write16(user?0777660:0772360,2048);
    for(unsigned flags=0;flags<16;flags++){
      for(unsigned src=0;src<8;src++)for(unsigned dst=0;dst<8;dst++){
        p[0]=0010000|(src<<6)|dst;
        check(0,1,flags,user);
        p[0]|=0100000;
        check(0,1,flags,user);
        p[0]=0074000|(src<<6)|dst;
        check(0,1,flags,user);
      }
      for(unsigned high:{0u,128u})for(unsigned op=high?0:1;op<8;op++)
        for(unsigned dis=0;dis<256;dis++){
          p[32767]=((high+op)<<8)|dis;
          check(65534,1,flags,user);
        }
    }
    for(unsigned r=0;r<8;r++)for(unsigned off=0;off<64;off++){
      p[0]=0077000|(r<<6)|off;
      check(0,1,0317,user);
    }
    const unsigned arithmetic[]={2,3,4,5,6,14};
    for(unsigned op:arithmetic)for(unsigned src=0;src<7;src++)for(unsigned dst=0;dst<7;dst++){
      p[0]=(op<<12)|(src<<6)|dst;
      check(0,1,0317,user);
      p[0]=(op<<12)|(027<<6)|dst;
      p[1]=normal[src];
      check(0,1,0300,user);
    }
    // Include register aliasing, SP byte steps and odd byte addresses.
    const uint16_t even[]={64,66,68,70,72,74,76};
    const uint16_t odd[]={65,67,69,71,73,75,77};
    const unsigned modes[]={0,010,020,040,060};
    const uint16_t edges[]={0x7f,0x80,0xff,0xff7f,0xff80,0xff00,0xffff};
    // Branch on flags just produced by CMP or CMPB, including signed
    // overflow, unsigned borrow and equality in only the low byte.
    const uint16_t values[]={0,1,0x7f,0x80,0xff,0x100,0x7fff,0x8000,0xff80,0xffff};
    uint16_t regs[7]={};
    initial=regs;
    for(unsigned cmp:{0022700u,0122700u})for(auto src:values)for(auto dst:values){
      p[0]=cmp;p[1]=src;regs[0]=dst;
      check(0,1,0317,user);
      for(unsigned high:{0u,128u})for(unsigned op=high?0:1;op<8;op++){
        p[2]=((high+op)<<8)|1;
        check(0,2,0317,user);
        if(slices!=1){
          Serial.printf("FAIL native compare %06o branch %06o\n",cmp,p[2]);
          for(;;)delay(100);
        }
      }
    }
    // MUL uses the full signed product for NZC even when an odd register
    // keeps just the low word. R6 and R7 can write PC and must leave the loop.
    for(unsigned r=0;r<7;r++)for(auto src:values)for(auto dst:values){
      p[0]=0070027|(r<<6);p[1]=src;
      regs[r]=dst;
      check(0,1,0317,user);
    }
    for(auto hi:values)for(auto lo:values)for(auto divisor:values){
      p[0]=0071027;p[1]=divisor;
      regs[0]=hi;regs[1]=lo;
      check(0,1,0317,user);
    }
    initial=normal;
    p[0]=0070727;p[1]=3;
    check(0,1,0317,user);
    for(unsigned r=0;r<6;r++)for(unsigned s=0;s<7;s++){
      p[0]=0070000|(r<<6)|s;
      check(0,1,0300,user);
      p[0]=0071000|(r<<6)|s;
      check(0,1,0317,user);
    }
    for(unsigned pair=0;pair<2;pair++)for(unsigned r=0;r<7;r++){
      for(unsigned n=0;n<64;n++){
        p[0]=(pair?0073000:0072000)|(r<<6)|027;
        p[1]=0xffc0|n;
        initial=normal;
        check(0,1,0317,user);
        initial=edges;
        check(0,1,0300,user);
      }
      for(unsigned src=0;src<7;src++){
        p[0]=(pair?0073000:0072000)|(r<<6)|src;
        check(0,1,0317,user);
      }
    }
    const unsigned single[]={003,050,051,052,053,054,055,056,057,060,061,062,063,
                             01050,01051,01052,01053,01054,01055,01056,01057,
                             01060,01061,01062,01063};
    for(unsigned op:single)for(unsigned r=0;r<7;r++)for(unsigned c=0;c<2;c++){
      p[0]=(op<<6)|r;
      initial=normal;
      check(0,1,0316|c,user);
      initial=edges;
      check(0,1,0300|c,user);
      for(unsigned m:modes){
        p[0]=(op<<6)|m|r;
        p[1]=2;
        initial=even;
        check(0,1,0316|c,user);
        initial=odd;
        check(0,1,0300|c,user);
      }
    }
    // Both operands may change the same register. Include literal and
    // PC-relative operands as well as a fault after the source has changed.
    const unsigned args[]={0,1,010,011,020,026,027,040,046,060,067};
    const unsigned binary[]={2,3,4,5,6,10,11,14};
    for(unsigned op:binary)for(unsigned s:args)for(unsigned d:args){
      if(d==027 && op!=2 && op!=10)continue;
      p[0]=(op<<12)|(s<<6)|d;
      p[1]=s==067?60:2;
      p[2]=2;
      if(d==067)p[s>=060 || s==027 ? 2 : 1]=60;
      initial=even;
      check(0,1,0317,user);
      protection=077402;
      check(0,1,0300,user);
      protection=077406;
      initial=odd;
      check(0,1,0300,user);
    }
    for(unsigned dst:args)for(unsigned r=0;r<=8;r++){
      if(dst<010)continue;
      p[0]=(r==8?0000100:0004000|(r<<6))|dst;
      p[1]=2;
      initial=even;
      check(0,1,0317,user);
      protection=077402;
      check(0,1,0300,user);
      protection=077406;
      initial=odd;
      check(0,1,0300,user);
    }
    for(unsigned b=0;b<2;b++)for(unsigned sm:modes)for(unsigned dm:modes)
      for(unsigned s=0;s<7;s++)for(unsigned d=0;d<7;d++){
        p[0]=(b?0110000:0010000)|((sm+s)<<6)|(dm+d);
        p[1]=p[2]=2;
        initial=even;
        check(0,1,0317,user);
        initial=odd;
        check(0,1,0300,user);
      }
    // Let the source succeed at the end of a 64-byte page. A fault on
    // the second update must replay both steps exactly once, even on R0.
    const uint16_t boundary[]={62,64,68,70,72,74,76};
    initial=boundary;
    protection=000006;
    for(unsigned dest:{020u,021u,030u,041u,042u,050u}){
      p[0]=0012000|dest;
      check(0,1,0317,user);
      p[0]=0112000|dest;
      check(0,1,0317,user);
    }
    protection=077406;
    initial=even;
    for(unsigned flags=0;flags<16;flags++){
      for(unsigned op=0230;op<0300;op++){
        p[0]=op;
        check(0,1,0160|flags,user);
      }
      for(unsigned d:{0u,6u,010u,020u,046u,060u}){
        p[0]=006700|d;p[1]=2;
        check(0,1,0340|flags,user);
        protection=077402;
        check(0,1,flags,user);
        protection=077406;
      }
    }
    const uint16_t status[]={0000241,0000261,0000277,0006702,0000257,0006746,0000777};
    checkNative(p,status,sizeof status,user);
    mmu::write16(user?0777676:0772376,0177600);
    ioProtection=077406;
    // MOV PS,-(SP), BIS #0340,PS, MOV (SP)+,PS. Each displacement
    // is relative to the PC after fetching its own extension.
    const uint16_t save[]={0016746,0177772,0052767,0340,0177764,
                           0012667,0177760,0116700,0177754,0000777};
    if(!user){
      checkNative(p,save,sizeof save,user);
      const uint16_t priorities[]={0000237,0000230,0000234,0000777};
      checkNative(p,priorities,sizeof priorities,user);
    }
    memcpy(p,save,sizeof save);
    for(unsigned prot:{077406u,077402u,076406u}){
      ioProtection=prot;
      for(unsigned n=1;n<=4;n++)check(0,n,0317,user);
    }
    ioProtection=077406;
    p[0]=0012767;p[2]=0177770; // MOV #mode,PS
    for(unsigned mode:{0u,030000u,0140000u,0170000u}){
      p[1]=mode;
      check(0,1,0317,user);
    }
    ioProtection=0;
    mmu::write16(user?0777620+016:0772320+016,0);
    p[0]=0016702;p[1]=60; // indexed relative to the advanced PC
    check(0,1,0317,user);
    p[0]=0112667;         // MOVB (SP)+,X(PC)
    check(0,1,0317,user);
    p[0]=0012037;p[1]=72; // absolute destination after (R0)+
    check(0,1,0317,user);
    protection=077402;
    p[0]=0012046;         // replay source autoincrement on write fault
    check(0,1,0317,user);
    p[0]=0114022;
    check(0,1,0317,user);
    protection=077406;
    // Every new family must run within one native slice. A C++ fallback
    // could otherwise pass a final-state comparison by itself.
    const uint16_t bootLoop[]={
      0132714,0xff80,0070127,0x8000,0021765,2, // (PC) reads the index word
      0070202,0132724,0xff00,0132714,0x80,
      0021703,0012737,72,64,0021770,0,0000777
    };
    checkNative(p,bootLoop,sizeof bootLoop,user);
    const uint16_t xors[]={0074102,0074202,0074600,0074306,0000777};
    checkNative(p,xors,sizeof xors,user);
    // A data fault must roll PC back to the shared index word for replay.
    p[0]=0021765;p[1]=1;
    check(0,1,0317,user);
    const uint16_t code[]={
      0012701,2,0010146,0012602, // immediate, push and pop
      0012023,0016004,2,0112005, // memory copy, indexed load and MOVB
      0062701,1,0160201,0022701,1, // ADD, SUB and CMP
      0002000,0002400,0003000,0003400,0077100,0000777
    };
    checkNative(p,code,sizeof code,user);
    const uint16_t calls[]={
      0004767,4,0000137,12, // JSR PC,4(PC) and JMP @#12
      0005201,0000207,      // INC R1 and RTS PC
      0004737,18,0000777,   // JSR PC,@#18 and BR .
      0005301,0000207
    };
    checkNative(p,calls,sizeof calls,user);
    const uint16_t links[]={
      0012714,12,0004574,0,0000174,0, // JSR R5,@0(R4), then JMP @0(R4)
      0000303,0000311,0071027,23,0071003,
      0012714,28,0000205,0000777 // redirect the jump, RTS R5
    };
    checkNative(p,links,sizeof links,user);
    for(unsigned r=0;r<8;r++){
      p[0]=0000200|r;
      initial=even;
      check(0,1,0317,user);
      initial=odd;
      check(0,1,0300,user);
    }
    initial=even;
    const uint16_t data[]={
      0012760,69,4,0117004,4, // MOV #69,4(R0) and MOVB @4(R0),R4
      0005010,0005260,2,0005510,0005310,0005710,
      0105011,0105211,0105511,0105311,0105711,
      0066005,2,0062760,1,2,0022760,1,2,0020127,1,
      0121011,0032710,1,0101000,0101400,0103400,0000777
    };
    checkNative(p,data,sizeof data,user);
    const uint16_t unary[]={0005101,0005402,0005603,0105110,0105414,0105615,0000777};
    checkNative(p,unary,sizeof unary,user);
    const uint16_t shifts[]={
      0006001,0006101,0006201,0006301,0106010,0106110,0106210,0106310,
      0072227,5,0073227,62,0072001,0073201,0000777
    };
    checkNative(p,shifts,sizeof shifts,user);
    const uint16_t indirect[]={
      0012737,72,64,0012737,73,66, // pointers at (R0) and (R1)
      0113031,0115051,0110071,0,0113702,73,0000777
    };
    checkNative(p,indirect,sizeof indirect,user);
    // Both spaces use virtual page 1, backed by distinct physical pages.
    const uint16_t transfers[]={8256,8258,8260,8262,72,74,76};
    initial=transfers;
    for(unsigned prev=0;prev<2;prev++){
      previousUser=prev;
      const uint16_t moves[]={0006520,0006621,0106520,0106621,
                              0006512,0106612,0106513,0006613,0000777};
      previousProtection=077406;
      checkNative(p,moves,sizeof moves,user);
      for(unsigned op:{0006500u,0006600u,0106500u,0106600u})
        for(unsigned dest:{010u,020u,021u})for(unsigned fault=0;fault<4;fault++){
          protection=fault==1?077402:077406;
          previousProtection=fault==2?077402:fault==3?0:077406;
          p[0]=op|dest;
          check(0,1,0317,user);
        }
      protection=077406;
      mmu::write16(prev?0777642:0772342,128+prev*1024);
      mmu::write16(prev?0777602:0772302,077406);
    }
    previousUser=false;
    previousProtection=0;
    initial=normal;
    // Stop at each possible slice boundary inside a MOV/MOV/BR loop.
    p[0]=0010102;p[1]=0010203;p[2]=0000775;
    for(unsigned k=1;k<=512;k++)check(0,k,k&15,user);
    p[0]=0012700;p[1]=0100;p[2]=0012001;p[3]=0010102;
    check(0,3,0317,user);
    p[2]=0010110; // MOV R1,(R0) must mark the data page modified.
    check(0,3,0317,user);
    // Crossing a page, first mapped and then faulting on the same fetch.
    p[4095]=0010304;p[4096]=0010405;p[4097]=005200;
    check(8190,3,0317,user);
    // A cached translation must not follow the old physical page across
    // a virtual boundary, even when it is the extension word that crosses.
    mmu::write16(user?0777642:0772342,3*128+user*1024);
    p[12288]=0005200;p[12289]=0000777;
    check(8190,3,0317,user);
    p[4095]=0022702;
    check(8190,2,0317,user);
    initial=even;
    for(unsigned op:{0132714u,0070127u,0021765u}){
      p[4095]=op;p[12288]=2;
      check(8190,2,0317,user);
    }
    initial=normal;
    p[4095]=0010304;
    check(8191,1,0,user);
    check(8190,1,3,user,0100001);
    // Refill from a full page into a discontiguous 64-byte page.
    mmu::write16(user?0777602:0772302,000006);
    p[12288]=0010203;
    check(8190,3,0317,user);
    p[12288+31]=0010102;
    check(8254,2,0317,user);
    mmu::write16(user?0777602:0772302,0);
    for(unsigned op:{0132714u,0070127u,0021765u}){
      p[4095]=op;
      check(8190,1,0317,user);
    }
    // A fetch fault must retain the last completed instruction's bus state
    // and register delta, including when a register move cleared both.
    initial=even;
    p[4094]=0012001;p[4095]=0010246;
    check(8188,3,0317,user);
    p[4095]=0010203;
    check(8188,3,0317,user);
    initial=normal;
    p[4095]=0022703;
    check(8190,1,0,user);
    p[4095]=0010304;
    check(8190,2,3,user);
    check(8192,1,7,user);
    p[4095]=0000777;
    check(8190,512,0,user);
  }
  check(0,3,7,false,0);
  // An IRQ masked on entry must run before the opcode following SPL 0
  // or MOV (SP)+,PS. The stacked PC identifies the precise boundary.
  mmu::write16(0772320,077406);
  mmu::write16(0772336,077406);
  mmu::SR0=1;
  for(bool restore:{false,true}){
    using namespace cpu;
    auto d=ram+65536;
    const unsigned next=restore?4:2;
    ram[0]=restore?0012667:0000230;
    if(restore)ram[1]=0177772;
    ram[next/2]=0005200; // INC R0
    d[060/2]=64;d[060/2+1]=0340;
    ram[32]=0005201; // INC R1 in the handler
    d[37]=0;
    curuser=prevuser=false;
    PS=0340;
    R[0]=R[1]=R[7]=0;
    R[6]=restore?74:76;
    interrupt(060,4);
    cycleCPU(2,false);
    if(stopped || itab[0].vec || R[0] || R[1]!=1 || R[7]!=66 ||
       R[6]!=72 || d[36]!=next || d[37]){
      Serial.printf("FAIL pending interrupt after %06o\n",ram[0]);
      for(;;)delay(100);
    }
  }
  // The last RAM word below the 18-bit I/O alias must stay on the fast
  // path. Falling back to step() would also branch correctly, once per call.
  mmu::write16(0772340,07500);
  ram[0757776/2]=0000777; // BR .
  mmu::SR0=1;
  mmu::setSR3(0);
  cpu::curuser=false;
  cpu::R[7]=4094;
  bool completed=false;
  if(!setjmp(trapbuf))completed=cpu::run(512)==0 && cpu::R[7]==4094;
  if(!completed){
    Serial.println("FAIL partial-page instruction fetch");
    for(;;)delay(100);
  }
  // With 22-bit addressing the next word is RAM and can be fetched safely.
  ram[0757776/2]=0010102;
  ram[0760000/2]=0010203;
  check(4094,2,0317);
  Serial.printf("PASS %u Xtensa comparisons\n",cases);
}
