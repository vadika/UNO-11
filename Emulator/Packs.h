#pragma once
#include "machine.h"

// Three RK05 packs, 53 spare erase sectors and 40 rotating map sectors.
class Packs {
  static constexpr unsigned page=4096, count=3*BLOCKS/8, slots=1880, maps=40;
  static constexpr uint32_t magic=0x394b5250;
  struct Map {
    uint32_t tag,seq;
    uint16_t next,slot[count];
    uint32_t crc;
  } map;
  struct Update {uint16_t group,slot;uint32_t crc;};
  static constexpr unsigned limit=(page-sizeof(Map))/sizeof(Update);
  static_assert(sizeof(Map)==3668 && count<slots && limit==53);
  // Tagged records map a 1 KiB BSD block to a quarter of a spare sector.
  // Leave room for both a replacement page and new log entries at rotation.
  static constexpr unsigned tag=0x8000, capacity=32, block=page/4;
  static_assert(capacity<limit && capacity+1<slots-count);
  Update patches[capacity];
  unsigned current,used,npatch,tail,scanned;
  static constexpr uint8_t ready=16; // erased spare, never persisted
  uint8_t live[slots]; // one bit per occupied quarter
  alignas(4) uint8_t buf[page];
  static uint32_t checksum(const void *p,unsigned n){
    uint32_t c=~0u;
    auto b=static_cast<const uint8_t*>(p);
    while(n--){
      c^=*b++;
      for(int k=0;k<8;k++)c=(c>>1)^((c&1)?0xedb88320u:0);
    }
    return ~c;
  }
  unsigned find(unsigned key)const{
    for(unsigned i=0;i<npatch;i++)if(patches[i].group==key)return i;
    return npatch;
  }
  void drop(unsigned i){
    unsigned q=patches[i].slot;
    live[q/4]&=~(1u<<(q%4));
    --npatch;
    memmove(patches+i,patches+i+1,(npatch-i)*sizeof(Update));
  }
  bool apply(const Update& u){
    if(u.group&tag){
      unsigned q=u.slot,bit=1u<<(q%4);
      if(u.group>=tag+4*count || q>=4*slots || (live[q/4]&bit))return false;
      unsigned i=find(u.group);
      if(i<npatch)drop(i);
      if(npatch==capacity)return false;
      patches[npatch++]=u;
      live[q/4]|=bit;
      map.next=(q/4+1)%slots;
    }else{
      if(u.group>=count || u.slot>=slots || live[u.slot])return false;
      for(unsigned i=npatch;i>0;i--)
        if((patches[i-1].group-tag)/4==u.group)drop(i-1);
      live[map.slot[u.group]]=0;
      live[u.slot]=15;
      map.slot[u.group]=u.slot;
      map.next=(u.slot+1)%slots;
    }
    if(tail && !live[tail/4])tail=0;
    return true;
  }
  template<class Media> bool checkpoint(Media& m,const Update* records,unsigned n){
    if(map.seq==UINT32_MAX)return false;
    unsigned next=(current+1)%maps,pos=(slots+next)*page;
    // Install live patches before publishing the checkpoint. Until its CRC
    // lands the previous map and its entire log remain authoritative.
    if(!m.erase(pos))return false;
    if(n&&!m.write(pos+sizeof map,records,n*sizeof(Update)))return false;
    map.seq++;
    map.crc=checksum(&map,offsetof(Map,crc));
    if(!m.write(pos,&map,sizeof map))return false;
    current=next;used=n;
    return true;
  }
  template<class Media> bool rotate(Media& m){return checkpoint(m,patches,npatch);}

