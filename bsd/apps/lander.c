/* 2.9BSD lunar lander. Send a connected Tektronix vector plot per frame. */
#include <stdio.h>
#include <sys/types.h>
#include <sys/timeb.h>
#include <sgtty.h>
#include <signal.h>

struct sgttyb saved;
char frame[384], *bp;
int hills[] = {18,24,14,18,10,7,9,4,6,2,0,0,0,0,0,0,7,11,9,21,16};
int x,y,vx,vy,fuel,burn,autoctl,paused,result,hold;

start(demo)
{
 x = -2400; y = 6400; vx = 40; vy = 0;
 fuel = 14; burn = paused = result = hold = 0;
 autoctl = demo;
}

ground(u)
{
 register int i;
 u += 6000;
 i = u/600;
 return hills[i]*100 + (hills[i+1]-hills[i])*(u%600)/6;
}

thrust(c)
{
 if (!fuel) return;
 if (c==' ' && !burn) { burn=4; fuel--; }
 if (c=='j' || c=='l') { vx += c=='j' ? -20 : 20; fuel--; }
}

/* One tenth second. Positions in cm, vx in cm/tick, vy in 1/500 m/s. */
step()
{
 int a,h,i,v;
 if (paused) return;
 if (result) {
  if (autoctl && ++hold==30) start(1);
  return;
 }
 if (autoctl) {
  if (x>=1400 && vx>0) thrust('j');
  v = vy/50;
  if (v<0 && v*v>3*y+225) thrust(' ');
 }
 a = (burn ? 300 : 0) - 81;
 if (burn) burn--;
 x += vx;
 y += (vy+a/2)/50;
 vy += a;
 if (x < -4900 || x>4900 || y>7400) {
  if (x < -4900) x = -4900;
  if (x>4900) x=4900;
  if (y>7400) y=7400;
  result = -1;
  return;
 }
 h = ground(x);
 i = ground(x-900); if (i>h) h=i;
 i = ground(x+900); if (i>h) h=i;
 if (y<=h) {
  y=h;
  result = x>=900 && x<=2100 && abs(vx)<=10 && vy>=-1500 ? 1 : -1;
 }
}

/* Full 4010 coordinates, high Y, low Y, high X, low X. */
point(u,v)
{
 u = 512 + 7*u;
 v = (390 + 7*(v-40)) & ~1;
 *bp++ = 040 | (v>>5);
 *bp++ = 0140 | (v&31);
 *bp++ = 040 | (u>>5);
 *bp++ = 0100 | (u&31);
}

int ship[] = {-3,3,-6,6,-9,0,-11,0,-9,0,-6,6,-6,10,-3,14,
 -3,10,3,10,3,14,-3,14,0,14,3,14,6,10,6,6,9,0,11,0,9,0,6,6,-6,6,6,6,3,3};
int flag[] = {0,23,7,21,0,19,0,14};
int crash[] = {-12,1,-4,6,-11,14,-3,10,0,19,3,10,11,14,4,6,12,1,3,3,0,-3};

draw()
{
 int u,v,g,i,j,t,s,tip;
 u = x/100; v = y/100;
 g = ground(x)/100;
 tip = v + (burn && !result ? -5 : 3);
 if (tip<g) tip=g;
 bp=frame;
 *bp++=033; *bp++=014; *bp++=035;
 point(u,g);
 s=(u+60)/6;
 for (i=1;i<=40;i++) {
  t=(s+i)%40;
  j=20-abs(20-t);
  if (t==25 || t==30) {
   point(j*6-60,t==25 ? 0 : -4);
   point(j*6-60,4);
   point(j*6-60,t==25 ? -4 : 0);
  } else point(j*6-60,t>25 && t<30 ? -4 : hills[j]);
 }
 /* The scope has no blanking input. Retrace the altitude line. */
 point(u,g); point(u,tip);
 if (result<0) {
  for (i=0;i<sizeof crash/sizeof(int);i+=2)
   point(u+crash[i],v+crash[i+1]);
 } else {
  for (i=0;i<sizeof ship/sizeof(int);i+=2) {
   point(u+ship[i],v+ship[i+1]);
   if (i==24 && result>0)
    for (j=0;j<8;j+=2) point(u+flag[j],v+flag[j+1]);
  }
 }
 point(u,tip); point(u,g);
 *bp++=037;
 if (write(1,frame,bp-frame)!=bp-frame) finish();
}

finish()
{
 write(1,"\033\014\035\037\r\n",6);
 ioctl(0,TIOCSETP,&saved);
 exit(0);
}

main()
{
 struct sgttyb b;
 struct timeb tm;
 long mask;
 int last,now,k,c;
 char ch,*state;
 if (ioctl(0,TIOCGETP,&saved)<0) exit(1);
 signal(SIGINT,finish); signal(SIGQUIT,finish); signal(SIGTERM,finish);
 signal(SIGHUP,finish);
 printf("Lander   R fly   J/L jets   SPACE burn   P pause   4 auto   Q quit\n");
 fflush(stdout);
 b=saved;
 b.sg_flags=(b.sg_flags|CBREAK)&~ECHO;
 if (ioctl(0,TIOCSETP,&b)<0) exit(1);
 start(1);
 last = -1;
 for (;;) {
  /* This BSD rounds select timeouts to seconds. Pace with the 60 Hz clock. */
  ftime(&tm);
  now=(tm.time&31)*10+tm.millitm/100;
  if (now==last) continue;
  last=now;
  mask=1L;
  k=select(16,&mask,0,0L);
  if (k<0) finish();
  if (k) {
   if (read(0,&ch,1)!=1) finish();
   c=ch&0177;
   if (c>='A' && c<='Z') c+='a'-'A';
   if (c=='q' || c==3) finish();
   if (c=='r' || c=='4') start(c=='4');
   if (c=='p') paused = !paused;
   if (!autoctl && !paused && !result) thrust(c);
  }
  step();
  draw();
  if (now%5==0 || k || (result && hold==0)) {
   state = result>0 ? "LANDED" : result<0 ? "CRASH" :
     paused ? "PAUSE" : autoctl ? "AUTO" : "FLY";
   printf("\r%-6s  x%4d  vx%3d  h%3d  vy%3d  fuel%3d ",state,
    (x-1500)/100,vx/10,y/100,vy/500,fuel);
   fflush(stdout);
  }
 }
}
