#include "Packs.h"
#include <cassert>
#include <cstdio>

struct Media {
 uint8_t bytes[Packs::bytes];
 unsigned interrupt,commits,erases,failRead;
 bool read(unsigned pos,void* data,unsigned n){
   assert(pos+n<=sizeof bytes);
   if(failRead && !--failRead)return false;
   memcpy(data,bytes+pos,n);
   return true;
 }
 bool erase(unsigned pos){
   assert(pos%4096==0 && pos+4096<=sizeof bytes);
   ++erases;
   memset(bytes+pos,255,4096);
   return true;
 }
 bool write(unsigned pos,const void* data,unsigned n){
   assert(pos+n<=sizeof bytes);
   if(n==8)++commits;
   for(unsigned i=0;i<n;++i)assert(bytes[pos+i]==255);
   memcpy(bytes+pos,data,interrupt==n?n/2:n);
   return interrupt!=n;
 }
} media;

static void checkSwap(Packs& disk){
 SwapCache cache;
 uint8_t pages[SwapCache::count][4096],data[4096],check[4096],original[4096];
 for(unsigned i=0;i<SwapCache::count;i++)cache.data[i]=pages[i];
 auto io=[&](unsigned n,uint8_t* p,bool write,unsigned len){
   return cache.io(disk,media,n,p,write,len);
 };
 // Filesystem writes on both sides of swap and on RK2 must survive a cold mount.
 memset(data,0x55,sizeof data);
 const unsigned filesystem[]={3999,BLOCKS,2*BLOCKS+4000};
 for(unsigned n:filesystem){
   assert(io(n,data,true,512));
   assert(disk.mount(media)&&disk.io(media,n,check,false));
   assert(!memcmp(check,data,512));
 }
 assert(!io(3999,data,true,514)&&!io(BLOCKS-1,data,true,514));
 assert(!io(4000,data,true,0)&&!io(3*BLOCKS,data,true,512));
 assert(disk.io(media,4000,original,false,4096));
 unsigned start=media.commits;
 assert(io(4000,data,true,384));
 memset(data,0x87,512);
 assert(io(4007,data,true,512));
 assert(io(4000,check,false,4096));
 assert(!memcmp(check+384,original+384,3584-384));
 assert(!memcmp(check+3584,data,512));
 for(unsigned i=0;i<384;i++)assert(check[i]==0x55);
 memcpy(original,check,4096);
 assert(io(BLOCKS-1,data,true,512));
 for(unsigned i=2;i<SwapCache::count;i++)assert(io(4000+i*8,data,true,4096));
 assert(media.commits==start);
 // A failed eviction must leave the sole up-to-date copy readable.
 media.interrupt=4096;
 assert(!io(4200,data,true,512));
 assert(io(4000,check,false,4096)&&!memcmp(check,original,4096));
 media.interrupt=0;
 // Fail the partial refill after a successful write-back.
 media.failRead=2;
 assert(!io(4200,data,true,512));
 assert(media.commits==start+1);
 assert(io(4000,check,false,4096)&&!memcmp(check,original,4096));
 assert(io(4200,data,true,512));
 assert(io(BLOCKS-1,check,false,512)&&!memcmp(check,data,512));
 assert(disk.mount(media)&&disk.io(media,4000,check,false,4096));
 assert(!memcmp(check,original,4096));
}

static void checkPromotion(){
 // Start one block into a page. The next seven pages can become base
 // pages without rewriting data, leaving four patches in the checkpoint.
 Packs disk;
 uint8_t block[1024];
 assert(disk.mount(media));
 for(unsigned i=1;i<=32;i++){
   memset(block,i,sizeof block);
   assert(disk.io(media,i*2,block,true,sizeof block));
 }
 auto verify=[&](unsigned last){
   for(unsigned i=1;i<=last;i++){
     assert(disk.io(media,i*2,block,false,sizeof block));
     for(auto byte:block)assert(byte==i);
   }
 };
 unsigned before=media.commits;
 unsigned torn[]={32,3668};
 for(unsigned len:torn){
   media.interrupt=len;
   memset(block,33,sizeof block);
   assert(!disk.io(media,66,block,true,sizeof block));
   verify(32);
   for(int i=0;i<60;i++)disk.prepare(media);
   assert(disk.mount(media));
   verify(32);
 }
 media.interrupt=0;
 memset(block,33,sizeof block);
 assert(disk.io(media,66,block,true,sizeof block));
 assert(media.commits==before+1);
 for(int i=0;i<60;i++)disk.prepare(media);
 assert(disk.mount(media));
 verify(33);
}

