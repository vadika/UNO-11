"""Cross-build the August 1985 network kernel in the stock 2.9BSD guest."""
from pathlib import Path
import re, struct, subprocess
import bsd

OUT=Path('build/net44')
PATCH='https://www.tuhs.org/Archive/Distributions/UCB/2BSD/2.9-derivatives/2.9BSD-Patch/'
SHA='e0ce6d64c79d8922e9a3df01cc53d7fa7d564fb2dfd194d216ceb03c582dd401'
BANNER='2.9BSD UNO-11 PDP-11/44 UCB_NET'

# CARTO overlay groups, for the RK05, console, PTYs, loopback and Ethernet.
BASE='''alloc bio clock dkleave fio iget machdep main malloc mem nami partab pipe
prf prim proto rdwri sig slp subr sys sys1 sys2 sys3 sys4 sysent syslocal text
trap ureg rk ip_input ip_output vers param'''
OVERLAYS=['tty ttynew ttyold kl','mbuf11 af acct','ipc route mbuf in in_cksum',
          'tcp_usrreq tcp_input tcp_output','ioctl ip_icmp in_pcb',
          'if if_loop udp_usrreq raw_cb raw_ip raw_usrreq',
          'socket socketsubr tcp_debug tcp_subr tcp_timer']

def file(data,mode=0o100644):
    return mode,0,0,data

def configure(name,data):
    if name=='whoami.h':return data.replace(b'/* #define\tNONFP',b'#define\tNONFP')
    if name in 'vv.h xp.h dz.h tm.h dr.h lp.h rl.h pty.h'.split():
        return re.sub(rb'(#define\s+N[A-Z]+\s+)\d+',rb'\g<1>0',data)
    # CARTO has no RK reboot assembly. Keep the normal reboot(2) ABI and
    # hand off to the emulator only after all queued RK writes finish.
    if name=='sysent.c':
        return data.replace(b'#define\treboot\t\tnosys',b'int reboot();')
    if name=='rk.c':
        return data+b"""
#include <sys/reboot.h>
reboot()
{
    struct args { dev_t unit; int flags; } *ap;
    if (!suser()) return;
    ap = (struct args *)u.u_ap;
    if (ap->unit != rootdev || (ap->flags & RB_DUMP)) {
        u.u_error = EINVAL;
        return;
    }
    if (!(ap->flags & RB_NOSYNC)) update();
    while (rktab.b_actf) delay(1000L);
    spl7();
    *(unsigned *)0177520 = (ap->flags & RB_HALT) ? 2 : 1;
}
"""
    if name=='rk.h':return b'#define NRK 3\n#define RK_DKN 0\n'
    if name=='ioconf.c':
        data=re.sub(rb'makedev\(6,[01]\)',b'makedev(0,0)',data)
        return data.replace(b'(daddr_t) 0;',b'(daddr_t) 4000;').replace(b'= 3200;',b'= 872;')
    # The stock assembler, linker and loader support seven overlays.
    if name=='a.out.h':return data.replace(b'NOVL\t15',b'NOVL\t7')
    if name=='l.s':return data.replace(b'.=.+40',b'.=.+20')
    # Loopback has no network DMA, so give the extra space to processes.
    if name=='mbuf11.c':
        return data.replace(b'IOSIZE  8192',b'IOSIZE  0').replace(b'NMBUFS  60',b'NMBUFS  32')
    if name=='param.c':
        return data.replace(b'(12 + (2 * MAXUSERS))',b'24').replace(b'NMOUNT\t7',b'NMOUNT\t3')
    if name=='vers.c':return ('char sccs[]="2.9BSD"; char version[]="'+BANNER+'\\n";\n').encode()
    return data

