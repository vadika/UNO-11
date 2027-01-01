/* Read-only diagnostics for the 2.9BSD UCB_NET kernel. */
#include <sys/param.h>
struct {
 char symbol[8];
 int type;
 unsigned value;
} nl[] = { {"_ifnet"}, {"_ipstat"}, {"_tcpstat"}, {"_msgbuf"}, {"_msgbufp"}, {""} };

/* PDP-11 layout of the August 1985 net/if.h. */
struct {
 unsigned name;
 int unit, mtu;
 long net;
 int flags, timer;
 long host[2];
 char addr[16], broad[16];
 int queue[5], ops[5];
 long in, ierr, out, oerr, collisions;
 unsigned next;
} iface;
int fd;

fetch(addr,buf,len)
unsigned addr;
char *buf;
{
 if (!addr || lseek(fd,(long)addr,0) < 0 || read(fd,buf,len) != len) {
  printf("cannot read kernel data\n");
  exit(1);
 }
}

messages()
{
 char buf[MSGBUFS];
 unsigned pos;
 int i;

 fetch(nl[4].value,&pos,sizeof pos);
 pos -= nl[3].value;
 if (pos>=sizeof buf) exit(1);
 fetch(nl[3].value,buf,sizeof buf);
 for (i=0;i<sizeof buf;i++) {
  if (buf[pos]) putchar(buf[pos]);
  if (++pos==sizeof buf) pos=0;
 }
}

main(argc,argv)
char **argv;
{
 char *p, *base, *want, name[4], addrbuf[16], *ip;
 long lease;
 unsigned ptr, a[3], t[5];
 int stats, found, i;

 fd = open("/dev/kmem",0);
 if (fd < 3 || setuid(getuid()) < 0) exit(1);
 nlist("/unix",nl);
 base = argv[0];
 for (p=base; *p; p++) if (*p=='/') base=p+1;
 if (!strcmp(base,"dmesg")) {
  if (argc!=1) goto usage;
  messages();
  exit(0);
 }
 stats = !strcmp(base,"netstat");
 want = argc>1 ? argv[1] : "-a";
 if (argc>2) goto usage;
 if (stats && !strcmp(want,"-s")) {
  fetch(nl[1].value,a,sizeof a);
  fetch(nl[2].value,t,sizeof t);
  printf("IP: %u bad checksum, %u short, %u bad length\n",a[0],a[1],a[2]);
  printf("TCP: %u bad checksum, %u bad offset, %u header drops, %u bad segments, %u unacked\n",
   t[0],t[1],t[2],t[3],t[4]);
  exit(0);
 }
 if (stats) {
  if (argc>1 && strcmp(want,"-i")) goto usage;
  printf("Name  Mtu   Address         Ipkts Ierrs Opkts Oerrs Coll\n");
 } else if (*want=='-' && strcmp(want,"-a")) goto usage;
 fetch(nl[0].value,&ptr,sizeof ptr);
 found=0;
 for (i=0; ptr && i<2; i++) {
  fetch(ptr,&iface,sizeof iface);
  ptr=iface.next;
  fetch(iface.name,name,2);
  name[2]='0'+iface.unit;
  name[3]=0;
  if (!stats && strcmp(want,"-a") && strcmp(want,name)) continue;
  found++;
  ip=iface.addr+4;
  if (stats) printf("%s   %4d  ",name,iface.mtu);
  else printf("%s: flags=%o<%s%s> mtu %d\n  inet ",name,iface.flags,
   iface.flags&1 ? "UP":"DOWN",iface.flags&0100 ? ",RUNNING":"",iface.mtu);
  sprintf(addrbuf,"%d.%d.%d.%d",ip[0]&255,ip[1]&255,ip[2]&255,ip[3]&255);
  printf(stats ? "%-15s " : "%s",addrbuf);
  if (!stats && !strcmp(name,"ue0")) {
   fetch(0163020,&lease,sizeof lease);
   if (lease>0) printf("  DHCP lease %D seconds left",lease);
  }
  if (stats) printf("%5D %5D %5D %5D %4D",iface.in,iface.ierr,iface.out,iface.oerr,iface.collisions);
  printf("\n");
 }
 if (found) exit(0);
 printf("ifconfig: no such interface\n");
 exit(1);
usage:
 printf("usage: dmesg, ifconfig [-a|lo0|ue0] or netstat [-i|-s]\n");
 exit(1);
}
