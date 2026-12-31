#include "avr11.h"
#include "cpu.h"
#include "cons.h"
#include "mmu.h"
#include "unibus.h"
#include "rk05.h"
#if defined(UNO11_NET_TEST) || defined(UNO11_WIFI)
#include "ethernet.h"
#endif

namespace unibus {
static uint16_t cacheControl;

uint16_t read8(const uint32_t a) {
  if (a & 1) {
    return read16(a & ~1) >> 8;
  }
  return read16(a & ~1) & 0xFF;
}

void write8(const uint32_t a, const uint16_t v) {
  if (a < RAM_SIZE) {
    reinterpret_cast<uint8_t*>(ram)[a] = v;
    bus.addr=a; bus.data=v & 255; bus.wr=EV_WR;
    return;
  }
  if (a < IOBASE) longjmp(trapbuf, INTBUS);
  if (a & 1) {
    write16(a&~1, (read16(a&~1) & 0xFF) | (v & 0xFF) << 8);
  } else {
    write16(a&~1, (read16(a) & 0xFF00) | (v & 0xFF));
  }
}

void writeIO(uint32_t a, uint16_t v) {
  if (a & 1) {

  longjmp(trapbuf, INTBUS);
  }
  bus.addr=a; bus.data=v; bus.wr=EV_WR;
  if (a < IOBASE) longjmp(trapbuf, INTBUS);
  if (a > IOBASE+017777) longjmp(trapbuf, INTBUS);
  a=0760000|(a&017777);
  if (model44) {
    // Kernel-only power register used by the RK reboot syscall.
    if (a==0777520 && !cpu::curuser && (v==1 || v==2)){
      rebootRequested=v==1;
      panic();
    }
    if (a==0772516) {mmu::setSR3(v);return;}
    if (a==0777746) {cacheControl=v;return;}
    if (a==0777766 || a==0777774) return;
    if ((a&0777600)==0770200) return mmu::write16(a,v);
  }
#if defined(UNO11_NET_TEST) || defined(UNO11_WIFI)
  if (a < 0770000) return ethernet::write(a - 0760000, v);
#endif
  switch (a) {
    case 0777776:
      switch (v >> 14) {
        case 0:
          cpu::switchmode(false);
          break;
        case 3:
          cpu::switchmode(true);
          break;
        default:

          panic();
      }
      switch ((v >> 12) & 3) {
        case 0:
          cpu::prevuser = false;
          break;
        case 3:
          cpu::prevuser = true;
          break;
        default:

          panic();
      }
      cpu::PS = v;
      return;
    case 0777546:
      cpu::LKS = v;
      return;
    case 0777572:
      mmu::SR0 = v;
      return;
  }
  if ((a & 0777770) == 0777560) {
    cons::write16(a, v);
    return;
  }
  if ((a & 0777700) == 0777400) {
    rk11::write16(a, v);
    return;
  }
  if (((a & 0777600) == 0772200) || ((a & 0777600) == 0777600)) {
    mmu::write16(a, v);
    return;
  }

  longjmp(trapbuf, INTBUS);
}

static uint16_t readDevice(uint32_t a) {
  if (a & 1) {

    longjmp(trapbuf, INTBUS);
  }

#if defined(UNO11_NET_TEST) || defined(UNO11_WIFI)
  if (a < 0770000) return ethernet::read(a - 0760000);
#else
  // The shared 11/44 kernel polls the UE link and receive length even offline.
  if (model44 && (a==0763000 || a==0760004)) return 0;
#endif
  if (model44) {
    if (a==0772516) return mmu::SR3;
    if (a==0777574) return mmu::SR1;
    if (a==0777746) return cacheControl;
    if (a==0777760) return RAM_SIZE/64-1;
    if (a==0777762 || a==0777766 || a==0777774) return 0;
    if ((a&0777600)==0770200) return mmu::read16(a);
  }
  if (a == 0777546) {
    return cpu::LKS;
  }

  if (a == 0777570) {
    return 0173030;
  }

  if (a == 0777572) {
    return mmu::SR0;
  }

  if (a == 0777576) {
    return mmu::SR2;
  }

  if (a == 0777776) {
    return cpu::PS;
  }

  if ((a & 0777770) == 0777560) {
    return cons::read16(a);
  }

  if ((a & 0777760) == 0777400) {
    return rk11::read16(a);
  }

  if (((a & 0777600) == 0772200) || ((a & 0777600) == 0777600)) {
    return mmu::read16(a);
  }


  longjmp(trapbuf, INTBUS);
}


uint16_t readIO(uint32_t a) {
  if ((a & 1) || a>IOBASE+017777 || a < IOBASE) longjmp(trapbuf, INTBUS);
  bus.addr=a; bus.rd=EV_RD;
  bus.data = readDevice(0760000|(a&017777));
  return bus.data;
}
}
