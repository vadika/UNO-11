: "1983 cc predates void. The kernel uses it for discarded return values."
set -e
cpp="-DKERNEL -Dpdp11 -Iinclude"
cc -O -Dvoid=int $cpp conf/genassym.c
./a.out >assym.s
/lib/cpp -P $cpp conf/l.s >l.i
/lib/cpp -P $cpp kern/mch.s >mch.i
/lib/cpp -P $cpp conf/boot.s >boot.i
as -V -o l.o l.i
as -V -o mch.o assym.s mch.i
as -V -o boot.o boot.i

: "The Berkeley ed scripts postprocess the compiler's assembly for overlays."
for src in conf/c.c conf/ioconf.c conf/vers.c kern/*.c dev/*.c net/*.c
do
	name=`basename $src .c`
	cc -O -V -Dvoid=int $cpp -S $src
	case "$name" in
	in_cksum) ed - in_cksum.s <conf/cksum-fix.ed >/dev/null ;;
	esac
	ed - $name.s <conf/splfix.ed >/dev/null
	as -V - -o $name.o $name.s
	rm $name.s
done
cc -O -V -Dvoid=int $cpp -S -DMAXUSERS=1 conf/param.c
ed - param.s <conf/comm-to-bss.ed >/dev/null
as -V - -o param.o param.s

: "Seven 8 KiB overlays, followed by the resident kernel."
ld -X -i -o unix l.o mch.o c.o ioconf.o boot.o \
	-Z tty.o ttynew.o ttyold.o kl.o \
	-Z mbuf11.o af.o acct.o tty_pty.o \
	-Z ipc.o route.o mbuf.o in.o in_cksum.o \
	-Z tcp_usrreq.o tcp_input.o tcp_output.o \
	-Z ioctl.o ip_icmp.o in_pcb.o \
	-Z if.o if_loop.o udp_usrreq.o raw_cb.o raw_ip.o raw_usrreq.o if_ue.o \
	-Z socket.o socketsubr.o tcp_debug.o tcp_subr.o tcp_timer.o \
	-L alloc.o bio.o clock.o dkleave.o fio.o iget.o machdep.o main.o \
	malloc.o mem.o nami.o partab.o pipe.o prf.o prim.o proto.o rdwri.o \
	sig.o slp.o subr.o sys.o sys1.o sys2.o sys3.o sys4.o sysent.o \
	syslocal.o text.o trap.o ureg.o rk.o ip_input.o ip_output.o vers.o param.o
size unix
