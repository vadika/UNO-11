#include "ethernet.h"
#include "driver/usb_serial_jtag.h"
#include "esp_event.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_private/wifi.h"
#include "nvs_flash.h"
#include <atomic>
#include <cstring>

namespace ethernet {
static uint8_t mac[6],ip[4];
static struct {
  uint8_t ssid[32],password[64],client[4],subnet;
} profile;
static uint8_t tx[1514];
static uint16_t length;
static std::atomic<int> link;
static std::atomic<bool> ready;
static int64_t renewAt,rebindAt,expires;
static uint32_t xid;
static uint8_t server[4],serverMac[6];
static bool pending;

// Single Wi-Fi producer, single PDP consumer. The front frame stays
// unchanged across individual bus reads until the guest acknowledges it.
struct Frame {
  std::atomic<uint16_t> size;
  uint8_t bytes[1514];
};
static Frame frames[2];
static unsigned head,tail;
static unsigned rxLength;
static uint16_t word(const uint8_t* p){return (p[0]<<8)|p[1];}
static void put(uint8_t* p,unsigned v){p[0]=v>>8;p[1]=v;}

static bool allowed(const uint8_t* src){
  if(!profile.subnet)return !memcmp(src,profile.client,4);
  return src[3]!=0 && src[3]!=255 && !memcmp(src,profile.client,3) &&
         !memcmp(src,ip,3) && src[3]!=ip[3];
}

static bool wanted(const uint8_t* p,unsigned n){
  if(n<42 || n>sizeof tx)return false;
  if(word(p+12)==0x806)
    return ready && !memcmp(p+38,ip,4);
  if(word(p+12)!=0x800 || p[14]!=0x45 || (word(p+20)&0x3fff))return false;
  if(p[23]==17)return word(p+34)==67 && word(p+36)==68 &&
                      (!ready || !memcmp(p+26,server,4));
  if(!ready)return false;
  return n>=54 && p[23]==6 && word(p+36)==23 && allowed(p+26) &&
         !memcmp(p+30,ip,4) && !memcmp(p,mac,6);
}
static esp_err_t receive(void* data,uint16_t n,void* token){
  Frame& f=frames[tail];
  if(!f.size && wanted(static_cast<uint8_t*>(data),n)){
    memcpy(f.bytes,data,n);
    f.size=n;
    tail^=1;
  }
  esp_wifi_internal_free_rx_buffer(token);
  return ESP_OK;
}
static void pop(){
  rxLength=0;
  if(frames[head].size){
    frames[head].size=0;
    head^=1;
  }
}
static void event(void*,esp_event_base_t,int32_t id,void*){
  if(id==WIFI_EVENT_STA_CONNECTED)link=1;
  if(id==WIFI_EVENT_STA_DISCONNECTED)link=-1;
}
static void prompt(const char* s){
  usb_serial_jtag_write_bytes(s,strlen(s),pdMS_TO_TICKS(100));
  usb_serial_jtag_wait_tx_done(pdMS_TO_TICKS(100));
}
bool loadProfile(){
  if(nvs_flash_init()!=ESP_OK){
    prompt("\r\nWi-Fi storage unavailable");
    return false;
  }
  nvs_handle_t h;
  if(nvs_open("uno11",NVS_READONLY,&h)!=ESP_OK)return false;
  // Original profiles ended after client[4] and allow a single host.
  profile.subnet=0;
  size_t size=sizeof profile;
  esp_err_t err=nvs_get_blob(h,"wifi",&profile,&size);
  nvs_close(h);
  return err==ESP_OK && (size==sizeof profile || size==sizeof profile-1) &&
         (profile.subnet==0 || (profile.subnet==1 && !profile.client[3])) && profile.ssid[0] &&
         strnlen((char*)profile.password,sizeof profile.password)>=8 &&
         !profile.password[63] && profile.client[0] && profile.client[0]<224;
}
static bool writeProfile(bool remove){
  nvs_handle_t h;
  if(nvs_open("uno11",NVS_READWRITE,&h)!=ESP_OK)return false;
  esp_err_t err=remove ? nvs_erase_key(h,"wifi") : nvs_set_blob(h,"wifi",&profile,sizeof profile);
  if(err==ESP_OK)err=nvs_commit(h);
  nvs_close(h);
  return err==ESP_OK;
}
bool forget(){
  memset(&profile,0,sizeof profile);
  return writeProfile(true);
}
static unsigned line(const char* label,uint8_t* dest,unsigned max){
  prompt(label);
  unsigned n=0;
  for(;;){
    uint8_t c;
    if(usb_serial_jtag_read_bytes(&c,1,portMAX_DELAY)!=1)continue;
    if(c=='\r'||c=='\n'){
      if(n)return n;
    }else if(c==8||c==127){
      if(n)dest[--n]=0;
    }else if(c>=32){
      if(n==max){
        do {
          usb_serial_jtag_read_bytes(&c,1,portMAX_DELAY);
        }while(c!='\r' && c!='\n');
        prompt("\r\nToo long. Start again: ");
        memset(dest,0,max);
        n=0;
      }else dest[n++]=c;
    }
  }
}
static bool peer(){
  uint8_t buf[19]={};
  line("\r\nAllowed Telnet client IPv4 or LAN x.y.z.0/24: ",buf,18);
  unsigned pos=0;
  for(unsigned i=0;i<4;i++){
    unsigned value=0,start=pos;
    while(buf[pos]>='0' && buf[pos]<='9'){
      value=value*10+buf[pos++]-'0';
      if(value>255)return false;
    }
    if(start==pos || (i<3 && buf[pos++]!='.'))return false;
    profile.client[i]=value;
  }
  profile.subnet=buf[pos]!=0;
  if(profile.subnet && (profile.client[3] || strcmp((char*)buf+pos,"/24")))return false;
  return profile.client[0] && profile.client[0]<224;
}

static void request(unsigned kind,bool renew){
  uint8_t* b=tx+42;
  memset(tx,0,342);
  memset(tx,255,6);
  memcpy(tx+6,mac,6);
  put(tx+12,0x800);
  tx[14]=0x45;
  put(tx+16,328);
  tx[22]=64;tx[23]=17;
  memset(tx+30,255,4);
  if(renew){
    memcpy(tx+26,ip,4);
    memcpy(b+12,ip,4);
    if(esp_timer_get_time()<rebindAt){
      memcpy(tx,serverMac,6);
      memcpy(tx+30,server,4);
    }
  }
  unsigned sum=0;
  for(int i=14;i<34;i+=2)sum+=word(tx+i);
  while(sum>>16)sum=(sum&65535)+(sum>>16);
  put(tx+24,~sum);
  put(tx+34,68);put(tx+36,67);put(tx+38,308);
  b[0]=1;b[1]=1;b[2]=6;
  memcpy(b+4,&xid,4);
  if(!renew)b[10]=128;
  memcpy(b+28,mac,6);
  memcpy(b+236,"\x63\x82\x53\x63",4);
  b[240]=53;b[241]=1;b[242]=kind;
  unsigned i=243;
  if(kind==3 && !renew){
    b[i++]=50;b[i++]=4;memcpy(b+i,ip,4);i+=4;
    b[i++]=54;b[i++]=4;memcpy(b+i,server,4);i+=4;
  }
  b[i]=255;
}

static bool reply(const Frame& f,unsigned kind){
  if(f.size<282)return false;
  auto r=f.bytes+42;
  int len=word(f.bytes+38)-8;
  if(len<240 || len>f.size-42 || r[0]!=2 || r[1]!=1 || r[2]!=6 ||
     memcmp(r+4,&xid,4) || memcmp(r+28,mac,6) || memcmp(r+236,"\x63\x82\x53\x63",4))return false;
  unsigned type=0;
  uint32_t lease=0,t1=0,t2=0;
  const uint8_t* from=nullptr;
  for(int j=240;j<len;){
    unsigned opt=r[j++];
    if(opt==255)break;
    if(!opt)continue;
    if(j==len)return false;
    int count=r[j++];
    if(j+count>len)return false;
    if(opt==53 && count==1)type=r[j];
    if(opt==54 && count==4)from=r+j;
    if(count==4){
      uint32_t v=(uint32_t(word(r+j))<<16)|word(r+j+2);
      if(opt==51)lease=v;
      if(opt==58)t1=v;
      if(opt==59)t2=v;
    }
    j+=count;
  }
  if(!from)return false;
  if(kind==1 && type==2 && r[16] && r[16]<224){
    memcpy(ip,r+16,4);
    memcpy(server,from,4);
    return true;
  }
  if(kind!=3 || memcmp(from,server,4))return false;
  if(type==6 && pending){
    expires=0;
    pending=false;
    return false;
  }
  if(type!=5 || memcmp(ip,r+16,4) || lease<=10)return false;
  if(!t2 || t2>=lease)t2=lease-lease/8;
  if(!t1 || t1>=t2)t1=lease/2;
  if(!t1)t1=1;
  memcpy(serverMac,f.bytes+6,6);
  int64_t now=esp_timer_get_time();
  renewAt=now+t1*1000000LL;
  rebindAt=now+t2*1000000LL;
  expires=now+lease*1000000LL;
  pending=false;
  return true;
}

static bool dhcp(){
  xid=esp_random();
  for(unsigned kind=1;kind<=3;kind+=2){
    request(kind,false);
    bool accepted=false;
    for(int tick=0;tick<600 && link==1 && !accepted;tick++){
      if(tick%200==0)esp_wifi_internal_tx(WIFI_IF_STA,tx,342);
      vTaskDelay(pdMS_TO_TICKS(10));
      Frame& f=frames[head];
      if(!f.size)continue;
      accepted=reply(f,kind);
      pop();
    }
    if(!accepted)return false;
  }
  memset(tx,0,sizeof tx);
  ready=true;
  return true;
}

bool setup(bool configure,bool clientsOnly){
  if(configure){
    memset(&profile,0,sizeof profile);
    line("\r\nSSID (hidden): ",profile.ssid,sizeof profile.ssid);
    while(line("\r\nWi-Fi password (hidden): ",profile.password,63)<8)
      prompt("\r\nUse at least 8 characters.");
  }
  if(configure || clientsOnly){
    while(!peer())prompt("\r\nInvalid address.");
  }
  wifi_config_t cfg={};
  memcpy(cfg.sta.ssid,profile.ssid,sizeof profile.ssid);
  memcpy(cfg.sta.password,profile.password,sizeof profile.password);
  cfg.sta.threshold.authmode=WIFI_AUTH_WPA2_PSK;
  wifi_init_config_t c=WIFI_INIT_CONFIG_DEFAULT();
  c.nvs_enable=false;
  prompt("\r\nConnecting...");
  if(esp_event_loop_create_default() || esp_wifi_init(&c) ||
     esp_wifi_set_storage(WIFI_STORAGE_RAM) || esp_wifi_set_mode(WIFI_MODE_STA) ||
     esp_wifi_set_config(WIFI_IF_STA,&cfg) || esp_wifi_get_mac(WIFI_IF_STA,mac) ||
     esp_event_handler_register(WIFI_EVENT,ESP_EVENT_ANY_ID,event,nullptr) ||
     esp_wifi_start() || esp_wifi_set_ps(WIFI_PS_NONE) || esp_wifi_connect()){
    prompt(" Wi-Fi initialization failed");
    esp_wifi_stop();
    return false;
  }
  // A station scan can miss the AP just after reset. Bound all attempts
  // together so a missing network cannot stall unattended boot.
  int retries=0;
  for(int i=0;i<150 && link!=1;i++){
    if(link<0){
      if(retries==2 || i>=145)break;
      ++retries;
      prompt(" Retrying...");
      vTaskDelay(pdMS_TO_TICKS(500));
      i+=5;
      link=0;
      if(esp_wifi_connect())break;
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  if(link==1 && !esp_wifi_internal_reg_rxcb(WIFI_IF_STA,receive)){
    prompt(" DHCP...");
    if(dhcp()){
      if(configure || clientsOnly)prompt(writeProfile(false)?" Wi-Fi saved.":" Wi-Fi save failed.");
      return true;
    }
  }
  esp_wifi_stop();
  return false;
}

uint16_t read(unsigned off){
  // The guest owns a complete frame from the length read through ACK.
  // Check the lease at handoff, not for each word copied by bcopy.
  if(off>=2048){
    unsigned i=off-2048;
    if(i>=rxLength)return 0;
    auto p=frames[head].bytes+i;
    return p[0]|(i+1<rxLength ? p[1]<<8 : 0);
  }
  if(off>=8 && off<8+sizeof tx){
    auto p=tx+(off-8);
    return p[0]|(p[1]<<8);
  }
  if(off==4){
    Frame& f=frames[head];
    unsigned size=f.size.load(std::memory_order_acquire);
    if(!size || !ready || link!=1 || esp_timer_get_time()>=expires)return 0;
    if(word(f.bytes+12)==0x800 && f.bytes[23]==17){
      if(pending)reply(f,3);
      pop();
      return 0;
    }
    rxLength=size;
    return size;
  }
  if(!ready || link!=1)return 0;
  int64_t now=esp_timer_get_time();
  if(now>=expires)return 0;
  if(off==03016)return now>=renewAt;
  if(off==03014 || off==03020 || off==03022){
    int64_t left=expires-now;
    uint32_t seconds=left>0 ? (left+999999)/1000000 : 0;
    if(off==03014)return seconds>65535 ? 65535 : seconds;
    return off==03020 ? seconds>>16 : seconds;
  }
  if(off==03000)return 1;
  const uint8_t* p;
  if(off>=03002 && off<03010)p=mac+(off-03002);
  else if(off>=03010 && off<03014)p=ip+(off-03010);
  else return 0;
  return p[0]|(p[1]<<8);
}
void write(unsigned off,uint16_t value){
  if(off>=8 && off<8+sizeof tx){
    tx[off-8]=value;tx[off-7]=value>>8;
  }else if(off==2)length=value;
  else if(!off && value==3 && read(03000)){
    if(!pending)xid=esp_random();
    pending=true;
    request(3,true);
    esp_wifi_internal_tx(WIFI_IF_STA,tx,342);
  }else if(!off && value==2)pop();
  else if(!off && value==1 && read(03000) && length>=42 && length<=sizeof tx)
    esp_wifi_internal_tx(WIFI_IF_STA,tx,length);
}
}