static void loadPacks(){
 FILE *src=fopen("build/bsd/packs.bin","rb");
 assert(src && fread(media.bytes,1,sizeof media.bytes,src)==sizeof media.bytes);
 fclose(src);
}
int main(){
 loadPacks();
 checkPromotion();
 Packs disk;
 assert(disk.mount(media));
 uint8_t buf[512],old[512];
 for(unsigned n=0;n<3*BLOCKS;n++){
   memset(buf,n%251,512);
   assert(disk.io(media,n,buf,true));
 }
 assert(!disk.io(media,3*BLOCKS,buf,true));
 assert(disk.mount(media));
 for(unsigned n=0;n<3*BLOCKS;n++){
   assert(disk.io(media,n,buf,false));
   for(auto b:buf)assert(b==n%251);
 }
 // A multi-sector request commits once and preserves both neighbours.
 uint8_t run[1536],check[4096];
 memset(run,0xa5,sizeof run);
 unsigned before=media.commits;
 assert(!disk.io(media,6,run,true,sizeof run));
 assert(disk.io(media,2,run,true,sizeof run));
 assert(disk.io(media,2,run,true,sizeof run));
 assert(media.commits==before+1 && disk.mount(media));
 assert(disk.io(media,0,check,false,sizeof check));
 for(unsigned i=0;i<sizeof check;i++)
   assert(check[i]==((i>=1024&&i<2560)?0xa5:i/512));
 media.interrupt=4096;
 memset(run,0x33,sizeof run);
 assert(!disk.io(media,2,run,true,sizeof run));
 assert(disk.mount(media)&&disk.io(media,2,run,false,sizeof run));
 for(auto v:run)assert(v==0xa5);
 // Tear a data write, a map update, then the replacement checkpoint.
 unsigned failures[]={1024,8,3668};
 for(unsigned length:failures){
   media.interrupt=length;
   for(unsigned k=0;k<55;k++){
     assert(disk.io(media,0,old,false));
     memset(buf,old[0]+1,512);
     if(!disk.io(media,0,buf,true))break;
     assert(k<54);
   }
   assert(disk.mount(media));
   assert(disk.io(media,0,buf,false)&&!memcmp(buf,old,512));
 }
 media.interrupt=0;
 memset(buf,0x55,512);
 assert(disk.io(media,0,buf,true)&&disk.mount(media));
 assert(disk.io(media,0,old,false)&&!memcmp(old,buf,512));
 // A sector plus a short write to its neighbour share a spare page.
 loadPacks();
 assert(disk.mount(media));
 unsigned erases=media.erases;
 assert(disk.io(media,0,check,false,1024));
 assert(disk.io(media,0,buf,true));
 memset(old,0x71,sizeof old);
 assert(disk.io(media,1,old,true,130));
 assert(media.erases==erases+1 && disk.mount(media));
 memcpy(check,buf,512);
 memcpy(check+512,old,130);
 assert(disk.io(media,0,run,false,1024)&&!memcmp(check,run,1024));
 // Four durable blocks must share a single erase.
 loadPacks();
 assert(disk.mount(media));
 uint8_t block[1024];
 unsigned start=media.erases;
 for(unsigned i=0;i<4;i++){
   memset(block,100+i,sizeof block);
   assert(disk.io(media,2*i,block,true,sizeof block));
   assert(disk.io(media,2*i,block,true,sizeof block));
 }
 assert(media.erases==start+1);
 assert(disk.mount(media));
 assert(disk.io(media,1,check,false,3072));
 for(unsigned i=0;i<3072;i++)assert(check[i]==100+(i+512)/1024);
 // Leave the four patches live while cutting power during a new quarter,
 // a mapping commit, the carried-over patch list and the checkpoint itself.
 unsigned torn[]={1024,8,32,3668};
 for(unsigned len:torn){
   media.interrupt=len;
   for(unsigned k=0;k<55;k++){
     assert(disk.io(media,0,old,false));
     memset(block,old[0]+1,sizeof block);
     if(!disk.io(media,0,block,true,sizeof block))break;
     assert(k<54);
   }
   assert(disk.mount(media)&&disk.io(media,0,check,false,sizeof check));
   for(unsigned i=0;i<4096;i++)assert(check[i]==(i<1024?old[0]:100+i/1024));
 }
 media.interrupt=0;
 // Force repeated evictions and slot reuse, then fold a partial write into
 // a patched page and verify its untouched neighbours after a cold mount.
 for(unsigned i=0;i<3*BLOCKS/2;i++){
   memset(block,i%239,sizeof block);
   assert(disk.io(media,2*i,block,true,sizeof block));
   if(i%97==0)assert(disk.mount(media));
 }
 memset(buf,0xab,sizeof buf);
 assert(disk.io(media,3*BLOCKS-1,buf,true));
 assert(disk.mount(media));
 // Idle erases must preserve every live page and quarter across a reboot.
 for(unsigned i=0;i<60;i++)disk.prepare(media);
 start=media.erases;
 assert(disk.mount(media));
 for(unsigned i=0;i<60;i++)disk.prepare(media);
 assert(media.erases==start);
 for(unsigned i=0;i<3*BLOCKS;i++){
   assert(disk.io(media,i,buf,false));
   for(auto b:buf)assert(b==(i==3*BLOCKS-1?0xab:i/2%239));
 }
 // A torn write consumes the prepared slot, even without a reboot.
 memset(block,0xcc,sizeof block);
 media.interrupt=1024;
 assert(!disk.io(media,0,block,true,sizeof block));
 assert(media.erases==start);
 media.interrupt=0;
 memset(block,0x33,sizeof block);
 assert(disk.io(media,0,block,true,sizeof block));
 assert(disk.mount(media)&&disk.io(media,0,check,false,sizeof block));
 assert(!memcmp(block,check,sizeof block));
 checkSwap(disk);
 puts("PASS three RK05 drives, packed writes, eviction, rotation and interrupted commits");
}