  // Four consecutive quarters in logical order already form a new page.
  // Publish them as a base page before making the old slot reusable.
  template<class Media> bool makeRoom(Media& m){
    struct Move {uint16_t group,old;};
    Move moves[capacity/4];
    Update keep[capacity];
    unsigned nmoves=0,nkeep=0;
    for(unsigned i=0;i<npatch;){
      unsigned key=patches[i].group,q=patches[i].slot;
      if(i+4<=npatch && !(key%4) && !(q%4)){
        unsigned j=1;
        while(j<4 && patches[i+j].group==key+j && patches[i+j].slot==q+j)++j;
        if(j==4){
          uint16_t g=(key-tag)/4;
          moves[nmoves++]={g,map.slot[g]};
          map.slot[g]=q/4;
          i+=4;
          continue;
        }
      }
      keep[nkeep++]=patches[i++];
    }
    if(!nmoves){
      unsigned oldest=(patches[0].group-tag)/4;
      return read(m,oldest,0,buf,page)&&replace(m,oldest);
    }
    if(!checkpoint(m,keep,nkeep)){
      for(unsigned i=0;i<nmoves;i++)map.slot[moves[i].group]=moves[i].old;
      return false;
    }
    for(unsigned i=0;i<nmoves;i++)live[moves[i].old]=0;
    memcpy(patches,keep,nkeep*sizeof(Update));
    npatch=nkeep;
    return true;
  }
  template<class Media> bool commit(Media& m,unsigned group,unsigned slot){
    Update u{uint16_t(group),uint16_t(slot),0};
    u.crc=checksum(&u,offsetof(Update,crc));
    if(!m.write((slots+current)*page+sizeof map+used*sizeof u,&u,sizeof u)){
      used=limit;return false;
    }
    used++;
    return apply(u);
  }
  template<class Media> bool takeSpare(Media& m,unsigned& s){
    s=map.next;
    while(live[s]&15)s=(s+1)%slots;
    scanned=0;
    if(live[s]!=ready)return m.erase(s*page);
    // A failed program can leave bits cleared even without a map commit.
    live[s]=0;
    return true;
  }
  template<class Media> bool read(Media& m,unsigned group,unsigned offset,uint8_t* data,unsigned bytes){
    unsigned base=map.slot[group]*page;
    if(offset%block+bytes<=block){
      unsigned i=find(tag+group*4+offset/block);
      if(i<npatch)return m.read(patches[i].slot*block+offset%block,data,bytes);
      return m.read(base+offset,data,bytes);
    }
    if(!m.read(base+offset,data,bytes))return false;
    for(unsigned i=0;i<npatch;i++){
      unsigned key=patches[i].group-tag;
      if(key/4!=group)continue;
      unsigned start=(key%4)*block,lo=offset>start?offset:start;
      unsigned hi=offset+bytes<start+block?offset+bytes:start+block;
      if(lo<hi && !m.read(patches[i].slot*block+(lo-start),data+(lo-offset),hi-lo))return false;
    }
    return true;
  }
  template<class Media> bool replace(Media& m,unsigned group){
    if(used==limit&&!rotate(m))return false;
    unsigned s;
    if(!takeSpare(m,s)||!m.write(s*page,buf,page))return false;
    return commit(m,group,s);
  }
public:
  static constexpr unsigned bytes=(slots+maps)*page;
  template<class Media> bool mount(Media& m){
    map.seq=0;
    for(unsigned i=0;i<maps;i++){
      if(!m.read((slots+i)*page,buf,sizeof map))return false;
      uint32_t header[2],crc;
      memcpy(header,buf,sizeof header);
      memcpy(&crc,buf+offsetof(Map,crc),sizeof crc);
      if(header[0]!=magic||header[1]<=map.seq||crc!=checksum(buf,offsetof(Map,crc)))continue;
      memcpy(&map,buf,sizeof map);
      current=i;
    }
    if(!map.seq||map.next>=slots)return false;
    memset(live,0,sizeof live);
    for(auto s:map.slot){
      if(s>=slots||live[s])return false;
      live[s]=15;
    }
    // Never append to an old tail. A torn data write can leave programmed
    // bits beyond the last committed quarter.
    npatch=tail=scanned=0;
    if(!m.read((slots+current)*page,buf,page))return false;
    for(used=0;used<limit;used++){
      Update u;
      memcpy(&u,buf+sizeof map+used*sizeof u,sizeof u);
      if(u.group==0xffff && u.slot==0xffff && u.crc==UINT32_MAX)break;
      if(u.crc!=checksum(&u,offsetof(Update,crc))){used=limit;break;}
      if(!apply(u))return false;
    }
    return true;
  }
  // Called between I/O requests on the CPU core. Prepare at most one
  // unused sector per idle frame, with no change to the committed map.
  template<class Media> void prepare(Media& m){
    while(scanned<slots){
      unsigned s=(map.next+scanned++)%slots;
      if(live[s])continue;
      if(!m.read(s*page,buf,page))return;
      unsigned i=0;
      while(i<page && buf[i]==0xff)++i;
      if(i==page || m.erase(s*page))live[s]=ready;
      return;
    }
  }
  template<class Media> bool io(Media& m,unsigned n,uint8_t* data,bool write,unsigned bytes=512){
    if(n>=3*BLOCKS)return false;
    unsigned group=n/8,offset=n%8*512;
    if(!bytes || bytes>page-offset)return false;
    if(!write)return read(m,group,offset,data,bytes);
    if(offset%block+bytes<=block){
      unsigned key=tag+n/2;
      unsigned start=offset-offset%block;
      if(!read(m,group,start,buf,block))return false;
      if(!memcmp(data,buf+offset%block,bytes))return true;
      if(npatch==capacity && find(key)==npatch){
        if(!makeRoom(m))return false;
        // Eviction reuses buf. Preserve the untouched part of a short write.
        if(bytes!=block && !read(m,group,start,buf,block))return false;
      }
      if(bytes!=block){
        memcpy(buf+offset%block,data,bytes);
        data=buf;
      }
      if(used==limit&&!rotate(m))return false;
      unsigned q=tail;
      tail=0;
      // Realign a sequential stream once, at its next logical page boundary.
      if(q && !(key%4) && npatch && patches[npatch-1].group==key-1)q=0;
      if(!q){
        unsigned s;
        if(!takeSpare(m,s))return false;
        q=s*4;
      }
      if(!m.write(q*block,data,block)||!commit(m,key,q))return false;
      if(q%4!=3)tail=q+1;
      return true;
    }
    if(!read(m,group,0,buf,page))return false;
    if(!memcmp(data,buf+offset,bytes))return true;
    memcpy(buf+offset,data,bytes);
    return replace(m,group);
  }
};

