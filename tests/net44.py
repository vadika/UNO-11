"""Test the 11/44 Telnet login through loopback-only Ethernet forwarding."""
import os, re, secrets, select, shutil, socket, subprocess, time
from pathlib import Path
from guest import boot

OUT=Path('build/net44')

def expect(stream,end,*,screen=False):
    data=b''
    deadline=time.monotonic()+12
    while not (end in data if screen else data.endswith(end)):
        if time.monotonic()>deadline:raise TimeoutError(end)
        if select.select([stream],[],[],.25)[0]:
            part=os.read(stream.fileno(),4096)
            if not part:raise EOFError(end)
            data+=part
    return data

def verify_jobs(s):
    for stop,intr in [(b'\x1a',b'\x03'),(b'\xff\xed',b'\xff\xf4')]:
        s.sendall(b'cat -u\r\n')
        expect(s,b'cat -u\r\n')
        s.sendall(b'active\r\n')
        expect(s,b'active\r\nactive\r\n')
        s.sendall(stop)
        assert b'Stopped' in expect(s,b'% ')
        s.sendall(b'jobs\r\n')
        assert re.search(rb'Stopped +cat',expect(s,b'% '))
        s.sendall(b'fg\r\n')
        expect(s,b'cat -u\r\n')
        s.sendall(intr)
        assert b'^C' in expect(s,b'% ')
    s.sendall(b'echo discarded\xff\xf8echo ready\r\n')
    assert b'\r\nready\r\n' in expect(s,b'% ')

def verify_games(s):
    s.sendall(b'snscore\r\n')
    assert b'Snake players scores' in expect(s,b'% ')
    s.sendall(b'snake\r\n')
    expect(s,b'-----',screen=True)
    s.sendall(b'hx')
    assert b'You made' in expect(s,b'% ')
    s.sendall(b'reef\r\n')
    expect(s,b'Q quit',screen=True)
    s.sendall(b'saaw')
    expect(s,b'Land 3',screen=True)
    s.sendall(b'q')
    expect(s,b'% ')
    s.sendall(b'quarry\r\n')
    expect(s,b'Q quit',screen=True)
    s.sendall(b'\x1b')
    expect(s,b'[]',screen=True)
    s.sendall(b'\x1b[Dwp')
    expect(s,b'Paused   P resume')
    assert not select.select([s],[],[],1.5)[0], 'paused game still sending data'
    s.sendall(b'p ')
    expect(s,b'##',screen=True)
    s.sendall(b'q')
    expect(s,b'% ')

def verify_tools(console):
    console(b'cd /user')
    console(b"""echo 'main(){printf("split OK");}' > hello.c""")
    console(b"echo 'all: hello.c' > Makefile; echo '\tcc -i -o hello hello.c' >> Makefile")
    assert b'split OK' in console(b'make; ./hello')
    assert b'0000000 000411' in console(b'od -o hello | head -1')
    assert b'guest:' in console(b'fgrep -f /etc/passwd /etc/passwd')
    assert b'\n1:root:' in console(b'fgrep -n root: /etc/passwd')
    assert b'\n42\r\n' in console(b"""echo test | awk '{print 6*7}'""")
    console(b"echo '%%' > gram.y; echo 'root: ;' >> gram.y")
    console(b'yacc gram.y')
    console(b"echo '%%' > scan.l; echo 'a  return 1;' >> scan.l; echo '%%' >> scan.l")
    console(b'lex scan.l')
    console(b'cc -i -o parser y.tab.c lex.yy.c -ly -lln')
    assert b'\n0\r\n' in console(b'./parser < /dev/null; echo $?')
    assert b'syntax error' in console(b'echo a | ./parser')
    console(b"""echo 'program hi(output);' > hi.p; echo "begin writeln('Pascal OK') end." >> hi.p""")
    assert b'Pascal OK' in console(b'pi hi.p && px obj')
    console(b"""echo '      program hi' > hi.f; echo "      print *, 'Fortran OK'" >> hi.f; echo '      end' >> hi.f""")
    assert b'Fortran OK' in console(b'f77 hi.f && ./a.out')
    console(b'cd /')

