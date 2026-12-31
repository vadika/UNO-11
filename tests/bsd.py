"""Build three RK05 packs from the original 2.9BSD tar files."""
import hashlib, os, select, shutil, struct, subprocess, tarfile, time, urllib.request, zlib
from pathlib import Path

OUT=Path('build/bsd')
URL='https://www.tuhs.org/Archive/Distributions/UCB/2BSD/2.9BSD/'
GAMES='arithmetic backgammon bj chess cubic moo reversi snake snscore ttt wump'.split()
USR_SHA='f2b0ad29bd71991dc682f3ce6dc507e4cf3c3327d8e8315a438fa6235ef7b2ef'
BLOCK=1024
PACK=4872*512
def archive(name,digest,url=URL):
    path=OUT/name
    if not path.exists():
        path.write_bytes(urllib.request.urlopen(url+name,timeout=60).read())
    if hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
        raise ValueError('Bad distribution archive: '+name)
    return tarfile.open(path)

def words(*v):
    return struct.pack('<'+'H'*len(v),*v)

def longword(v):
    return words(v>>16,v&65535)

def entry(i,name):
    if len(name)>14:raise ValueError(name)
    return struct.pack('<H14s',i,name.encode())

def mkfs(files,size,boot=b''):
    disk=bytearray(PACK)
    disk[:len(boot)]=boot
    nodes={'':2}
    children={'':[]}
    links={2:2}
    for path in sorted(files,key=lambda p:files[p][0]==0):
        if not path:continue
        parent,_,name=path.rpartition('/')
        mode,uid,gid,value=files[path]
        if mode==0:
            i=nodes[value]
            links[i]+=1
        else:
            i=len(links)+2
            links[i]=1
            if mode&0o170000==0o40000:
                children[path]=[]
                links[i]+=1
                links[nodes[parent]]+=1
        nodes[path]=i
        children[parent].append(entry(i,name))
    isize=2+(len(links)+160)//16
    free=isize
    def alloc(data):
        nonlocal free
        if free>=size:raise ValueError('volume full: '+path)
        disk[free*BLOCK:free*BLOCK+len(data)]=data
        free+=1
        return free-1
    stamp=longword(400000000)
    disk[2048:2050]=words(0o100000)  # reserved bad-block inode
    for path,(mode,uid,gid,data) in files.items():
        if mode==0:continue
        i=nodes[path]
        if path in children:
            data=entry(i,'.')+entry(nodes[path.rpartition('/')[0]],'..')+b''.join(children[path])
        if isinstance(data,int):
            addr=[data]
            length=0
        else:
            length=len(data)
            addr=[alloc(data[j:j+BLOCK]) for j in range(0,length,BLOCK)]
            if len(addr)>260:raise ValueError(path)
            if len(addr)>4:
                addr=addr[:4]+[alloc(b''.join(map(longword,addr[4:])))]
        a=b''.join(b'\0'+words(v) for v in addr)
        pos=2*BLOCK+(i-1)*64
        disk[pos:pos+64]=words(mode,links[i],uid,gid)+longword(length)+a.ljust(40,b'\0')+stamp*3
    # Free blocks form a stack, with the next stack stored in its bottom block.
    stack=[0]
    def freelist():
        return words(len(stack))+b''.join(map(longword,stack))
    for j in range(size-1,free-1,-1):
        if len(stack)==50:
            disk[j*BLOCK:j*BLOCK+202]=freelist()
            stack=[]
        stack.append(j)
    unused=(isize-2)*16-len(links)-1
    sb=words(isize)+longword(size)+freelist().ljust(202,b'\0')+bytes(206)
    sb+=stamp+longword(size-free)+words(unused,1,12)
    disk[BLOCK:BLOCK+len(sb)]=sb
    print(f'{free}/{size} KiB used, {unused} free inodes')
    return disk

DIR=(0o40755,0,0,b'')
def tree(t,keep):
    files={'':DIR}
    for m in t:
        path=m.name.removeprefix('./').rstrip('/')
        if not path or not keep(path):continue
        if m.isdir():files[path]=(0o40000|m.mode,m.uid,m.gid,b'')
        elif m.islnk() and m.linkname.removeprefix('./') in files:
            files[path]=(0,0,0,m.linkname.removeprefix('./'))
        else:files[path]=(0o100000|m.mode,m.uid,m.gid,t.extractfile(m).read())
    return files

def strip_programs(files,paths):
    # Some tape executables have stale bytes past the load image even with no symbols.
    for path in paths:
        *meta,data=files[path]
        h=struct.unpack_from('<16H',data)
        end=16+h[1]+h[2]
        if h[0] in (0o430,0o431):end+=16+sum(h[9:])
        if h[0] not in (0o407,0o410,0o411,0o430,0o431) or h[7]!=1 or end+h[4]>len(data):
            raise ValueError('unexpected executable: '+path)
        files[path]=(*meta,data[:8]+words(0)+data[10:end])