def sources(tape):
    groups=OVERLAYS.copy()
    groups[1]+=" tty_pty"
    groups[5]+=" if_ue"
    files={'':bsd.DIR}
    def put(name,path):
        files[name]=file(configure(name,tape.extractfile(path).read()))
    for item in sorted(tape,key=lambda m:m.name):
        name=item.name.removeprefix('include/')
        if name!=item.name and name and len(Path(name).name)<=14:
            if item.isdir():files[name]=bsd.DIR
            elif name.endswith(('.h','.m')):put(name,item)
        if item.name.startswith('sys/CARTO/') and item.name.endswith('.h'):
            put(Path(item.name).name,item)
    for name in 'l.s boot.s :splfix.spl :comm-to-bss genassym.c'.split():
        put(name,'sys/CARTO/'+name)
    put('mch.s','sys/sys/mch.s')
    put('cksum-fix','sys/net/cksum-fix')
    # 1983 cc predates void. The kernel uses it for discarded return values.
    flags='-Dvoid=int -DKERNEL -Dpdp11 -I. '
    sh=['cc -O '+flags+'genassym.c','./a.out >assym.s']
    for n in ('l','mch','boot'):
        assym='assym.s ' if n=='mch' else ''
        sh += [f'/lib/cpp -P -DKERNEL -Dpdp11 -I. {n}.s >{n}.i',f'as -V -o {n}.o {assym}{n}.i']
    names=set(tape.getnames())
    for n in ('c ioconf '+BASE+' '+' '.join(groups)).split():
        if n=='if_ue':files['if_ue.c']=file(Path('tests/if_ue.c').read_bytes())
        else:put(n+'.c',next(f'sys/{d}/{n}.c' for d in ('CARTO','sys','dev','net') if f'sys/{d}/{n}.c' in names))
        opt='-DMAXUSERS=1 ' if n=='param' else ''
        sh.append(f'cc -O -V {flags}-S {opt}{n}.c')
        if n=='in_cksum':sh.append('ed - in_cksum.s <cksum-fix >/dev/null')
        edit=':comm-to-bss' if n=='param' else ':splfix.spl'
        sh += [f'ed - {n}.s <{edit} >/dev/null',f'as -V - -o {n}.o {n}.s',f'rm {n}.s']
    def objs(group):return ' '.join(n+'.o' for n in group.split())
    link='ld -X -i -o unix l.o mch.o c.o ioconf.o boot.o '
    sh.append(link+''.join('-Z '+objs(s)+' ' for s in groups)+'-L '+objs(BASE))
    sh+=['size unix','cd tools']
    files['tools']=bsd.DIR
    files['test']=bsd.DIR
    files['pty.h']=file(b'#define NPTY 2\n')
    def patch(name,old,new):
        data=files[name][-1]
        assert data.count(old)==1,(name,old)
        files[name]=file(data.replace(old,new))
    patch('param.c',b'NBUF\t24',b'NBUF\t12')
    # Match the three-part swap allocator. Reserve just as much space as
    # before, but allow 32 KiB and the user area to occupy separate holes.
    sys1=files['sys1.c'][-1]
    start=sys1.index(b'if ((a = malloc(swapmap, ctod(maxmem))) == 0)')
    end=sys1.index(b'a = 0;',start)
    patch('sys1.c',sys1[start:end],b"""{
        memaddr slot[3];
        int data = ctod(stoc(4));
        int large = ctod(maxmem) - data - ctod(USIZE);
        if (!malloc3(swapmap, large, data, ctod(USIZE), slot)) {
            u.u_error = ENOMEM;
            goto out;
        }
        mfree(swapmap, ctod(USIZE), slot[2]);
        mfree(swapmap, data, slot[1]);
        mfree(swapmap, large, slot[0]);
    }
    """)
    # The disabled network trace still allocates its ring in 64-byte clicks.
    patch('syslocal.c',b'nlsize = 01000;',b'nlsize = 16;')
    patch('syslocal.c',b'loattach();',b'loattach(); ueattach();')
    patch('syslocal.c',b'ipintr();',b'{ ueinput(); ipintr(); }')
    # Idle systems can have an empty callout queue for the entire lease.
    clock=files['clock.c'][-1]
    start=clock.index(b'#ifdef  UCB_NET',clock.index(b'if(callout[0].c_func == NULL)'))
    timers=clock[start:clock.index(b'#endif',start)+6]
    patch('clock.c',timers,b'')
    idle=b'\t\tif(callout[0].c_func == NULL)'
    patch('clock.c',idle,timers.replace(b'if(!netoff) {',
          b'if(!netoff) {\n if (*(unsigned *)0160004) schednetisr(NETISR_IP);')+b'\n'+idle)
    put('test/select.s','lib/libc/net/select.s')
    put('test/setpgrp.s','lib/libc/pdp/setpgrp.s')
    put('test/wait2.s','lib/libc/pdp/wait2.s')
    files['test/inetd.c']=file(Path('tests/inetd.c').read_bytes())
    files['test/telnetd.c']=file(Path('tests/telnetd.c').read_bytes())
    files['test/arcade.c']=file(Path('tests/arcade.c').read_bytes())
    files['test/netinfo.c']=file(Path('tests/netinfo.c').read_bytes())
    with bsd.archive('usr.tar.gz',bsd.USR_SHA) as usr:
        for name in ('cc.c','fgrep.c'):
            files['tools/'+name]=file(usr.extractfile('./src/cmd/'+name).read())
        for name in ('main.c','yyerror.c'):
            files['tools/'+name]=file(usr.extractfile('./src/cmd/yacc/lib/'+name).read())
    # The original driver consumes -i without passing it to ld.
    patch('tools/cc.c',b'iflag++;\n\t\t\tbreak;',b'iflag++;\n\t\t\tgoto passa;')
    patch('tools/yyerror.c',b'fpprint(stderr',b'fprintf(stderr')
    # Keep trie pointers stable while growing in 512-byte chunks instead of
    # reserving 6000 nodes for every search.
    patch('tools/fgrep.c',b'} w[MAXSIZ], *smax, *q;',b"""} w[1], *smax, *q;

struct words *more()
{
    static int used=1, left;
    static struct words *p;
    char *calloc();

    if (used++ >= MAXSIZ) overflo();
    if (!left) {
        p = (struct words *)calloc(64, sizeof *p);
        if (!p) overflo();
        left = 64;
    }
    left--;
    return smax = p++;
}""")
    fgrep=files['tools/fgrep.c'][-1]
    fgrep,n=re.subn(rb'if \(smax >= &w\[MAXSIZ - ?1\]\) overflo\(\);\s*',b'',fgrep)
    assert n==fgrep.count(b'++smax')==4
    files['tools/fgrep.c']=file(fgrep.replace(b'++smax',b'more()').replace(b'%5ld:',b'%ld:'))
    # The compiler must run on the 11/40 bootstrap guest. Its output runs on the 11/44.
    sh+=['cc -O -DMENLO_OVLY -n -s -o cc cc.c',
         './cc -O -c main.c yyerror.c','ar rc liby.a main.o yyerror.o',
         './cc -O -i -s -o fgrep fgrep.c','cd ../test',
         '../tools/cc -O -i -s -o tcptest loop.c *.s',
         '../tools/cc -O -i -s -o reef arcade.c select.s',
         '../tools/cc -O -i -s -o ifconfig netinfo.c',
         '../tools/cc -O -i -s -o telnetd telnetd.c select.s setpgrp.s',
         '../tools/cc -O -i -s -o inetd inetd.c *.s','sync']
    files['makeit']=file(('\n'.join(sh)+'\n').encode())
    files['test/loop.c']=file(Path('tests/loop.c').read_bytes())
    for n in ('socket','accept','connect','hton'):
        put(f'test/{n}.s',f'lib/libc/net/{n}.s')
    return files

