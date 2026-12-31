/* TCP stream/nowait subset for the early 2.9BSD socket interface. */
#include <stdio.h>
#include <sgtty.h>
#include <wait.h>

int proto[] = {2,6};
struct {
 int family,sport;
 char ip[4],pad[8];
} addr;
struct service {
 int port,fd;
 char path[64],name[16];
} service[8];
int count;

config()
{
 FILE *f;
 char buf[128],extra;
 struct service *s;

 f = fopen("/etc/inetd.conf","r");
 if (!f) exit(1);
 while (fgets(buf,sizeof buf,f)) {
  if (*buf=='#' || *buf=='\n') continue;
  if (count>=8) exit(1);
  s = &service[count++];
  if (sscanf(buf,"%d stream tcp nowait root %63s %15s %c",
      &s->port,s->path,s->name,&extra)!=3 || !s->port || *s->path!='/') {
   printf("Bad inetd.conf entry\n");
   exit(1);
  }
  s->fd = -1;
 }
 fclose(f);
 if (!count) exit(1);
}

dispatch(fd,s)
struct service *s;
{
 int n;
 for (n=0;n<3;n++) {
  close(n);
  if (dup(fd)!=n) exit(1);
 }
 for (n=3;n<20;n++) close(n);
 execl(s->path,s->name,0);
 exit(1);
}

main()
{
 int i,t,pid,started,retry,status;
 long mask;
 struct service *s;

 for (i=3;i<20;i++) close(i);
 config();
 addr.family = 2;
 started = 0;
 for (;;) {
  while (wait2(&status,WNOHANG)>0) ;
  mask = 0;
  retry = 0;
  for (i=0;i<count;i++) {
   s = &service[i];
   if (s->fd<0) {
    addr.sport = htons(s->port);
    s->fd = socket(1,proto,&addr,2);
   }
   if (s->fd<0) retry = 1;
   else mask |= 1L<<s->fd;
  }
  if (!started) {
   if (retry) { perror("inetd"); exit(1); }
   pid = fork();
   if (pid<0) exit(1);
   if (pid) exit(0);
   t = open("/dev/tty",2);
   if (t>=0 && ioctl(t,TIOCNOTTY,0)<0) exit(1);
   close(t);
   for (i=0;i<3;i++) {
    close(i);
    if (open("/dev/null",2)!=i) exit(1);
   }
   started = 1;
  }
  if (!mask) { sleep(1); continue; }
  if (select(16,&mask,0,1000L)<=0) continue;
  for (i=0;i<count;i++) {
   s = &service[i];
   if (s->fd<0 || !(mask & (1L<<s->fd))) continue;
   /* accept converts the listener into the connected descriptor. */
   if (accept(s->fd,0)>=0 && !fork()) dispatch(s->fd,s);
   close(s->fd);
   s->fd = -1;
  }
 }
}