def verify_editor(s):
    # Keep several shell images swapped out while the editor grows and exits.
    for _ in range(4):
        s.sendall(b'csh -f\r\n')
        expect(s,b'% ')
    s.sendall(b'vi small\r\n')
    expect(s,b'~',screen=True)
    s.sendall(b'ixxx\x1b:wq\r\n')
    expect(s,b'% ')
    s.sendall(b'ls small\r\n')
    listing=expect(s,b'% ')
    assert b'\r\nsmall\r\n' in listing,listing
    s.sendall(b'yes lorem-ipsum | head -2048 > lines\r\n')
    expect(s,b'% ')
    s.sendall(b'vi lines\r\n')
    expect(s,b'2048 lines',screen=True)
    s.sendall(b'Gihello\x1b:wq\r\n')
    expect(s,b'% ')
    s.sendall(b'ls lines\r\n')
    listing=expect(s,b'% ')
    assert b'\r\nlines\r\n' in listing,listing
    s.sendall(b'wc lines; rm small lines\r\n')
    assert re.search(rb'2048\s+2048\s+24581 lines',expect(s,b'% '))
    for _ in range(4):
        s.sendall(b'exit\r\n')
        expect(s,b'% ')

def verify():
    path=OUT/'test.bin'
    shutil.copyfile(OUT/'packs.bin',path)
    with socket.socket() as listener:
        listener.bind(('127.0.0.1',0))
        port=listener.getsockname()[1]
    env=dict(os.environ,UNO11_TELNET_PORT=str(port))
    p=subprocess.Popen([OUT/'host',path],stdin=-1,stdout=-1,env=env)
    def console(line,end=b'# '):
        p.stdin.write(line+b'\r')
        p.stdin.flush()
        return expect(p.stdout,end)
    try:
        expect(p.stdout,b': ')
        boot=console(b'rk(0,0)rkunix')
        assert b'ue0 10.0.2.15' in boot and b'vector 220 attached' in boot
        console(b'sleep 2')
        assert b'inet 10.0.2.15  DHCP lease 3600 seconds left' in console(b'ifconfig ue0')
        assert b'ue0' in console(b'netstat -i')
        assert b'TCP:' in console(b'netstat -s')
        assert b'COMMAND' in console(b'ps')
        assert b'login@' in console(b'w')
        assert b'load average:' in console(b'uptime')
        assert b'PASS TCP loopback' in console(b'tcptest')
        verify_tools(console)
        assert b'/etc/inetd' in console(b'ps ax')
        console(b'su - guest',b'% ')
        assert b'ue0 10.0.2.15' in console(b'dmesg',b'% ')
        assert b'/etc' in console(b'echo $PATH',b'% ')
        console(b'exit')
        key=b'Q4'+secrets.token_hex(3).encode()
        console(b'passwd guest',b'New password:')
        assert key not in console(key,b'Retype new password:')
        assert key not in console(key)
        for user,valid,drop in [(b'root',False,False),(b'guest',False,False),
                                (b'guest',True,True),(b'guest',True,False)]:
            with socket.create_connection(('127.0.0.1',port),timeout=8) as s:
                s.setblocking(True)
                assert b'2.9BSD' in expect(s,b'login: ')
                s.sendall(b'\xff\xfd\x01\xff\xfd\x03'+user[:1])
                expect(s,user[:1])
                s.sendall(b'x\x08'+user[1:]+b'\r\n')
                if user==b'guest':
                    assert b'x\x08 \x08uest' in expect(s,b'Password: ')
                    assert b'guest' not in console(b'who')
                    s.sendall((key[:3]+b'x\x7f'+key[3:] if valid else b'incorrect')+b'\r\n')
                if valid and user==b'guest':
                    hidden=expect(s,b'% ')
                    assert key[:3] not in hidden and b'\x08' not in hidden
                    s.sendall(b'echo ax\x08by\x7fcz\xff\xf7d\r\n')
                    assert b'\r\nabcd\r\n' in expect(s,b'% ')
                    s.sendall(b'w\r\n')
                    assert re.search(rb'guest +ttyp0',expect(s,b'% '))
                    assert re.search(rb'guest +ttyp0',console(b'who'))
                    s.sendall(b'pwd; echo $USER $HOME\r\n')
                    assert b'\n/user/guest\r\nguest /user/guest\r\n' in expect(s,b'% ')
                    s.sendall(b'whoami; ifconfig ue0; netstat -i\r\n')
                    info=expect(s,b'% ')
                    assert b'guest' in info and b'inet 10.0.2.15' in info and b'Ipkts' in info
                    assert b'DHCP lease 3600 seconds left' in info
                    s.sendall(b'echo $PATH; hostname; dmesg\r\n')
                    info=expect(s,b'% ')
                    assert b'/etc' in info and b'not found' not in info and b'ue0 10.0.2.15' in info
                    s.sendall(b'echo hello >uno_test; ls -ln uno_test; rm uno_test\r\n')
                    assert re.search(rb'-rw-------\s+1\s+100\s+100\s+6\s',expect(s,b'% '))
                    if drop:
                        with socket.create_connection(('127.0.0.1',port),timeout=8) as second:
                            second.setblocking(True)
                            expect(second,b'login: ')
                            second.sendall(b'guest\r\n')
                            expect(second,b'Password: ')
                            second.sendall(key+b'\r\n')
                            assert key not in expect(second,b'% ')
                            console(b'/etc/cron')
                            verify_editor(s)
                            verify_jobs(s)
                            assert console(b'ps ax').count(b'telnetd')==2
                            with socket.create_connection(('127.0.0.1',port),timeout=8) as third:
                                third.setblocking(True)
                                assert b'terminals busy' in expect(third,b'\r\n')
                            s.sendall(b'echo first; w\r\n')
                            second.sendall(b'echo second; pwd\r\n')
                            users=expect(s,b'% ')
                            assert b'2 users' in users and b'ttyp0' in users and b'ttyp1' in users
                            assert b'/user/guest' in expect(second,b'% ')
                            s.shutdown(socket.SHUT_WR)
                            s.settimeout(8)
                            while s.recv(256):pass
                            second.sendall(b'who\r\n')
                            users=expect(second,b'% ')
                            assert b'ttyp1' in users and b'ttyp0' not in users
                            second.sendall(b'logout\r\n')
                            second.settimeout(8)
                            while second.recv(256):pass
                    else:
                        verify_games(s)
                        s.sendall(b'exec /bin/true\r\n')
                s.settimeout(8)
                data=b''
                while part:=s.recv(256):data+=part
                assert b'% ' not in data
            assert b'inetd' in console(b'ps ax')
            assert b'guest' not in console(b'who')
        console(b'sleep 2')
        processes=console(b'ps ax')
        assert b'<defunct>' not in processes and b'telnetd' not in processes
    finally:
        p.terminate()
        p.wait()
        path.unlink()

