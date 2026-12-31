/* One inetd Telnet connection per pseudo-terminal. */
#include <sgtty.h>
#include <pwd.h>
#include <utmp.h>
#define MENLO_JCL
#include <signal.h>
char master[]="/dev/ptyp0",slave[]="/dev/ttyp0";
int slot;
char *env[] = {"PATH=/bin:/usr/bin:/usr/ucb:/etc:/usr/games","HOME=/user/guest",
	"USER=guest","SHELL=/bin/csh","TERM=vt100",0};
struct passwd *getpwnam();
int net,pty,utmp,relaying;
char *crypt();

fail(s)
char *s;
{
	perror(s);
	exit(1);
}

sendall(fd,p,n)
int fd,n;
char *p;
{
	int i;
	while (n>0) {
		i = write(fd,p,n);
		if (i<=0) logout();
		p += i;
		n -= i;
	}
}

/* Strip Telnet negotiation, subnegotiation and CR padding across reads. */
input(p,n)
char *p;
int n;
{
	static int state,cr,verb;
	int i,c,k;
	char reply[3];

	k = 0;
	for (i=0;i<n;i++) {
		c = p[i]&255;
		switch (state) {
		case 0:
			if (c==255) { state = 1; break; }
			if (!(cr && (c==0 || c==10)) && c && c<128)
				p[k++] = c=='\b' ? 0177 : c;
			cr = c==13;
			break;
		case 1:
			/* Some clients send IAC commands instead of control bytes. */
			switch (c) {
			case 236: p[k++] = 004; break;	/* EOF */
			case 237: p[k++] = 032; break;	/* SUSP */
			case 238: p[k++] = 034; break;	/* ABORT */
			case 243: case 244: p[k++] = 003; break; /* BREAK, IP */
			case 247: p[k++] = 0177; break;	/* EC */
			case 248: p[k++] = 025; break;	/* EL */
			}
			verb = c;
			state = c==250 ? 3 : (c>=251 && c<=254 ? 2 : 0);
			break;
		case 2:
			if ((verb==253 && c!=1 && c!=3) || verb==251) {
				reply[0] = 255;
				reply[1] = verb==253 ? 252 : 254;
				reply[2] = c;
				sendall(net,reply,3);
			}
			state = 0;
			break;
		case 3:
			if (c==255) state = 4;
			break;
		case 4:
			state = c==240 ? 0 : 3;
		}
	}
	return k;
}

relay()
{
	long mask;
	int n;
	char buf[128];

	for (;;) {
		mask = (1L<<net) | (1L<<pty);
		if (select(16,&mask,0,300000L)<=0) logout();
		if (mask & (1L<<net)) {
			n = read(net,buf,sizeof buf);
			if (n<=0) logout();
			sendall(pty,buf,input(buf,n));
		}
		if (mask & (1L<<pty)) {
			n = read(pty,buf,sizeof buf);
			if (n<=0) logout();
			sendall(net,buf,n);
		}
	}
}

/* The console occupies slot 1. Never pass a writable utmp to the shell. */
account(active)
{
	static struct utmp record[2];

	if (active) {
		strcpy(record[1].ut_line,slave+5);
		strcpy(record[1].ut_name,"guest");
		time(&record[1].ut_time);
	}
	if (lseek(utmp,(2L+slot)*sizeof(struct utmp),0)<0 ||
	    write(utmp,&record[active],sizeof(struct utmp))!=sizeof(struct utmp))
		fail("utmp");
	close(utmp);
}

logout()
{
	if (relaying) {
		relaying = 0;
		signal(SIGCHLD,SIG_IGN);
		account(0);
	}
	exit(0);
}

login(b)
struct sgttyb *b;
{
	char buf[40];
	struct passwd *pw;
	int n;
	alarm(60);
	sendall(1,"login: ",7);
	n = read(0,buf,sizeof buf);
	if (n!=6 || strncmp(buf,"guest\n",6)) exit(1);
	b->sg_flags &= ~ECHO;
	if (ioctl(0,TIOCSETP,b)<0) exit(1);
	sendall(1,"Password: ",10);
	n = read(0,buf,sizeof buf);
	if (n<2 || n>=sizeof buf || buf[n-1]!='\n') exit(1);
	buf[n-1] = 0;
	pw = getpwnam("guest");
	if (!pw || pw->pw_uid!=100 || pw->pw_gid!=100 ||
	    strcmp(pw->pw_dir,"/user/guest") || !pw->pw_passwd[0] ||
	    pw->pw_passwd[0]=='*' || strcmp(crypt(buf,pw->pw_passwd),pw->pw_passwd))
		exit(1);
	endpwent();
	alarm(0);
}

main()
{
	int n,t,pid,disc,local;
	struct sgttyb b;
	struct tchars tc;
	char *hello = "\377\373\001\377\373\0032.9BSD UNO-11\r\n";

	for (slot=0;slot<2;slot++) {
		master[9] = slave[9] = '0'+slot;
		pty = open(master,2);
		if (pty>=0) break;
	}
	if (slot==2) {
		sendall(1,"Both terminals busy\r\n",21);
		exit(1);
	}
	net = 0;
	close(1);
	close(2);
	if (open("/dev/null",2)!=1 || dup(1)!=2) exit(1);
	utmp = open("/etc/utmp",1);
	if (utmp<0) fail("utmp");
	t = open(slave,2);
	if (t<0) fail(slave);
	disc = NTTYDISC;
	local = LCRTBS|LCRTERA|LCRTKIL|LCTLECH;
	if (ioctl(t,TIOCSETD,&disc)<0 || ioctl(t,TIOCLSET,&local)<0 ||
	    ioctl(t,TIOCGETP,&b)<0 || ioctl(t,TIOCGETC,&tc)<0) fail("tty");
	b.sg_erase = 0177;
	b.sg_kill = 025;
	tc.t_intrc = 003;
	b.sg_flags = CRMOD|XTABS|ANYP|ECHO;
	if (ioctl(t,TIOCSETP,&b)<0 || ioctl(t,TIOCSETC,&tc)<0) fail("tty");
	if (setgid(100)<0 || setuid(100)<0 || getuid()!=100 || getgid()!=100)
		fail("guest");
	umask(077);
	if (chdir("/user/guest")<0) fail("home");
	sendall(net,hello,strlen(hello));
	pid = fork();
	if (pid<0) fail("fork");
	if (pid) {
		close(t);
		relaying = 1;
		signal(SIGPIPE,logout);
		signal(SIGTERM,logout);
		signal(SIGHUP,logout);
		signal(SIGCHLD,logout);
		relay();
	}
	close(net);
	close(pty);
	for (n=0;n<3;n++) {
		close(n);
		if (dup(t)!=n) exit(1);
	}
	close(t);
	/* Only the login and its jobs should receive terminal signals. */
	pid = getpid();
	if (ioctl(0,TIOCSPGRP,&pid)<0 || setpgrp(0,pid)<0) fail("pgrp");
	signal(SIGINT,SIG_DFL);
	signal(SIGQUIT,SIG_DFL);
	signal(SIGTSTP,SIG_IGN);
	login(&b);
	account(1);
	b.sg_flags |= ECHO;
	if (ioctl(0,TIOCSETP,&b)<0) exit(1);
	sendall(1,"\n",1);
	execle("/bin/csh","-csh",0,env);
	exit(1);
}
