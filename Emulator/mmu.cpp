#include "avr11.h"
#include "cpu.h"
#include "mmu.h"

namespace mmu {

Page pages[model44 ? 32 : 16];
uint16_t SR0, SR1, SR2, SR3;
static uint32_t map[model44 ? 32 : 1];

uint32_t dma(uint32_t addr) {
  addr &= 0777777;
  if (model44 && (SR3 & 040))
    return (map[addr >> 13] + (addr & 017777)) & 017777777;
  return addr;
}

uint32_t decode(uint16_t a, bool w, bool user, bool data) {
  uint32_t pa=a;
  if (SR0 & 1) {
    bool separate=model44 && data && (SR3 & (user ? 1 : 4));
    Page &p=pages[(a>>13) + (user ? 8 : 0) + (separate ? 16 : 0)];
    unsigned block=(a>>6)&0177, len=(p.pdr>>8)&0177;
    uint16_t fault=0;
    if (!(p.pdr & 2)) fault=0100000;
    else if ((p.pdr & 8) ? block < len : block > len) fault=040000;
    else if (w && (p.pdr & 6)==2) fault=020000;
    if (fault) {
      if (!model44 || !(SR0 & 0160000)) {
        SR0=fault | 1 | ((a>>12)&016) | (user ? 0140 : 0) | (separate ? 020 : 0);
        SR2=cpu::PC;
      }
      longjmp(trapbuf, INTFAULT);
    }
    if (w) p.pdr |= 0100;
    pa=(uint32_t(p.par)<<6)+(a&017777);
    if (model44 && (SR3&020)) return pa & 017777777;
    pa &= 0777777;
  } else if (a>=0160000) pa+=0600000;
  return pa>=0760000 ? IOBASE+(pa&017777) : pa;
}

static Page &mapping(uint32_t a) {
  bool user=(a&0777700)==0777600;
  if (!user && (a&0777700)!=0772300) longjmp(trapbuf,INTBUS);
  if (!model44 && (a&020)) longjmp(trapbuf,INTBUS);
  Page &p=pages[((a&016)>>1)+(user?8:0)+(a&020)];
  return p;
}

uint16_t read16(uint32_t a) {
  if (model44 && (a&0777600)==0770200)
    return map[(a&0177)>>2] >> ((a&2)*8);
  Page &p=mapping(a);
  return (a&040) ? p.par : p.pdr;
}

static void cache(Page &p,unsigned page) {
  // Cache only ordinary RAM mappings. Wrapping pages, I/O and faults
  // always use decode(), which also records fault state.
  unsigned base=uint32_t(p.par)<<6;
  unsigned limit=((p.pdr>>8)&0177)<<6;
  p.first=(p.pdr&8) ? limit : 0;
  p.length=(p.pdr&8) ? 8192-limit : limit+64;
  // A partial page can still have a valid low range below the I/O alias.
  unsigned end=model44 && !(SR3&020) ? 0760000 : RAM_SIZE;
  unsigned first=base+p.first;
  if(!(p.pdr&2) || first>=end)p.length=0;
  else if(first+p.length>end)p.length=end-first;
  // A full virtual range also rejects jumps off a cached instruction page.
  p.first+=page;
  p.bias=base-page;
}

void setSR3(uint16_t value) {
  bool remap=(SR3^value)&020;
  SR3=value&065;
  // Only 18-bit mode aliases the last 8 KiB of RAM to the I/O page.
  if(remap)for(unsigned i=0;i<sizeof pages/sizeof *pages;i++)
    cache(pages[i],(i&7)<<13);
}

void write16(uint32_t a,uint16_t v) {
  if (model44 && (a&0777600)==0770200) {
    auto &m=map[(a&0177)>>2];
    if (a&2) m=(m&65535)|(uint32_t(v&077)<<16);
    else m=(m&017600000)|(v&0177776);
    return;
  }
  Page &p=mapping(a);
  if(a&040)p.par=v;
  else p.pdr=v;
  cache(p,(a&016)<<12);
}
}
