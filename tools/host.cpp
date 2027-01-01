#include "machine.h"
#include "Packs.h"
#include "Link.h"
#include "cpu.h"
#include "mmu.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <chrono>
static long long usec(){
 return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
struct Media{
 FILE *delta;
 bool read(unsigned pos,void* data,unsigned n){
   return fseek(delta,pos,SEEK_SET)==0 && fread(data,n,1,delta)==1;
 }
 bool erase(unsigned pos){
   uint8_t bytes[4096];memset(bytes,255,sizeof bytes);
   return write(pos,bytes,sizeof bytes);
 }
 bool write(unsigned pos,const void* data,unsigned n){
   return fseek(delta,pos,SEEK_SET)==0 && fwrite(data,n,1,delta)==1 && fflush(delta)==0;
 }
} media;
static Packs packs;
#if defined(UNO11_NET_TEST) && defined(UNO11_44)
static SwapCache swapCache;
#endif
static bool regs;
int inputByte(){
 static long long next;
 if(usec()<next)return -1;
 unsigned char c;
 if(read(0,&c,1)!=1)return -1;
 next=usec()+5000;
 if(c==29){regs=!regs;return -1;}
 return c;
}
void outputByte(uint8_t c){if(c && c!=127){putchar(c);fflush(stdout);}}
bool diskBlock(unsigned n,uint8_t*data,bool write,unsigned bytes){
#if defined(UNO11_NET_TEST) && defined(UNO11_44)
 return swapCache.io(packs,media,n,data,write,bytes);
#else
 return packs.io(media,n,data,write,bytes);
#endif
}
void reportFault(){fprintf(stderr,"Stop pc=%06o ir=%06o ps=%06o sp=%06o sr0=%06o sr2=%06o\n",cpu::PC,ir,cpu::PS,cpu::R[6],mmu::SR0,mmu::SR2);}
int main(int argc,char**argv){
 // Export the guest-built kernel from the mapped RK2 scratch pack.
 if(argc==3 && !strcmp(argv[1],"--rk2")){
   if(!(media.delta=fopen(argv[2],"rb"))||!packs.mount(media))return 1;
   uint8_t sector[512];
   for(unsigned i=2*BLOCKS;i<3*BLOCKS;++i)
     if(!packs.io(media,i,sector,false)||fwrite(sector,512,1,stdout)!=1)return 1;
   return 0;
 }
 bsd=true;
 if(argc!=2 || !(media.delta=fopen(argv[1],"r+b")) || !packs.mount(media))return 1;
 ram=new uint16_t[RAM_SIZE/2];
#if defined(UNO11_NET_TEST) && defined(UNO11_44)
 for(auto& page:swapCache.data)page=new uint8_t[SwapCache::page];
#endif
 fcntl(0,F_SETFL,O_NONBLOCK);startCPU();
 long long next=usec()+16667,display=0;
 while(!stopped){
   auto now=usec();bool tick=now>=next;if(tick)next=now+16667;
   cycleCPU(512,tick);
   if(rebootRequested){
     fclose(media.delta);
     execvp(argv[0],argv);
     perror("reboot");
     return 1;
   }
   if(now>=display){display=now+33333;uint16_t rows[8];panelRows(rows,regs);
     uint8_t frame[panel::N];panel::pack(rows,frame);
   }
   if(waiting)usleep(250);
 }
 return 2;
}
