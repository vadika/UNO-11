/* Polled UNO-11 Ethernet window. Cache recent LAN peers for concurrent TCP replies. */
#include "param.h"
#include <sys/systm.h>
#include <sys/mbuf.h>
#include <sys/socket.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/in_systm.h>
#include <net/if.h>
#include <netinet/ip.h>
#include <netinet/ip_var.h>
#include <net/route.h>

/* The 1983 compiler typedefs u_char to signed char. */
#define OCTET(c) ((c)&255)
#define UE ((unsigned *)0160000)
#define UETX ((u_char *)0160010)
#define UERX ((u_char *)0164000)
#define MAC ((u_char *)0163002)
#define IP ((u_char *)0163010)
struct ifnet ueif;
static u_char peers[4][10];
static int nextpeer;
int ueoutput();

/* The adapter handles DHCP packets. BSD schedules renewal at T1, then
 * retries at most a minute apart, without blocking the network interrupt. */
uerenew()
{
 unsigned left;

 left = *(unsigned *)0163014;
 if (!left) {
  ueif.if_flags &= ~IFF_UP;
  return;
 }
 if (*(unsigned *)0163016) {
  UE[0] = 3;
  ueif.if_timer = left > 120 ? 60 : (left > 4 ? left/2 : 1);
 } else ueif.if_timer = left > 120 ? 60 : 1;
}

ueattach()
{
	register struct ifnet *ifp = &ueif;
	register struct sockaddr_in *sin;

	if (*(unsigned *)0163000 != 1)
		return;
	sin = (struct sockaddr_in *)&ifp->if_addr;
	sin->sin_family = AF_INET;
	bcopy(IP, &sin->sin_addr, 4);
	ifp->if_net = in_netof(sin->sin_addr);
	ifp->if_host[0] = in_lnaof(sin->sin_addr);
	ifp->if_name = "ue";
	ifp->if_mtu = 576;
	ifp->if_flags = IFF_UP | IFF_RUNNING;
	ifp->if_output = ueoutput;
	if (*(unsigned *)0163014) {
  ifp->if_watchdog = uerenew;
  ifp->if_timer = 1;
 }
 if_attach(ifp);
	if_rtinit(ifp, RTF_UP);
	printf("ue0 %d.%d.%d.%d\n", OCTET(IP[0]), OCTET(IP[1]), OCTET(IP[2]), OCTET(IP[3]));
}

uesame(a,b)
	register u_char *a,*b;
{
	return a[0]==b[0] && a[1]==b[1] && a[2]==b[2] && a[3]==b[3];
}

ueinput()
{
	register u_char *p = UERX;
	register struct mbuf *m;
	struct mbuf *head, **tail;
	register int n = UE[2];
	int s,i;

	if (!n) return;
	s = splimp();
	if (n < 42 || p[12] != 8) goto done;
	if (p[13] == 6 && p[14]==0 && p[15]==1 && p[16]==8 &&
	    p[17]==0 && p[18]==6 && p[19]==4 && p[20]==0 &&
	    p[21]==1 && uesame(p+38,IP)) {
		bcopy(p+6,UETX,6);
		bcopy(MAC,UETX+6,6);
		bcopy(p+12,UETX+12,10);
		UETX[21] = 2;
		bcopy(MAC,UETX+22,6);
		bcopy(IP,UETX+28,4);
		bcopy(p+22,UETX+32,10);
		UE[1] = 42;
		UE[0] = 1;
		goto done;
	}
	if (n<54 || p[13] || p[14]!=0x45 || p[23]!=6 ||
	    (p[20]&0x3f) || p[21] || !uesame(p+30,IP) ||
	    p[36] || p[37]!=23 || IF_QFULL(&ipintrq)) goto done;
	if (OCTET(p[16])>5 || p[16]*256+OCTET(p[17])>n-14) goto done;
	n = p[16]*256+OCTET(p[17]);
	if (n<40 || (OCTET(p[46])>>4)<5 || (OCTET(p[46])>>4)*4+20>n) goto done;
	for (i=0;i<4;i++) if (uesame(p+26,peers[i]+6)) break;
	if (i==4) {
		i=nextpeer;
		nextpeer=(nextpeer+1)&3;
	}
	bcopy(p+6,peers[i],6);
	bcopy(p+26,peers[i]+6,4);
	p += 14;
	head = 0;
	tail = &head;
	while (n) {
		MGET(m,M_DONTWAIT);
		if (!m) {
			if (head) m_freem(head);
			ueif.if_ierrors++;
			goto done;
		}
		*tail = m;
		tail = &m->m_next;
		m->m_next = 0;
		m->m_off = MMINOFF;
		m->m_len = n>MLEN ? MLEN : n;
		bcopy(p, mtod(m,caddr_t), (unsigned)m->m_len);
		p += m->m_len;
		n -= m->m_len;
	}
	IF_ENQUEUE(&ipintrq,head);
	ueif.if_ipackets++;
done:
	UE[0] = 2;
	splx(s);
}

ueoutput(ifp,head,dst)
	struct ifnet *ifp;
	struct mbuf *head;
	struct sockaddr_in *dst;
{
	register struct mbuf *m;
	register int n = 14;
	int i,s = splimp(), err = EHOSTUNREACH;
	MAPSAVE();
	for (i=0;i<4;i++) if (uesame(&dst->sin_addr,peers[i]+6)) break;
	if (dst->sin_family == AF_INET && i<4) {
		bcopy(peers[i],UETX,6);
		bcopy(MAC,UETX+6,6);
		UETX[12] = 8;
		UETX[13] = 0;
		for (m=head; m; m=m->m_next) {
			if (m->m_len > 1514-n) break;
			bcopy(mtod(m,caddr_t),UETX+n,(unsigned)m->m_len);
			n += m->m_len;
		}
		if (!m) {
			UE[1] = n;
			UE[0] = 1;
			ifp->if_opackets++;
			err = 0;
		}
	}
	m_freem(head);
	MAPREST();
	splx(s);
	return err;
}
