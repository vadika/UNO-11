// Included inside namespace cpu. Only mapped RAM and the kernel PSW
// have native paths. Devices, faults and mode changes use execute().
static_assert(sizeof(mmu::Page)==12 && offsetof(mmu::Page,bias)==0 &&
              offsetof(mmu::Page,first)==4 && offsetof(mmu::Page,length)==6 &&
              offsetof(mmu::Page,pdr)==10);

struct NativeState {
  uint16_t last,operand,op,delta;
  BusDisplay display;
  mmu::Page *previousI,*previousD;
  uint16_t ps;
  uint16_t *kernelSP;
};
static_assert(alignof(NativeState)>=4 && offsetof(NativeState,operand)==2 &&
              offsetof(NativeState,op)==4 && offsetof(NativeState,delta)==6 &&
              offsetof(NativeState,display)==8 && sizeof(BusDisplay)==8 &&
              offsetof(NativeState,previousI)==16 && offsetof(NativeState,previousD)==20 &&
              offsetof(NativeState,ps)==24 && offsetof(NativeState,kernelSP)==28 &&
              offsetof(BusDisplay,data)==4 && offsetof(BusDisplay,wr)==7);

extern "C" int pdpRun(unsigned,uint16_t*,uint16_t*,mmu::Page*,mmu::Page*,NativeState*);

__attribute__((section(".iram1.pdp11"))) unsigned run(unsigned budget) {
  if((mmu::SR0&0160001)!=1){
    step();
    return budget-1;
  }
  NativeState state;
  state.ps=PS;
  // Interrupts can only be queued between slices or by a device access.
  // A pending IRQ needs the outer loop to check IPL after SPL or a PSW write.
  state.kernelSP=curuser || itab[0].vec ? nullptr : &KSP;
  state.display.wr=0;
  auto *code=mmu::pages+(curuser?8:0);
  auto *data=(mmu::SR3&(curuser?1:4))?code+16:code;
  state.previousI=mmu::pages+(prevuser?8:0);
  state.previousD=(mmu::SR3&(prevuser?1:4))?state.previousI+16:state.previousI;
  int left=pdpRun(budget,R,ram,code,data,&state);
  PS=state.ps;
  if(left>=0 || unsigned(-left)!=budget){
    PC=mmu::SR2=state.last;
    mmu::SR1=state.delta;
    ir=state.op;
    if(state.operand){
      bus.addr=state.display.addr;
      bus.data=state.display.data;
    }else{
      bus.addr=code[state.last>>13].bias+state.last;
      bus.data=ir;
    }
    bus.rd=EV_RD;
    bus.wr|=state.display.wr;
  }
  if(!left)return 0;
  if(left<0){
    // Miss on the instruction fetch. The reference path records the fault.
    step();
    return -left-1;
  }
  // An operand missed, or the opcode needs C++. Fetch has already advanced PC.
  execute(ir);
  return left-1;
}