def build(kernel=None, extras=None):
    OUT.mkdir(parents=True,exist_ok=True)
    with archive('root.tar.gz','b3ee7908be3dbfd8a49f8319dbb3abaf599c063a3c768b5c282044f81b7183b8') as t:
        root=tree(t,lambda p:p not in ('hkunix','rlunix','rpunix','xpunix'))
    # Rebuild ps symbols from this kernel. The tape cache predates it.
    del root['etc/psdatabase']
    root['etc/dtab']=(0o100644,0,0,b'rk ? 177400 220 5 rkio ; RK05\n')
    # init runs rc on exit from the single-user shell. Only the first
    # startup script to mount the packs should reset the mount table.
    mounts=b'if test ! -d /usr/bin\nthen\ncp /dev/null /etc/mtab\nmount -a\nfi\n'
    root['.profile']=(0o100644,0,0,b'PATH=/bin:/etc:/usr/bin:/usr/ucb:.\nTERM=vt100; export PATH TERM\nstty new 9600 crt nl0 cr0 erase \x7f kill \x15 intr \x03\n'+mounts)
    *meta,rc=root['etc/rc']
    start=rc.index(b'cp /dev/null /etc/mtab')
    end=rc.index(b'/usr/lib/ex3.7preserve')
    root['etc/rc']=(*meta,rc[:start]+mounts+rc[end:])
    *meta,login=root['.login']
    root['.login']=(*meta,login.replace(b'stty cr2 nl2 new',
        b'stty 9600 dec nl0 cr0\n\tunsetenv TERMCAP\n\tsetenv TERM vt100'))
    if kernel:
        root.update(extras)
        root['unix']=(0o100755,0,0,kernel)
        root['rkunix']=(0,0,0,'unix')
        # The 0431 loader relocates to 192 KiB. Keep it at 128 KiB
        # only when the entire resident kernel fits below that address.
        h=struct.unpack_from('<16H',kernel)
        if h[0]!=0o431 or h[1]+h[2]+h[3]+sum(h[9:])>127*1024:
            raise ValueError('kernel overlaps bootstrap')
        before=words(0o4767,0o175650,0o5700,0o2004)
        after=words(0o5000,0o240,0o5700,0o2004)
        *meta,boot=root['boot']
        if boot.count(before)!=1:raise ValueError('unexpected boot relocation')
        root['boot']=(*meta,boot.replace(before,after))
    loader=root['mdec/rkuboot'][3]
    for path in ['usr','user','mnt','tmp','dev']:root.setdefault(path,DIR)
    for path,major,minor in [('console',0,0),('mem',8,0),('kmem',8,1),('null',8,2),('tty',17,0)]:
        root['dev/'+path]=(0o20666 if path in ('null','tty') else 0o20600,0,0,256*major+minor)
    for i in range(3):
        root[f'dev/rk{i}']=(0o60600,0,0,i)
        root[f'dev/rrk{i}']=(0o20600,0,0,9*256+i)
    root['dev/swap']=(0,0,0,'dev/rk0')
    root['etc/fstab']=(0o100644,0,0,b'/dev/rk0:/:rw:1:1\n/dev/rk1:/usr:rw:1:2\n/dev/rk2:/user:rw:1:2\n')
    user={'':DIR}
    telnetd=root.pop('usr/net44/telnetd',None)
    arcade=root.pop('usr/games/reef',None)
    root['etc/ttys']=(0o100644,0,0,b'34console\n'+(b'00ttyp0\n00ttyp1\n' if telnetd else b''))
    if telnetd:
        *meta,profile=root['.profile']
        root['.profile']=(*meta,profile+b'if ifconfig ue0 >/dev/null\nthen\n/etc/inetd\nfi\n')
        # Keep the distribution's system UIDs without its sample logins.
        *meta,data=root['etc/passwd']
        accounts=[]
        for line in data.splitlines():
            fields=line.split(b':')
            if fields[0]!=b'root':
                if not 1<=int(fields[2])<=7:continue
                fields[1]=b'*'
            accounts.append(b':'.join(fields))
        root['etc/passwd']=(*meta,b'\n'.join(accounts)+b'\n')
        # Set the guest password locally at the USB console.
        for path,entry in [('etc/passwd',b'guest:*:100:100:Guest:/user/guest:/bin/csh\n'),
                           ('etc/group',b'guest:*:100:guest\n')]:
            *meta,data=root[path]
            root[path]=(*meta,data+entry)
        user['guest']=(0o40700,100,100,b'')
        user['guest/.cshrc']=(0o100600,100,100,b'set path = ( /bin /usr/bin /usr/ucb /etc /usr/games )\n')
    with archive('usr.tar.gz',USR_SHA) as t:
        libs=set()
        if telnetd:
            libs={'lib/'+name for name in ('ex3.7strings lex lex/ncform libln.a yaccpar '
                  'pi1.2strings how_pi npx_header libF77.a libU77.a libI77.a').split()}
            # /bin/vi, ex, view and e are hard links to edit. Keep csh's smaller private data.
            for name in ('ex','adb','make','restor'):
                path='bin/edit' if name=='ex' else 'bin/'+name
                root[path]=(*root[path][:3],t.extractfile('./70/'+name).read())
            # A sticky editor would retain 147 swap blocks after its last exit.
            mode,*entry=root['bin/edit']
            root['bin/edit']=(mode & ~0o1000,*entry)
            strip_programs(root,'bin/edit bin/df bin/chown bin/rmdir bin/newgrp bin/yes'.split())
        usr=tree(t,lambda p:p in ('bin','lib','tmp','adm','ucb','lib/libm.a','lib/libtermlib.a',
                   'lib/libcurses.a','lib/libtermcap.a','ucb/w','ucb/uptime','ucb/clear',
                   'ucb/whoami','ucb/more','ucb/head','ucb/strings','ucb/which','ucb/tset','ucb/vmstat') or p.startswith(('include/','bin/')) or p=='include'
                   or p in libs)
        if arcade:
            usr['games']=usr['games/lib']=DIR
            for name in GAMES:
                data=t.extractfile('./games/'+name).read()
                usr['games/'+name]=(0o100755,0,0,data)
            usr['games/ttt.k']=(0o100644,100,100,t.extractfile('./games/ttt.k').read())
            usr['games/lib/snakerawscores']=(0o100644,100,100,b'')
            usr['games/reef']=arcade
            usr['games/quarry']=(0,0,0,'games/reef')
            for name in GAMES+['reef','quarry']:
                usr['bin/'+name]=(0,0,0,'games/'+name)
    if telnetd:
        usr['lib/liby.a']=root.pop('usr/lib/liby.a')
        strip_programs(usr,'bin/pix bin/remind bin/delrem bin/prfile bin/ovadb bin/crypt bin/login games/wump ucb/w'.split())
        usr['net44']=(0o40700,0,0,b'')
        usr['net44/telnetd']=telnetd
    packs=mkfs(root,2000,loader)+mkfs(usr,2436)+mkfs(user,2436)
    pages=len(packs)//4096
    header=struct.pack('<IIH',0x394b5250,1,pages)+words(*range(pages))
    checkpoint=header+struct.pack('<I',zlib.crc32(header))
    image=packs.ljust(1880*4096,b'\xff')+checkpoint
    image=image.ljust(0x780000,b'\xff')
    if kernel:return image
    path=OUT/'fresh.bin'
    path.write_bytes(image)
    path.replace(OUT/'packs.bin')

