#if defined(ARDUINO_ARCH_ESP32) || defined(ESP_PLATFORM)
#include "machine.h"
#include "rk05.h"
#include "Packs.h"
#include "Link.h"
#include "cpu.h"
#ifdef ARDUINO_ARCH_ESP32
#include <Arduino.h>
#else
#include "native.h"
#include "esp_freertos_hooks.h"
#include "scope.h"
#include "tek4010.h"
#ifdef UNO11_WIFI
#include "ethernet.h"
#include "autoboot.h"
static AutoBoot autoboot;
uint32_t RAM_SIZE=288*1024;
#endif
#include <esp_cache.h>
#endif
#include <new>
#include <cstdio>
#include <cstdarg>
#include <atomic>
#include <esp_partition.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#undef PS // Xtensa register macro conflicts with cpu::PS.
#ifdef ARDUINO_ARCH_ESP32
static void startConsole(){
  pinMode(9,OUTPUT);digitalWrite(9,HIGH);
  pinMode(4,OUTPUT);digitalWrite(4,HIGH);
  Serial.begin(115200);
}
static bool connected(){return Serial;}
static int readConsole(){return Serial.available()?Serial.read():-1;}
static void writeConsole(const uint8_t* data,unsigned n){Serial.write(data,n);}
static void flushConsole(){if(Serial)Serial.flush();}
static void startPanel(){Serial1.begin(115200,SERIAL_8N1,6,5);}
static int readPanel(){return Serial1.available()?Serial1.read():-1;}
static bool writePanel(const uint8_t* data){
  return Serial1.availableForWrite()>=panel::N && Serial1.write(data,panel::N)==panel::N;
}
#endif
static void consolePrintf(const char* fmt,...){
  char buf[160];
  va_list args;
  va_start(args,fmt);
  int n=vsnprintf(buf,sizeof buf,fmt,args);
  va_end(args);
  if(n>0)writeConsole(reinterpret_cast<const uint8_t*>(buf),n<int(sizeof buf)?n:sizeof buf-1);
}
struct Flash {
  const esp_partition_t *packs;
  const void* mapped;
  // Packs never crosses an erase sector. Invalidate once on the first
  // read after a program or erase, including a failed operation.
  static constexpr unsigned sector=4096;
  uint32_t changed[Packs::bytes/sector/32];
  void invalidate(unsigned pos){
    unsigned i=pos/sector;
    changed[i/32]|=1u<<(i%32);
  }
  bool read(unsigned pos,void* data,unsigned len){
    unsigned i=pos/sector;
    uint32_t bit=1u<<(i%32);
    if(changed[i/32]&bit){
#ifndef ARDUINO_ARCH_ESP32
      auto base=static_cast<const uint8_t*>(mapped)+i*sector;
      if(esp_cache_msync(const_cast<uint8_t*>(base),sector,ESP_CACHE_MSYNC_FLAG_DIR_M2C)==ESP_OK)
        changed[i/32]&=~bit;
      else
#endif
        return esp_partition_read(packs,pos,data,len)==ESP_OK;
    }
    memcpy(data,static_cast<const uint8_t*>(mapped)+pos,len);
    return true;
  }
  bool erase(unsigned pos){
    invalidate(pos);
    return esp_partition_erase_range(packs,pos,sector)==ESP_OK;
  }
  bool write(unsigned pos,const void* data,unsigned len){
    invalidate(pos);
    return esp_partition_write(packs,pos,data,len)==ESP_OK;
  }
};
static Flash flash;
static Packs* store;
static SwapCache swapCache;
static bool regs,consolePending;
struct Frame {uint16_t rows[8];bool registers;};
static QueueHandle_t frames;
#ifndef ARDUINO_ARCH_ESP32
struct ScopeFrame { xy::Frame points; bool clear; };
static QueueHandle_t plots;
static std::atomic<unsigned> scans,plotCount,peakScan,peakPlot;
static std::atomic<bool> drawing;
static unsigned droppedStatus;

