/* VT100 games for 2.9BSD. Only redraw cells that change on a slow link. */
#include <stdio.h>
#include <sgtty.h>
#include <signal.h>
#define W 32
#define H 14
#define N (W*H)
#define PIT 10
#define SEA '.'
#define LAND '#'
#define ROPE '+'
char board[N],shown[N],outbuf[BUFSIZ];
int x,y,points,over,paused,reef,last;
int oldpoints,oldlives,oldstate;
struct sgttyb saved;
long time();

finish()
{
 ioctl(0,TIOCSETP,&saved);
 printf("\033[0m\033[21;1H\033[J");
 fflush(stdout);
 exit(0);
}

at(row,col)
{
 printf("\033[%d;%dH",row,col);
}

cell(i,c,col)
{
 if (shown[i]==c) return;
 if (last!=i-1 || !(i%W)) at(4+i/W,col);
 if (reef) putchar(c);
 else printf(c=='@' ? "[]" : c=='X' ? "##" : "  ");
 shown[i]=c;
 last=i;
}

/* Enclose pearls by returning to shore. Flood from the ray to find
 * the part of the water that still belongs to it. */
int ray,vx,vy,lives,pearls,trail;
int todo[N];
newsea()
{
 int i,j;
 for (i=0;i<N;i++)
  board[i]=i<W || i>=N-W || i%W==0 || i%W==W-1 ? LAND : SEA;
 x=W/2;
 y=0;
 ray=W*7+18;
 vx=vy=1;
 lives=3;
 pearls=trail=0;
 for (i=0;i<5;i++) {
  j=(2+rand()%10)*W+3+6*i;
  board[j]='o';
 }
}

visit(i,n)
int *n;
{
 if (board[i]==SEA || board[i]=='o') {
  board[i] |= 0200;
  todo[(*n)++]=i;
 }
}

seal()
{
 int i,j,n;
 n=0;
 visit(ray,&n);
 for (i=0;i<n;i++) {
  j=todo[i];
  visit(j-1,&n);
  visit(j+1,&n);
  visit(j-W,&n);
  visit(j+W,&n);
 }
 for (i=0;i<N;i++) {
  if (board[i]&0200) board[i] &= 0177;
  else if (board[i]!=LAND) {
   if (board[i]=='o' || board[i]=='O') pearls++;
   board[i]=LAND;
   points++;
  }
 }
 trail=0;
 if (pearls==5) over=1;
}

cut()
{
 int i;
 for (i=0;i<N;i++) {
  if (board[i]==ROPE) board[i]=SEA;
  if (board[i]=='O') board[i]='o';
 }
 x=W/2;
 y=trail=0;
 if (!--lives) over=2;
}

sail(dx,dy)
{
 int i;
 if (x+dx<0 || x+dx>=W || y+dy<0 || y+dy>=H) return;
 x+=dx;
 y+=dy;
 i=y*W+x;
 if (i==ray || board[i]==ROPE || board[i]=='O') cut();
 else if (board[i]==LAND) {
  if (trail) seal();
 } else {
  board[i]=board[i]=='o' ? 'O' : ROPE;
  trail++;
 }
}

swim()
{
 int i;
 if (board[ray+vx]==LAND) vx = -vx;
 if (board[ray+vy*W]==LAND) vy = -vy;
 i=ray+vx+vy*W;
 if (board[i]==LAND) {
  vx = -vx;
  vy = -vy;
  return;
 }
 if (board[i]==ROPE || board[i]=='O') cut();
 ray=i;
}

/* Each stone lists cells on a 5 by 5 grid in base 25. C is the pivot. */
char *stones[]={"BC","7CH","7CD","6789B","678BD","27CHM","7BCDH","678CH","7CDIJ"};
int shape,next,angle,rows,preview;
int block[5];

fits(a,b,r)
{
 char *p;
 int i,j,k,u,v,t;
 p=stones[shape];
 for (i=0;p[i];i++) {
  j=p[i]-'0';
  if (j>9) j-=7;
  u=j%5-2;
  v=j/5-2;
  for (k=0;k<r;k++) {
   t=u;
   u = -v;
   v=t;
  }
  u+=a;
  v+=b;
  if (u<0 || u>=PIT || v>=H) return 0;
  block[i]=v*W+u;
  if (v>=0 && board[block[i]]!=' ') return 0;
 }
 return i;
}

spawn()
{
 shape=next;
 next=rand()%9;
 x=PIT/2;
 y=1;
 angle=0;
 if (!fits(x,y,angle)) over=2;
}

newpit()
{
 int i;
 for (i=0;i<N;i++) board[i]=' ';
 rows=0;
 preview = -1;
 next=rand()%9;
 spawn();
}

down()
{
 int i,j,k,n,bonus;
 if (fits(x,y+1,angle)) {
  y++;
  return 1;
 }
 n=fits(x,y,angle);
 for (i=0;i<n;i++) {
  if (block[i]<0) {
   over=2;
   return 0;
  }
  board[block[i]]='X';
 }
 points+=n;
 bonus=50;
 for (i=H-1;i>=0;i--) {
  for (j=0;j<PIT && board[i*W+j]!=' ';j++) ;
  if (j<PIT) continue;
  for (k=i*W+PIT-1;k>=W;k--) board[k]=board[k-W];
  for (j=0;j<PIT;j++) board[j]=' ';
  rows++;
  points+=bonus;
  bonus+=50;
  i++;
 }
 if (rows>=10) over=1;
 else spawn();
 return 0;
}

