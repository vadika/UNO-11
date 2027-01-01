#pragma once
#include <arpa/inet.h>
#include <poll.h>
#include <slirp/libslirp.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <vector>

// Test-only UNIBUS window. Command byte at 0, TX length at 2, RX length
// at 4, TX bytes at 8 and RX bytes at 2048. Reading RX length polls slirp.
namespace ethernet {
static uint16_t regs[2048];
static std::deque<std::vector<uint8_t>> rx;
static std::vector<pollfd> fds;
static int64_t clockNs(void*) {
  using namespace std::chrono;
  return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
}
static ssize_t receive(const void* data,size_t n,void*) {
  auto p=static_cast<const uint8_t*>(data);
  if(n>=14 && n<=1514 && rx.size()<8) rx.emplace_back(p,p+n);
  return n;
}
static Slirp* start(){
  static SlirpCb cb{};
  cb.clock_get_ns=clockNs;
  cb.send_packet=receive;
  cb.guest_error=[](const char* msg,void*){fprintf(stderr,"slirp: %s\n",msg);};
  cb.notify=[](void*){};
  SlirpConfig c{};
#if SLIRP_CONFIG_VERSION_MAX >= 6
  c.version=6;
  cb.register_poll_socket=[](int,void*){};
  cb.unregister_poll_socket=[](int,void*){};
#else
  c.version=4;
  cb.register_poll_fd=[](int,void*){};
  cb.unregister_poll_fd=[](int,void*){};
#endif
  c.in_enabled=true;
  c.vnetwork.s_addr=inet_addr("10.0.2.0");
  c.vnetmask.s_addr=inet_addr("255.255.255.0");
  c.vhost.s_addr=inet_addr("10.0.2.2");
  c.vdhcp_start.s_addr=inet_addr("10.0.2.15");
  c.disable_dns=c.disable_dhcp=true;
  c.restricted=true;
  auto s=slirp_new(&c,&cb,nullptr);
  if(!s)abort();
  const char* port=getenv("UNO11_TELNET_PORT");
  if(!port || slirp_add_hostfwd(s,0,{inet_addr("127.0.0.1")},atoi(port),c.vdhcp_start,23))abort();
  regs[03000/2]=1;
  regs[03014/2]=60;
  regs[03016/2]=1; // renewal due
  regs[03022/2]=60;
  memcpy(regs+03002/2,"\x52\x54\0\x12\x34\x56",6);
  memcpy(regs+03010/2,&c.vdhcp_start,4);
  return s;
}
static Slirp* net(){
  static Slirp* s=start();
  return s;
}
static void pump(){
  fds.clear();
  uint32_t timeout=0;
  auto add=[](int fd,int ev,void*){
    short mask=0;
    if(ev&SLIRP_POLL_IN)mask|=POLLIN;
    if(ev&SLIRP_POLL_OUT)mask|=POLLOUT;
    if(ev&SLIRP_POLL_PRI)mask|=POLLPRI;
    fds.push_back({fd,mask,0});
    return int(fds.size()-1);
  };
#if SLIRP_CONFIG_VERSION_MAX >= 6
  slirp_pollfds_fill_socket(net(),&timeout,add,nullptr);
#else
  slirp_pollfds_fill(net(),&timeout,add,nullptr);
#endif
  int rc=poll(fds.data(),fds.size(),0);
  slirp_pollfds_poll(net(),rc<0,[](int i,void*){
    short r=fds[i].revents;
    return (r&POLLIN?SLIRP_POLL_IN:0)|(r&POLLOUT?SLIRP_POLL_OUT:0)|
           (r&POLLPRI?SLIRP_POLL_PRI:0)|(r&POLLERR?SLIRP_POLL_ERR:0)|
           (r&POLLHUP?SLIRP_POLL_HUP:0);
  },nullptr);
}
static uint16_t read(unsigned off){
  if(off==03000)net();
  if(off==4 && !regs[2]){
    pump();
    if(!rx.empty()){
      regs[2]=rx.front().size();
      memcpy(regs+1024,rx.front().data(),regs[2]);
      rx.pop_front();
    }
  }
  return regs[off/2];
}
static void write(unsigned off,uint16_t value){
  if(off){
    if(off==2 || (off>=8 && off<2048))regs[off/2]=value;
    return;
  }
  if(value==3){
    regs[03016/2]=0;
    regs[03014/2]=regs[03022/2]=3600;
  }
  if(value==2)regs[2]=0;
  if(value!=1)return;
  auto p=reinterpret_cast<uint8_t*>(regs+4);
  unsigned n=regs[1];
  if(n<42 || n>1514 || p[12]!=8)return;
  if(p[13]==6 || (p[13]==0 && n>=54 && p[23]==6 && !p[34] && p[35]==23))
    slirp_input(net(),p,n);
}
}