def verify_restart(path):
    p=subprocess.Popen([OUT/'offline',path],stdin=-1,stdout=-1)
    def send(data,end=b'# '):
        p.stdin.write(data)
        p.stdin.flush()
        return expect(p.stdout,end)
    try:
        expect(p.stdout,b': ')
        assert b'Mounted /user' in send(b'rk(0,0)rkunix\r')
        assert b'inetd' not in send(b'ps ax\r')
        p.stdin.write(b'lander\r')
        p.stdin.flush()
        flight=expect(p.stdout,b'AUTO',screen=True)
        assert re.search(rb'\x1b\x0c\x1d([ -?][`-\x7f][ -?][@-_]){2,96}\x1f',flight)
        p.stdin.write(b'p')
        p.stdin.flush()
        expect(p.stdout,b'PAUSE',screen=True)
        assert b'\x1b\x0c\x1d\x1f' in send(b'q')
        send(b'echo persisted > /user/check\r')
        send(b'reboot\r',b'70Boot\n\r: ')
        assert b'Mounted /user' in send(b'rk(0,0)rkunix\r')
        assert b'persisted' in send(b'cat /user/check\r')
        assert b'Mounted' not in send(b'. /.profile\r')
        assert b'rk2 on /user' in send(b'mount\r')
        logout=send(b'\x04',b'login: ')
        assert b'mount' not in logout.lower() and b'busy' not in logout.lower()
    finally:
        p.terminate()
        p.wait()

if __name__=='__main__':
    path=OUT/'offline.bin'
    shutil.copyfile(OUT/'packs.bin',path)
    try:
        boot(path,[('ifconfig','lo0:'),('ifconfig ue0','no such interface'),('ps','COMMAND'),('w','login@'),('uptime','load average:'),
                       ('tcptest','PASS TCP loopback')],OUT/'offline',"2.9BSD UNO-11 PDP-11/44 UCB_NET")
        verify_restart(path)
    finally:
        path.unlink()
    verify()
    print('PASS split I/D C, make, fgrep, awk, Lex/Yacc, Pascal, Fortran and 2048-line vi edit')
    print('PASS 11/44 reboot, logout, online and offline ps/w/uptime, Ethernet, TCP, denied root and wrong password, inetd, post-vi fork under swap pressure, concurrent Telnet sessions as UID/GID 100, logout accounting and VT100 games')