def extract(fs,path):
    # Inverse of mkfs for files with four direct and one indirect block.
    def block(n):return fs[n*1024:(n+1)*1024]
    def inode(i):
        pos=2048+(i-1)*64
        hi,lo=struct.unpack_from('<HH',fs,pos+8)
        blocks=[struct.unpack_from('<H',fs,pos+13+j*3)[0] for j in range(5)]
        if blocks[4]:blocks=blocks[:4]+list(struct.unpack('<512H',block(blocks[4]))[1::2])
        return b''.join(map(block,blocks))[:hi*65536+lo]
    data=inode(2)
    for part in path.split('/'):
        entries={n.rstrip(b'\0'):i for i,n in struct.iter_unpack('<H14s',data) if i}
        data=inode(entries[part.encode()])
    return data

def build():
    with bsd.archive('2.9BSD-30aug85.gz',SHA,PATCH) as t:
        files=sources(t)
    scratch=OUT/'cc.bin'
    raw=bytearray((bsd.OUT/'packs.bin').read_bytes())
    raw[2*bsd.PACK:3*bsd.PACK]=bsd.mkfs(files,2436)
    scratch.write_bytes(raw)
    # Generate the /unix symbol cache on the disposable compiler disk.
    bsd.boot(scratch,[('cd /user',''),('sh makeit','total text, overlays:'),
                      ('cp unix /unix',''),('ps -U',''),
                      ('cp /etc/psdatabase psdatabase',''),('sync','')],timeout=150)
    fs=subprocess.check_output(['build/host','--rk2',scratch])
    kernel=extract(fs,'unix')
    (OUT/'unix').write_bytes(kernel)
    extra={'nettest':bsd.DIR,'bin/tcptest':file(extract(fs,'test/tcptest'),0o100755),
           'usr/lib/liby.a':file(extract(fs,'tools/liby.a')),
           'bin/cc':file(extract(fs,'tools/cc'),0o100755),
           'bin/fgrep':file(extract(fs,'tools/fgrep'),0o100755),
           'etc/psdatabase':file(extract(fs,'psdatabase'))}
    inetd=extract(fs,'test/inetd')
    (OUT/'inetd').write_bytes(inetd)
    daemon=extract(fs,'test/telnetd')
    (OUT/'telnetd').write_bytes(daemon)
    extra.update({'bin/ifconfig':file(extract(fs,'test/ifconfig'),0o104755),
                  'bin/netstat':(0,0,0,'bin/ifconfig'),
                  'bin/dmesg':(0,0,0,'bin/ifconfig'),
                  'etc/inetd':file(inetd,0o100700),
                  'etc/inetd.conf':file(b'23 stream tcp nowait root /usr/net44/telnetd telnetd\n'),
                  'usr/games/reef':file(extract(fs,'test/reef'),0o100755),
                  'usr/net44/telnetd':file(daemon,0o100700),
                  'dev/ptyp0':(0o20600,0,0,24*256),'dev/ttyp0':(0o20600,0,0,25*256),
                  'dev/ptyp1':(0o20600,0,0,24*256+1),'dev/ttyp1':(0o20600,0,0,25*256+1)})
    extra.update({'net'+n:v for n,v in files.items() if n.startswith('test/')})
    (OUT/'packs.bin').write_bytes(bsd.build(kernel,extra))

if __name__=='__main__':
    bsd.build()
    build()