paint()
{
 int i,j,k,n,c,state;
 last = -2;
 if (points!=oldpoints || lives!=oldlives) {
  at(2,1);
  if (reef) printf("Pearls %d/5    Lives %d    Land %d   ",pearls,lives,points);
  else printf("Rows %d/10    Score %d    ",rows,points);
  oldpoints=points;
  oldlives=lives;
 }
 if (reef) {
  for (i=0;i<N;i++) {
   c=board[i];
   if (i==ray) c='*';
   if (i==y*W+x) c='@';
   cell(i,c,1+i%W);
  }
 } else {
  n=fits(x,y,angle);
  for (i=0;i<N;i+=W)
   for (j=i;j<i+PIT;j++) {
    c=board[j];
    for (k=0;k<n;k++) if (block[k]==j) c='@';
    cell(j,c,2+2*(j%W));
   }
  if (preview!=next) {
   preview=next;
   at(13,26);
   printf("Next");
   for (i=0;i<5;i++) {
    at(14+i,26);
    for (j=0;j<5;j++) {
     c=i*5+j;
     for (k=0;stones[next][k];k++)
      if (stones[next][k]=="0123456789ABCDEFGHIJKLMNO"[c]) break;
     printf(stones[next][k] ? "[]" : "  ");
    }
   }
  }
 }
 state=over ? over : paused ? 3 : 0;
 if (state!=oldstate) {
  at(19,1);
  printf("\033[K");
  if (over) printf("%s  R replay  Q quit",over==1 ? "You won!" : "Game over.");
  else if (paused) printf("Paused   P resume");
  else if (reef) printf("Arrows/WASD move   P pause   Q quit");
  else printf("A/D move  W turn  S down  Space drop  P pause  Q quit");
  oldstate=state;
 }
 fflush(stdout);
}

start()
{
 int i;
 points=over=paused=0;
 oldpoints=oldstate= -1;
 for (i=0;i<N;i++) shown[i]=0;
 printf("\033[0m\033[2J\033[H\033[1m");
 if (reef) {
  newsea();
  printf("REEF\033[0m    Capture all five pearls");
  at(6,36); printf("@  Your boat");
  at(7,36); printf("o  Pearl");
  at(8,36); printf("*  Ray");
  at(9,36); printf("#  Shore");
  at(11,36); printf("Draw a line back to shore.");
  at(12,36); printf("Claim the side without the ray.");
  at(13,36); printf("Keep the ray off your line.");
 } else {
  newpit();
  printf("QUARRY\033[0m    Clear ten rows");
  for (i=0;i<H;i++) {
   at(i+4,1); printf("|                    |");
  }
  at(18,1); printf("+--------------------+");
  at(6,26); printf("Fit the falling stones.");
  at(7,26); printf("Full rows disappear.");
  at(8,26); printf("Clear several for a bonus.");
  at(10,26); printf("Arrow keys also work.");
 }
}

main(argc,argv)
char **argv;
{
 struct sgttyb b;
 long mask,then,now;
 int c,k,esc,d;
 char *p,*name,ch;
 name=argv[0];
 for (p=name;*p;p++) if (*p=='/') name=p+1;
 reef = !strcmp(name,"reef");
 if (ioctl(0,TIOCGETP,&saved)<0) exit(1);
 setbuf(stdout,outbuf);
 signal(SIGINT,finish);
 signal(SIGQUIT,finish);
 signal(SIGTERM,finish);
 if (ioctl(0,TIOCGETP,&b)<0) exit(1);
 b.sg_flags=(b.sg_flags|CBREAK)&~ECHO;
 if (ioctl(0,TIOCSETP,&b)<0) exit(1);
 then=time(0);
 srand((int)then+getpid());
 esc=0;
 start();
 for (;;) {
  if (!esc) paint();
  mask=1L;
  k=paused || over ? 1 : select(16,&mask,0,1000L);
  if (k<0) finish();
  if (!k) esc=0;
  c=0;
  if (k) {
   if (read(0,&ch,1)!=1) finish();
   c=ch&0177;
   if (c==033) { esc=1; continue; }
   if (esc==1 && (c=='[' || c=='O')) { esc=2; continue; }
   if (esc==2 && c>='A' && c<='D') c="wsda"[c-'A'];
   esc=0;
   if (c>='A' && c<='Z') c+='a'-'A';
  }
  if (c=='q') finish();
  if (c=='r' && over) start();
  if (c=='p') { paused = !paused; then=time(0); continue; }
  now=time(0);
  if (!over && !paused) {
   d=(c=='d')-(c=='a');
   if (reef) {
    if (d || c=='w' || c=='s') sail(d,(c=='s')-(c=='w'));
    if (!over && now!=then) swim();
   } else {
    if (d && fits(x+d,y,angle)) x+=d;
    if (c=='w' && fits(x,y,(angle+1)%4)) angle=(angle+1)%4;
    if (c==' ') while (down()) ;
    else if (c=='s' || now!=then) down();
   }
  }
  then=now;
 }
}