// The 2.9BSD kernel built by tests/bsd44.py reserves the tail of RK0
// for swap. Only writes allocate a page, so every resident page is dirty.
class SwapCache {
public:
#if defined(UNO11_WIFI) || defined(UNO11_NET_TEST)
  static constexpr unsigned count=6, page=4096;
#elif defined(ARDUINO_ARCH_ESP32)
  static constexpr unsigned count=8, page=4096;
#else
  static constexpr unsigned count=11, page=4096;
#endif
  uint8_t* data[count];

  template<class Media> bool io(Packs& packs,Media& m,unsigned n,uint8_t* p,bool write,unsigned bytes){
    if(n<4000 || n>=BLOCKS)return packs.io(m,n,p,write,bytes);
    unsigned base=n&~7u,offset=(n-base)*512;
    if(!bytes || bytes>page-offset)return false;
    unsigned i=0;
    while(i<count && sector[i]!=base)++i;
    if(i==count){
      if(!write)return packs.io(m,n,p,false,bytes);
      i=next;
      if(sector[i] && !packs.io(m,sector[i],data[i],true,page))return false;
      // The old page is durable now. A failed refill must leave no tag.
      sector[i]=0;
      if(bytes<page && !packs.io(m,base,data[i],false,page))return false;
      sector[i]=base;
      next=(next+1)%count;
    }
    if(write)memcpy(data[i]+offset,p,bytes);
    else memcpy(p,data[i]+offset,bytes);
    return true;
  }
private:
  uint16_t sector[count]={};
  unsigned next=0;
};