def boot(path,commands,host='build/host',banner='Berkeley UNIX (Rev. 2.9.1)',timeout=30):
    p=subprocess.Popen([host,path],stdin=-1,stdout=-1)
    def expect(prompt):
        result=b''
        end=time.monotonic()+timeout
        while not result.endswith(prompt):
            if time.monotonic()>end or p.poll() is not None:raise RuntimeError(result[-400:])
            if select.select([p.stdout],[],[],.2)[0]:result+=os.read(p.stdout.fileno(),4096)
        return result.replace(b'\r',b'').decode('ascii','replace')
    try:
        expect(b': ')
        for cmd,check in [('rk(0,0)rkunix',banner),*commands]:
            p.stdin.write(cmd.encode()+b'\r');p.stdin.flush()
            result=expect(b'# ')
            if cmd.startswith('rk(') and ('rk 0 csr 177400 vector 220 attached' not in result or 'ERROR' in result):
                raise RuntimeError(result)
            if check not in result or (not check and result!=cmd+'\n# '):
                raise RuntimeError(result)
            if 'FIX?' in result or 'SALVAGE?' in result:raise RuntimeError(result)
    finally:
        p.terminate();p.wait()

def verify():
    path=OUT/'verify.bin'
    shutil.copyfile(OUT/'packs.bin',path)
    # Give the kernel a nonzero load sample. Fractional output used to
    # loop in the guest FP simulator after a user-mode RTI lost the N bit.
    boot(path,[('yes >/dev/null &','\n'),('sleep 6',''),
               ('uptime','load average:'),('w','login@'),('vmstat','US NI SY ID'),
               ('kill $!',''),('ps ax','/etc/init'),('df -i','/dev/rk2'),('echo Testx\x7fOK','\nTestOK\n'),
               ('echo rk1 > /usr/tmp/test',''),('echo rk2 > /user/test',''),('sync','')])
    boot(path,[('cd /tmp',''),("echo 'main(){printf(\"%.2f\",.75);}' > fp.c",''),
               ('cc -f fp.c',''),('./a.out','0.75'),('cat /usr/tmp/test /user/test','\nrk1\nrk2\n'),('sync',''),
               *((f'fsck -n /dev/rrk{i}','Phase 5') for i in range(3))])
    path.unlink()
    print('PASS 2.9BSD C build, shell, uptime, w, vmstat, ps, df, three RK05 filesystems and persistence')

if __name__=='__main__':
    build()
    verify()
