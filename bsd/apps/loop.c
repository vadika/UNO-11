/* 2.9BSD's early socket ABI binds the address at creation time.
 * accept turns the listening descriptor into the connected socket. */
int proto[] = {2,6};
struct addr {
	int family,port;
	char ip[4],pad[8];
} addr;
char buf[20];
extern int errno;
fail(s)
char *s;
{
	printf("%s error %d\n",s,errno);
	exit(1);
}
main()
{
	int fd,s,p,status;
	addr.family = 2;
	addr.port = htons(2345);
	addr.ip[0] = 127;
	addr.ip[3] = 1;
	s = socket(1,proto,&addr,2);
	if(s<0) fail("listen");
	p = fork();
	if(p<0) fail("fork");
	if(!p) {
		close(s);
		fd = socket(1,proto,0,0);
		if(fd<0) fail("socket");
		if(connect(fd,&addr)<0) fail("connect");
		if(write(fd,"ping",4)!=4) fail("send");
		if(read(fd,buf,4)!=4 || strcmp(buf,"pong")) fail("reply");
		exit(0);
	}
	if(accept(s,0)<0) fail("accept");
	if(read(s,buf,4)!=4 || strcmp(buf,"ping")) fail("request");
	if(write(s,"pong",4)!=4) fail("answer");
	if(wait(&status)!=p || status) fail("child");
	printf("PASS TCP loopback\n");
	exit(0);
}