// Core 0's idle hook can immediately repeat a trace without forcing a
// one-tick pause for the idle watchdog. Never wait here for a new plot.
static bool displayPlot(){
  static ScopeFrame trace;
  static uint32_t updated,previous;
  bool active=drawing.load();
  uint32_t now=micros();
  if(xQueueReceive(plots,&trace,0)){
    if(trace.clear){
      drawing=false;
      return true;
    }
    if(!active){
      if(!xy::checkPulls()){xy::release();return true;}
      drawing=true;
      previous=now;
    }else if(now-updated>peakPlot.load()){
      peakPlot=now-updated;
    }
    updated=now;
    ++plotCount;
  }else if(!active){
    return true;
  }
  // Release the probe pins even if the guest was killed mid-frame.
  if(now-updated>1500000){
    drawing=false;
    return true;
  }
  xy::scanFrame(trace.points);
  now=micros();
  if(now-previous>peakScan.load())peakScan=now-previous;
  previous=now;
  ++scans;
  return false;
}
#endif
static std::atomic<uint32_t> sent,loaded,changes,waitFrames,readFrames,writeFrames;
static void checkPanel(bool registers){
  static panel::Decoder reply;
  static uint8_t previous[12];
  for(int c;(c=readPanel())>=0;){
    if(!reply.push(c))continue;
    ++loaded;
    const uint8_t *p=reply.b+2;
    if(memcmp(previous,p,sizeof previous))++changes;
    memcpy(previous,p,sizeof previous);
    if(!registers){
      // WAIT is bit 0 of row 0. Disk read/write are bits 3/2 of row 3.
      if(p[1]&0x10)++waitFrames;
      if(p[5]&8)++readFrames;
      if(p[5]&4)++writeFrames;
    }
  }
}
static void panelLoop(void*){
  // Install the UART interrupt on this core. Only the emulator core
  // touches guest registers and clears the panel event latches.
  startPanel();
  Frame frame;
  for(;;){
    xQueueReceive(frames,&frame,portMAX_DELAY);
    checkPanel(frame.registers);
    uint8_t b[panel::N];
    panel::pack(frame.rows,b);
    if(writePanel(b))++sent;
  }
}
bool diskBlock(unsigned n,uint8_t *p,bool w,unsigned bytes){
  if(model44)return swapCache.io(*store,flash,n,p,w,bytes);
  return store->io(flash,n,p,w,bytes);
}
#ifndef ARDUINO_ARCH_ESP32
static QueueHandle_t jobs,results;
static void diskLoop(void*){
  for(;;){
    rk11::Request* job;
    xQueueReceive(jobs,&job,portMAX_DELAY);
    if(!job){store->prepare(flash);continue;}
    bool ok=job->execute();
    xQueueSend(results,&ok,portMAX_DELAY);
  }
}
void rk11::submit(Request& request){
  Request* job=&request;
  xQueueSend(jobs,&job,portMAX_DELAY);
}
bool rk11::result(bool& ok,bool wait){
  return xQueueReceive(results,&ok,wait?portMAX_DELAY:0)==pdTRUE;
}
#endif
static uint8_t output[64];
static unsigned pending;
static void sendOutput(){
  if(!pending)return;
#ifndef ARDUINO_ARCH_ESP32
  // The host may have closed its terminal while the USB cable still powers
  // the board. A full status queue must not stall the PDP-11's clock.
  if(drawing.load()){
    if(!usb_serial_jtag_write_bytes(output,pending,0))++droppedStatus;
    pending=0;
    return;
  }
#endif
  writeConsole(output,pending);
  consolePending=true;
  pending=0;
}
static void consoleByte(uint8_t c){
  if(!c || c==127)return;
#ifdef UNO11_WIFI
  autoboot.observe(c);
#endif
  output[pending++]=c;
  if(pending==sizeof output)sendOutput();
}
void outputByte(uint8_t c){
#ifdef ARDUINO_ARCH_ESP32
  consoleByte(c);
#else
  static Tek4010 terminal;
  terminal.put(c,consoleByte,[](const Tek4010::Plot &plot){
    ScopeFrame frame{};
    frame.clear=!plot.count;
    if(!frame.clear)plot.render(frame.points);
    xQueueOverwrite(plots,&frame);
  });
#endif
}
int inputByte(){
  static uint32_t last;
  if(uint32_t(micros()-last)<(model44?1000u:4000u))return -1;
#ifdef UNO11_WIFI
  int next=autoboot.next();
  if(next>=0){last=micros();return next;}
#endif
  int c=readConsole();
  if(c<0)return -1;
  if(c==29){regs=!regs;return -1;} // Ctrl-]
  if(c==20){ // Ctrl-T: count frames echoed after matrix.loadFrame().
    sendOutput();
    consolePrintf("\r\npanel %s sent=%lu loaded=%lu changed=%lu wait=%lu heap=%lu min=%lu diskR=%lu diskW=%lu\r\n",
                  regs?"registers":"classic",sent.load(),loaded.load(),changes.load(),
                  waitFrames.load(),esp_get_free_heap_size(),esp_get_minimum_free_heap_size(),
                  readFrames.load(),writeFrames.load());
#ifndef ARDUINO_ARCH_ESP32
    consolePrintf("X-Y scans=%u plots=%u peak_us=%u plot_us=%u dropped=%u\r\n",
                  scans.load(),plotCount.load(),peakScan.exchange(0),peakPlot.exchange(0),droppedStatus);
#endif
    consolePending=true;
    return -1;
  }
#ifdef UNO11_WIFI
  autoboot.cancel();
#endif
  last=micros();return c;
}
void reportFault(){
  sendOutput();
  consolePrintf("\r\nHALT PC=%06o IR=%06o PS=%06o\r\n",cpu::PC,ir,cpu::PS);
  consolePending=true;
}
static void fail(const char* reason){
  for(;;){consolePrintf("%s\r\n",reason);delay(2000);}
}
void boardStart(){
  ram=(uint16_t*)heap_caps_malloc(RAM_SIZE,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
  startConsole();
  bsd=true;
  flash.packs=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_ANY,"rkpacks");
  if(!ram){
    consolePrintf("Largest RAM block: %u bytes\n",heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
    fail("Cannot allocate guest RAM");
  }
  if(!flash.packs || flash.packs->size!=Packs::bytes)fail("Check partition table");
  // Keeping the RK map out of static RAM leaves a larger contiguous guest block.
  store=new(std::nothrow) Packs;
  if(!store)fail("Cannot allocate RK pack map");
  esp_partition_mmap_handle_t mapping;
  if(esp_partition_mmap(flash.packs,0,Packs::bytes,ESP_PARTITION_MMAP_DATA,&flash.mapped,&mapping)!=ESP_OK)
    fail("Cannot map RK packs");
  if(!store->mount(flash))fail("Check RK pack map");
  if(model44)for(auto& page:swapCache.data){
    page=(uint8_t*)heap_caps_malloc(SwapCache::page,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    if(!page)fail("Cannot allocate swap cache");
  }
  frames=xQueueCreate(1,sizeof(Frame));
#ifdef ARDUINO_ARCH_ESP32
  constexpr int panelCore=0;
#else
  constexpr int panelCore=1;
  jobs=xQueueCreate(1,sizeof(rk11::Request*));
  results=xQueueCreate(1,sizeof(bool));
  plots=xQueueCreate(1,sizeof(ScopeFrame));
  if(!plots || esp_register_freertos_idle_hook_for_cpu(displayPlot,0)!=ESP_OK)
    fail("Cannot start scope");
  if(!jobs || !results || xTaskCreatePinnedToCore(diskLoop,"rk05",4096,nullptr,2,nullptr,0)!=pdPASS)
    fail("Cannot start disk worker");
#endif
  if(!frames || xTaskCreatePinnedToCore(panelLoop,"panel",2304,nullptr,1,nullptr,panelCore)!=pdPASS)
    fail("Cannot start panel");
  // Wait briefly for a USB terminal. The second-stage loader waits for a kernel name.
  for(int i=0;i<100 && !connected();i++)delay(10);
  consolePrintf("\r\nR4 PDP-11/%d",model44?44:40);
#ifdef UNO11_WIFI
  bool saved=ethernet::loadProfile();
  consolePrintf("\r\n[W] Set Wi-Fi  [Enter] Offline  [M] Manual%s\r\n",
                saved?"  [S] Saved Wi-Fi  [T] Telnet clients  [F] Forget":"");
  int key=-1;
  for(int seconds=5;seconds && key<0;--seconds){
    consolePrintf("\rBooting %s in %d s... ",saved?"saved Wi-Fi":"offline",seconds);
    flushConsole();
    uint32_t start=micros();
    while(micros()-start<1000000){
      int c=readConsole();
      if(c>='a' && c<='z')c-='a'-'A';
      if(c=='W'||c=='M'||c=='\r'||c=='\n'||(saved && (c=='S'||c=='T'||c=='F'))){
        key=c;
        break;
      }
      delay(10);
    }
  }
  if(key=='F'){
    consolePrintf("\r\nPress F again to forget saved Wi-Fi: ");
    flushConsole();
    int c;
    while((c=readConsole())<0)delay(10);
    if(c=='f'||c=='F')consolePrintf(ethernet::forget()?" Forgotten.":" Could not forget.");
  }
  bool online=false;
  if(key=='W'||(saved && (key<0 || key=='S' || key=='T'))){
    // Reserve guest RAM first, then release the tail for Wi-Fi before boot.
    RAM_SIZE=wifiRAM;
    ram=(uint16_t*)heap_caps_realloc(ram,RAM_SIZE,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    if(!ram)fail("Cannot resize guest RAM");
    online=ethernet::setup(key=='W',key=='T');
    if(!online)consolePrintf("\r\nWi-Fi failed. Booting offline.");
  }
  consolePrintf("\r\n%s   %u KiB   2.9BSD%s\r\n",online?"Wi-Fi":"Offline",
                unsigned(RAM_SIZE/1024),key=='M'?"   manual boot":"");
  flushConsole();
  while(readConsole()>=0){}
  if(key!='M')autoboot.start();
#else
  consolePrintf("   %u KiB   2.9BSD   type rk(0,0)rkunix then Return\r\n",unsigned(RAM_SIZE/1024));
#endif
  startCPU();
}
void boardLoop(){
  static uint32_t clk=micros(), frame=clk, slice=clk, busy=clk;
  uint32_t now=micros();
  bool tick=now-clk>=16667;
  if(tick)clk=(now-clk>100000)?now:clk+16667;
  cycleCPU(512,tick);
  if(rebootRequested){
    sendOutput();
    flushConsole();
    esp_restart();
  }
  if(!waiting)busy=now;
  if(now-frame>=33333){
    Frame snapshot;
    snapshot.registers=regs;
    panelRows(snapshot.rows,regs);
    xQueueOverwrite(frames,&snapshot);
    if(waiting && !rk11::busy() && now-busy>=150000){
#ifdef ARDUINO_ARCH_ESP32
      store->prepare(flash);
#else
      // Only the disk worker can inspect or erase spare sectors.
      rk11::Request* prepare=nullptr;
      xQueueSend(jobs,&prepare,0);
#endif
    }
    frame=now;
  }
  if(waiting||stopped||now-slice>=50000){
    // Kick any trailing USB bytes before the guest waits for input.
    sendOutput();
    if(consolePending){flushConsole();consolePending=false;}
    slice=now;
#ifndef ARDUINO_ARCH_ESP32
    if(waiting && rk11::busy()){
      // Wake on completion without consuming the result outside rk11::poll.
      bool ok;
      xQueuePeek(results,&ok,1);
      return;
    }
#endif
    delay(1);
  }
}
#endif
