// On the 11/44 the assembly loop handles common instructions. Keep the
// C++ fallback at the board's default -Os so both callers share its decoder.
#if defined(ARDUINO_ARCH_ESP32) && !defined(UNO11_44)
#pragma GCC optimize ("O3")
#endif
#include "avr11.h"
#include "mmu.h"
#include "cons.h"
#include "unibus.h"
#include "cpu.h"

#include "bootrom.h"
#include "rk05.h"

pdp11::intr itab[ITABN];

namespace cpu {

// Register arithmetic wraps at 16 bits.
uint16_t R[8];

uint16_t	PS; // processor status
uint16_t	PC; // address of current instruction
uint16_t   KSP, USP; // kernel and user stack pointer
uint16_t LKS;
bool curuser, prevuser;

void reset(void) {
  LKS = 1 << 7;
  uint16_t i;
  for (i = 0; i < sizeof bootrom / sizeof *bootrom; i++) {
    unibus::write16(02000 + (i * 2), bootrom[i]);
  }
  R[7] = 02002;
  cons::clearterminal();
  rk11::reset();
}

// Keep operand tags outside the full 16-bit guest address space.
constexpr uint32_t REG=1u<<16, ISPACE=1u<<17;
static bool isReg(uint32_t a) {
  return a & REG;
}

static inline uint16_t read16(uint32_t a) {
  return unibus::read16(mmu::physical(a,false,curuser,!(a&ISPACE)));
}

static inline void write16(uint32_t a,uint16_t v) {
  unibus::write16(mmu::physical(a,true,curuser,!(a&ISPACE)),v);
}

static inline uint16_t memread16(uint32_t a) {
  return isReg(a) ? R[a&7] : read16(a);
}

static inline uint16_t memread(uint32_t a,uint8_t l) {
  if(l==2)return memread16(a);
  if(isReg(a))return R[a&7]&255;
  return unibus::read8(mmu::physical(a,false,curuser,!(a&ISPACE)));
}

static inline void memwrite16(uint32_t a,uint16_t v) {
  if(isReg(a))R[a&7]=v;
  else write16(a,v);
}

static inline void memwrite(uint32_t a,uint8_t l,uint16_t v) {
  if(l==2)return memwrite16(a,v);
  if(isReg(a))R[a&7]=(R[a&7]&0xff00)|(v&255);
  else unibus::write8(mmu::physical(a,true,curuser,!(a&ISPACE)),v);
}

static inline uint16_t fetch16() {
  const uint16_t val=read16(R[7]|ISPACE);
  R[7]+=2;
  return val;
}

static void push(const uint16_t v) {
  R[6] -= 2;
  write16(R[6], v);
}

static uint16_t pop() {
  const uint16_t val = read16(R[6]);
  R[6] += 2;
  return val;
}

static uint32_t aget(uint8_t v, uint8_t l) {
  if ((v & 070) == 000) {
    return REG | (v & 7);
  }
  if (((v & 7) >= 6) || (v & 010)) {
    l = 2;
  }
  uint16_t addr = 0;
  if (model44 && v==017) return R[7] | ISPACE;
  switch (v & 060) {
    case 000:
      v &= 7;
      addr = R[v & 7];
      break;
    case 020:
      addr = R[v & 7];
      R[v & 7] += l;
      if (model44) mmu::delta(v&7,l);
      if (model44 && v==027) return addr | ISPACE;
      if (model44 && v==037) return read16(addr|ISPACE);
      break;
    case 040:
      R[v & 7] -= l;
      if (model44) mmu::delta(v&7,-l);
      addr = R[v & 7];
      break;
    case 060:
      addr = fetch16();
      addr += R[v & 7];
      break;
  }
  if (v & 010) {
    addr = read16(addr);
  }
  return addr;
}

static void branch(int16_t o) {
  R[7] += int8_t(o) * 2;
}

void switchmode(const bool newm) {
  prevuser = curuser;
  curuser = newm;
  if (prevuser) {
    USP = R[6];
  }
  else {
    KSP = R[6];
  }
  if (curuser) {
    R[6] = USP;
  }
  else {
    R[6] = KSP;
  }
  PS &= 0007777;
  if (curuser) {
    PS |= (1 << 15) | (1 << 14);
  }
  if (prevuser) {
    PS |= (1 << 13) | (1 << 12);
  }
}

static void setZ(bool b) {
   if (b)
     PS |= FLAGZ;
}

static void MOV(const uint16_t instr) {
  uint8_t l = 2 - (instr >> 15);
  const uint8_t d = instr & 077;
  const uint8_t s = (instr & 07700) >> 6;
  const uint16_t msb = l == 2 ? 0x8000 : 0x80;
  uint16_t uval = memread(aget(s, l), l);
  const uint32_t da = aget(d, l);
  PS &= 0xFFF1;
  if (uval & msb) {
    PS |= FLAGN;
  }
  setZ(uval == 0);
  if ((isReg(da)) && (l == 1)) {
    l = 2;
    if (uval & msb) {
      uval |= 0xFF00;
    }
  }
  memwrite(da, l, uval);
}

static void CMP(uint16_t instr) {
  const uint8_t d = instr & 077;
  const uint8_t s = (instr & 07700) >> 6;
  const uint8_t l = 2 - (instr >> 15);
  const uint16_t msb = l == 2 ? 0x8000 : 0x80;
  const uint16_t max = l == 2 ? 0xFFFF : 0xff;
  uint16_t val1 = memread(aget(s, l), l);
  const uint32_t da = aget(d, l);
  uint16_t val2 = memread(da, l);
  const int32_t sval = (val1 - val2) & max;
  PS &= 0xFFF0;
  setZ(sval == 0);
  if (sval & msb) {
    PS |= FLAGN;
  }
  if (((val1 ^ val2)&msb) && (!((val2 ^ sval)&msb))) {
    PS |= FLAGV;
  }
  if (val1 < val2) {
    PS |= FLAGC;
  }
}

static void BIT(uint16_t instr) {
  const uint8_t d = instr & 077;
  const uint8_t s = (instr & 07700) >> 6;
  const uint8_t l = 2 - (instr >> 15);
  const uint16_t msb = l == 2 ? 0x8000 : 0x80;
  const uint16_t val1 = memread(aget(s, l), l);
  const uint32_t da = aget(d, l);
  const uint16_t val2 = memread(da, l);
  const uint16_t uval = val1 & val2;
  PS &= 0xFFF1;
  setZ(uval == 0);
  if (uval & msb) {
    PS |= FLAGN;
  }
}

static void BIC(uint16_t instr) {
  const uint8_t d = instr & 077;
  const uint8_t s = (instr & 07700) >> 6;
  const uint8_t l = 2 - (instr >> 15);
  const uint16_t msb = l == 2 ? 0x8000 : 0x80;
  const uint16_t max = l == 2 ? 0xFFFF : 0xff;
  const uint16_t val1 = memread(aget(s, l), l);
  const uint32_t da = aget(d, l);
  const uint16_t val2 = memread(da, l);
  const uint16_t uval = (max ^ val1) & val2;
  PS &= 0xFFF1;
  setZ(uval == 0);
  if (uval & msb) {
    PS |= FLAGN;
  }
  memwrite(da, l, uval);
}

static void BIS(uint16_t instr) {
  uint8_t d = instr & 077;
  uint8_t s = (instr & 07700) >> 6;
  uint8_t l = 2 - (instr >> 15);
  uint16_t msb = l == 2 ? 0x8000 : 0x80;
  uint16_t val1 = memread(aget(s, l), l);
  uint32_t da = aget(d, l);
  uint16_t val2 = memread(da, l);
  uint16_t uval = val1 | val2;
  PS &= 0xFFF1;
  setZ(uval == 0);
  if (uval & msb) {
    PS |= FLAGN;
  }
  memwrite(da, l, uval);
}

static void ADD(uint16_t instr) {
  uint8_t d = instr & 077;
  uint8_t s = (instr & 07700) >> 6;
  uint16_t val1 = memread16(aget(s, 2));
  uint32_t da = aget(d, 2);
  uint16_t val2 = memread16(da);
  uint16_t uval = (val1 + val2) & 0xFFFF;
  PS &= 0xFFF0;
  setZ(uval == 0);
  if (uval & 0x8000) {
    PS |= FLAGN;
  }
  if (!((val1 ^ val2) & 0x8000) && ((val2 ^ uval) & 0x8000)) {
    PS |= FLAGV;
  }
  if ((val1 + val2) > 0xFFFF) {
    PS |= FLAGC;
  }
  memwrite16(da, uval);
}

static void SUB(uint16_t instr) {
  uint8_t d = instr & 077;
  uint8_t s = (instr & 07700) >> 6;
  uint16_t val1 = memread16(aget(s, 2));
  uint32_t da = aget(d, 2);
  uint16_t val2 = memread16(da);
  uint16_t uval = (val2 - val1) & 0xFFFF;
  PS &= 0xFFF0;
  setZ(uval == 0);
  if (uval & 0x8000) {
    PS |= FLAGN;
  }
  if (((val1 ^ val2) & 0x8000) && ((val2 ^ uval) & 0x8000)) {
    PS |= FLAGV;
  }
  if (val1 > val2) {
    PS |= FLAGC;
  }
  memwrite16(da, uval);
}

static void JSR(uint16_t instr) {
  uint8_t d = instr & 077;
  uint8_t s = (instr & 07700) >> 6;
  uint8_t l = 2 - (instr >> 15);
  uint32_t uval = aget(d, l);
  if (isReg(uval)) {

    panic();
  }
  // A stack fault must let BSD undo the implicit push before retrying JSR.
  if (model44) mmu::delta(6,-2);
  push(R[s & 7]);
  R[s & 7] = R[7];
  R[7] = uval;
}

static void MUL(const uint16_t instr) {
  uint8_t d = instr & 077;
  uint8_t s = (instr & 07700) >> 6;
  int32_t val1 = R[s & 7];
  if (val1 & 0x8000) {
    val1 = -((0xFFFF ^ val1) + 1);
  }
  uint8_t l = 2 - (instr >> 15);
  uint32_t da = aget(d, l);
  int32_t val2 = memread16(da);
  if (val2 & 0x8000) {
    val2 = -((0xFFFF ^ val2) + 1);
  }
  int32_t sval = val1 * val2;
  R[s & 7] = sval >> 16;
  R[(s & 7) | 1] = sval & 0xFFFF;
  PS &= 0xFFF0;
  if (sval & 0x80000000) {
    PS |= FLAGN;
  }
  setZ((sval & 0xFFFFFFFF) == 0);
  if (sval < -32768 || sval > 32767) {
    PS |= FLAGC;
  }
}

static void DIV(uint16_t instr) {
  unsigned r=(instr>>6)&7;
  int32_t n=int32_t((uint32_t(R[r])<<16) | R[r|1]);
  int32_t d=int16_t(memread16(aget(instr&077,2)));
  PS &= ~15;
  if (!d) { PS |= FLAGV|FLAGC; return; }
  if (n==INT32_MIN && d==-1) { PS|=FLAGV; return; }
  int32_t q=n/d;
  if (q < -32768 || q>32767) { PS|=FLAGV; return; }
  R[r]=q; R[r|1]=n%d;
  if (q<0) PS|=FLAGN;
  setZ(q==0);
}
static void shiftEIS(uint16_t instr, bool pair) {
  unsigned r=(instr>>6)&7;
  uint32_t x=pair ? (uint32_t(R[r])<<16)|R[r|1] : R[r];
  uint32_t sign=pair ? 0x80000000u : 0x8000u;
  int n=memread16(aget(instr&077,2))&63;
  if(n>=32)n-=64;
  PS&=~15;
  bool carry=false;
  while(n<0){ carry=x&1; x=(x>>1)|(x&sign); ++n; }
  while(n>0){ carry=x&sign; x<<=1; if(bool(x&sign)!=carry)PS|=FLAGV; --n; }
  if(!pair)x&=65535;
  if(carry)PS|=FLAGC;
  if(x&sign)PS|=FLAGN;
  setZ(x==0);
  R[r]=pair ? x>>16 : x;
  if(pair)R[r|1]=x;
}
static void ASH(uint16_t i) {shiftEIS(i,false);}
static void ASHC(uint16_t i) {shiftEIS(i,true);}

static void XOR(uint16_t instr) {
  const uint8_t d = instr & 077;
  const uint8_t s = (instr & 07700) >> 6;
  const uint16_t val1 = R[s & 7];
  const uint32_t da = aget(d, 2);
  const uint16_t val2 = memread16(da);
  const uint16_t uval = val1 ^ val2;
  PS &= 0xFFF1;
  setZ(uval == 0);
  if (uval & 0x8000) {
    PS |= FLAGN;
  }
  memwrite16(da, uval);
}

static void SOB(const uint16_t instr) {
  const uint8_t s = (instr & 07700) >> 6;
  uint8_t o = instr & 0xFF;
  R[s & 7]--;
  if (R[s & 7]) {
    o &= 077;
    o <<= 1;
    R[7] -= o;
  }
}

static void CLR(uint16_t instr) {
  const uint8_t d = instr & 077;
  const uint8_t l = 2 - (instr >> 15);
  PS &= 0xFFF0;
  PS |= FLAGZ;
  memwrite(aget(d, l), l, 0);
}

static void COM(uint16_t instr) {
  uint8_t d = instr & 077;
  uint8_t l = 2 - (instr >> 15);
  uint16_t msb = l == 2 ? 0x8000 : 0x80;
  uint16_t max = l == 2 ? 0xFFFF : 0xff;
  uint32_t da = aget(d, l);
  uint16_t uval = memread(da, l) ^ max;
  PS &= 0xFFF0;
  PS |= FLAGC;
  if (uval & msb) {
    PS |= FLAGN;
  }
  setZ(uval == 0);
  memwrite(da, l, uval);
}

static void unary(uint16_t instr) {
  unsigned l=2-(instr>>15), m=l==2?65535:255, sign=(m+1)>>1;
  uint32_t da=aget(instr&077,l);
  unsigned x=memread(da,l), v=x;
  bool c=C(), overflow=false;
  switch ((instr>>6)&077) {
    case 052: v=x+1; overflow=x==sign-1; break;
    case 053: v=x-1; overflow=x==sign; break;
    case 054: v=-x; overflow=x==sign; c=x!=0; break;
    case 055: v=x+c; overflow=c && x==sign-1; c=c && x==m; break;
    case 056: v=x-c; overflow=c && x==sign; c=c && x==0; break;
  }
  v &= m;
  PS=(PS&~15) | ((v&sign)?8:0) | (v?0:4) | (overflow?2:0) | c;
  memwrite(da,l,v);
}

static void TST(uint16_t instr) {
  uint8_t d = instr & 077;
  uint8_t l = 2 - (instr >> 15);
  uint16_t msb = l == 2 ? 0x8000 : 0x80;
  uint16_t uval = memread(aget(d, l), l);
  PS &= 0xFFF0;
  if (uval & msb) {
    PS |= FLAGN;
  }
  setZ(uval == 0);
}

static void ROR(uint16_t instr) {
  uint8_t d = instr & 077;
  uint8_t l = 2 - (instr >> 15);
  int32_t max = l == 2 ? 0xFFFF : 0xff;
  uint32_t da = aget(d, l);
  int32_t sval = memread(da, l);
  if (PS & FLAGC) {
    sval |= max + 1;
  }
  PS &= 0xFFF0;
  if (sval & 1) {
    PS |= FLAGC;
  }
  // watch out for integer wrap around
  if (sval & (max + 1)) {
    PS |= FLAGN;
  }
  setZ((sval >> 1) == 0);
  if (N()!=C()) {
    PS |= FLAGV;
  }
  sval >>= 1;
  memwrite(da, l, sval);
}

static void ROL(uint16_t instr) {
  uint8_t d = instr & 077;
  uint8_t l = 2 - (instr >> 15);
  uint16_t msb = l == 2 ? 0x8000 : 0x80;
  int32_t max = l == 2 ? 0xFFFF : 0xff;
  uint32_t da = aget(d, l);
  int32_t sval = memread(da, l) << 1;
  if (PS & FLAGC) {
    sval |= 1;
  }
  PS &= 0xFFF0;
  if (sval & (max + 1)) {
    PS |= FLAGC;
  }
  if (sval & msb) {
    PS |= FLAGN;
  }
  setZ(!(sval & max));
  if ((sval ^ (sval >> 1))&msb) {
    PS |= FLAGV;
  }
  sval &= max;
  memwrite(da, l, sval);
}

static void ASR(uint16_t instr) {
  uint8_t d = instr & 077;
  uint8_t l = 2 - (instr >> 15);
  uint16_t msb = l == 2 ? 0x8000 : 0x80;
  uint32_t da = aget(d, l);
  uint16_t uval = memread(da, l);
  PS &= 0xFFF0;
  if (uval & 1) {
    PS |= FLAGC;
  }
  if (uval & msb) {
    PS |= FLAGN;
  }
  if (N()!=C()) {
    PS |= FLAGV;
  }
  uval = (uval & msb) | (uval >> 1);
  setZ(uval == 0);
  memwrite(da, l, uval);
}

static void ASL(uint16_t instr) {
  uint8_t d = instr & 077;
  uint8_t l = 2 - (instr >> 15);
  uint16_t msb = l == 2 ? 0x8000 : 0x80;
  uint16_t max = l == 2 ? 0xFFFF : 0xff;
  uint32_t da = aget(d, l);
  // TODO(dfc) doesn't need to be an sval
  int32_t sval = memread(da, l);
  PS &= 0xFFF0;
  if (sval & msb) {
    PS |= FLAGC;
  }
  if (sval & (msb >> 1)) {
    PS |= FLAGN;
  }
  if ((sval ^ (sval << 1))&msb) {
    PS |= FLAGV;
  }
  sval = (sval << 1) & max;
  setZ(sval == 0);
  memwrite(da, l, sval);
}

static void SXT(uint16_t instr) {
  uint8_t d = instr & 077;
  uint8_t l = 2 - (instr >> 15);
  uint16_t max = l == 2 ? 0xFFFF : 0xff;
  uint32_t da = aget(d, l);
  PS &= ~(FLAGZ|FLAGV);
  if (PS & FLAGN) {
    memwrite(da, l, max);
  }
  else {
    PS |= FLAGZ;
    memwrite(da, l, 0);
  }
}

static void JMP(uint16_t instr) {
  uint8_t d = instr & 077;
  uint32_t uval = aget(d, 2);
  if (isReg(uval)) {

    panic();
  }
  R[7] = uval;
}

static void SWAB(uint16_t instr) {
  uint8_t d = instr & 077;
  uint8_t l = 2 - (instr >> 15);
  uint32_t da = aget(d, l);
  uint16_t uval = memread(da, l);
  uval = ((uval >> 8) | (uval << 8)) & 0xFFFF;
  PS &= 0xFFF0;
  setZ((uval & 0xFF)==0);
  if (uval & 0x80) {
    PS |= FLAGN;
  }
  memwrite(da, l, uval);
}

static void MARK(uint16_t instr) {
  R[6] = R[7] + ((instr & 077) << 1);
  R[7] = R[5];
  R[5] = pop();
}

static void MFPI(uint16_t instr) {
  uint8_t d = instr & 077;
  uint32_t da = aget(d, 2);
  uint16_t uval;
  if (da == (REG | 6)) {
    // val = (curuser == prevuser) ? R[6] : (prevuser ? k.USP : KSP);
    if (curuser == prevuser) {
      uval = R[6];
    }
    else {
      if (prevuser) {
        uval = USP;
      }
      else {
        uval = KSP;
      }
    }
  }
  else if (isReg(da)) {

    panic();
  }
  else {
    uval = unibus::read16(mmu::physical(da, false, prevuser, (instr&0100000) || (curuser && prevuser)));
  }
  push(uval);
  PS &= 0xFFF1;
  setZ(uval == 0);
  if (uval & 0x8000) {
    PS |= FLAGN;
  }
}

static void MTPI(uint16_t instr) {
  uint8_t d = instr & 077;
  uint32_t da = aget(d, 2);
  uint16_t uval = pop();
  if (da == (REG | 6)) {
    if (curuser == prevuser) {
      R[6] = uval;
    }
    else {
      if (prevuser) {
        USP = uval;
      }
      else {
        KSP = uval;
      }
    }
  }
  else if (isReg(da)) {
    panic();
  }
  else {
    unibus::write16(mmu::physical(da, true, prevuser, instr&0100000), uval);
  }
  PS &= 0xFFF1;
  setZ(uval == 0);
  if (uval & 0x8000) {
    PS |= FLAGN;
  }
}

static void RTS(uint16_t instr) {
  uint8_t d = instr & 077;
  R[7] = R[d & 7];
  R[d & 7] = pop();
}

static void EMTX(uint16_t instr) {
  uint16_t uval;
  if ((instr & 0177400) == 0104000) {
    uval = 030;
  }
  else if ((instr & 0177400) == 0104400) {
    uval = 034;
  }
  else if (instr == 3) {
    uval = 014;
  }
  else {
    uval = 020;
  }
  trapat(uval);
}

static void RTT(uint16_t) {
  R[7] = pop();
  uint16_t uval = pop();
  if (curuser) {
    // User RTI/RTT restores T and NZVC while preserving mode and priority.
    uval = (PS & 0177740) | (uval & 037);
  }
  unibus::write16(IOBASE+017776, uval);
}

static void RESET(uint16_t) {
  if (curuser) {
    return;
  }
  cons::clearterminal();
  rk11::reset();
}

static void execute(uint16_t instr) {
  switch ((instr >> 12) & 007) {
    case 001: // MOV
      MOV(instr);
      return;
    case 002: // CMP
      CMP(instr);
      return;
    case 003: // BIT
      BIT(instr);
      return;
    case 004: // BIC
      BIC(instr);
      return;
    case 005: // BIS
      BIS(instr);
      return;
  }
  switch ((instr >> 12) & 017) {
    case 006: // ADD
      ADD(instr);
      return;
    case 016: // SUB
      SUB(instr);
      return;
  }
  switch (instr & 0177400) {
    case 0000400:
      branch(instr & 0xFF);
      return;
    case 0001000:
      if (!Z()) {
        branch(instr & 0xFF);
      }
      return;
    case 0001400:
      if (Z()) {
        branch(instr & 0xFF);
      }
      return;
    case 0002000:
      if (!(N() xor V())) {
        branch(instr & 0xFF);
      }
      return;
    case 0002400:
      if (N() xor V()) {
        branch(instr & 0xFF);
      }
      return;
    case 0003000:
      if ((!(N() xor V())) && (!Z())) {
        branch(instr & 0xFF);
      }
      return;
    case 0003400:
      if ((N() xor V()) || Z()) {
        branch(instr & 0xFF);
      }
      return;
    case 0100000:
      if (!N()) {
        branch(instr & 0xFF);
      }
      return;
    case 0100400:
      if (N()) {
        branch(instr & 0xFF);
      }
      return;
    case 0101000:
      if ((!C()) && (!Z())) {
        branch(instr & 0xFF);
      }
      return;
    case 0101400:
      if (C() || Z()) {
        branch(instr & 0xFF);
      }
      return;
    case 0102000:
      if (!V()) {
        branch(instr & 0xFF);
      }
      return;
    case 0102400:
      if (V()) {
        branch(instr & 0xFF);
      }
      return;
    case 0103000:
      if (!C()) {
        branch(instr & 0xFF);
      }
      return;
    case 0103400:
      if (C()) {
        branch(instr & 0xFF);
      }
      return;
  }
  switch ((instr >> 9) & 0177) {
    case 0004: // JSR
      JSR(instr);
      return;
    case 0070: // MUL
      MUL(instr);
      return;
    case 0071: // DIV
      DIV(instr);
      return;
    case 0072: // ASH
      ASH(instr);
      return;
    case 0073: // ASHC
      ASHC(instr);
      return;
    case 0074: // XOR
      XOR(instr);
      return;
    case 0077: // SOB
      SOB(instr);
      return;
  }
  switch ((instr >> 6) & 00777) {
    case 00050: // CLR
      CLR(instr);
      return;
    case 00051: // COM
      COM(instr);
      return;
    case 00052: // INC
      unary(instr);
      return;
    case 00053: // DEC
      unary(instr);
      return;
    case 00054: // NEG
      unary(instr);
      return;
    case 00055: // ADC
      unary(instr);
      return;
    case 00056: // SBC
      unary(instr);
      return;
    case 00057: // TST
      TST(instr);
      return;
    case 00060: // ROR
      ROR(instr);
      return;
    case 00061: // ROL
      ROL(instr);
      return;
    case 00062: // ASR
      ASR(instr);
      return;
    case 00063: // ASL
      ASL(instr);
      return;
    case 00067: // SXT
      SXT(instr);
      return;
  }
  switch (instr & 0177700) {
    case 0000100: // JMP
      JMP(instr);
      return;
    case 0000300: // SWAB
      SWAB(instr);
      return;
    case 0006400: // MARK
      MARK(instr);
      return;
    case 0106500: // MFPD
    case 0006500: // MFPI
      MFPI(instr);
      return;
    case 0106600: // MTPD
    case 0006600: // MTPI
      MTPI(instr);
      return;
  }
  if ((instr & 0177770) == 0000200) { // RTS
    RTS(instr);
    return;
  }

  if (((instr & 0177000) == 0104000) || (instr == 3) || (instr == 4)) { // EMT TRAP IOT BPT
    EMTX(instr);
    return;
  }
  if ((instr & 0177740) == 0240) { // CL?, SE?
    if (instr & 020) {
      PS |= instr & 017;
    }
    else {
      PS &= ~(instr & 017);
    }
    return;
  }
  if (model44 && (instr&0177770)==0230) {
    if (!curuser) PS=(PS&~0340)|((instr&7)<<5);
    return;
  }
  if (model44 && instr==7) {R[0]=(R[0]&0177400)|1;return;}
  switch (instr) {
    case 00: // HALT
      if (curuser) {
        break;
      }

      panic();
    case 01: // WAIT
      if (curuser) {
        break;
      }
      waiting=true; return;
    case 02: // RTI

    case 06: // RTT
      RTT(instr);
      return;
    case 05: // RESET
      RESET(instr);
      return;
  }

  longjmp(trapbuf, INTINVAL);
}

static inline uint16_t fetch() {
  PC = R[7];
  if (model44 && !(mmu::SR0 & 0160000)) {mmu::SR1=0;mmu::SR2=PC;}
  ir = read16(PC|ISPACE);
  R[7] += 2;
  return ir;
}

void step() {
  execute(fetch());
}

#if defined(__XTENSA__) && defined(UNO11_44)
#include "xtensa.h"
#endif

void trapat(uint16_t vec) { // , msg string) {
  if (vec & 1) {

    panic();
  }

  uint16_t prev = PS;
  switchmode(false);
  push(prev);
  push(R[7]);

  R[7] = read16(vec);
  PS = read16(vec + 2);
  if (prevuser) {
    PS |= (1 << 13) | (1 << 12);
  }
}

void interrupt(uint8_t vec, uint8_t pri) {
  if (vec & 1) {

    panic();
  }
  for(unsigned i=0;i<ITABN;i++) if(itab[i].vec==vec) return;
  unsigned i=0;
  while(i<ITABN && itab[i].vec && (itab[i].pri>pri || (itab[i].pri==pri && itab[i].vec<vec))) ++i;
  if(i==ITABN || itab[ITABN-1].vec) panic();
  for(unsigned j=ITABN-1;j>i;--j) itab[j]=itab[j-1];
  itab[i]={vec,pri};
}

void handleinterrupt() {
  uint8_t vec=itab[0].vec;
  for(unsigned i=1;i<ITABN;++i) itab[i-1]=itab[i];
  itab[ITABN-1]={0,0};
  waiting=false; events|=EV_IRQ;
  trapat(vec);
}
}
