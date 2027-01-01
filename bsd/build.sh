: "Run by the stock 11/40 guest, with /user as a disposable build disk."
set -e
echo Building RK bootstrap
cd stand
cc -O -c bootstrap/M.s bootstrap/ubmapset.c bootstrap/boot.c c.c libsa/*.c
ld -o boot M.o ubmapset.o boot.o c.o SYS.o prf.o rk.o -lnonfpc

echo Building user tools
cd ../tools
cc -O -o strip strip.c
./strip ../dist/*
: "cc must run on the 11/40. Its split I/D output runs on the 11/44."
cc -O -n -s -o cc cc.c
./cc -O -c main.c yyerror.c
ar rc liby.a main.o yyerror.o
./cc -O -i -s -o fgrep fgrep.c

cd ../apps
../tools/cc -O -i -s -o tcptest loop.c *.s
../tools/cc -O -i -s -o reef arcade.c select.s
../tools/cc -O -i -s -o lander lander.c select.s
../tools/cc -O -i -s -o ifconfig netinfo.c
../tools/cc -O -i -s -o telnetd telnetd.c select.s setpgrp.s
../tools/cc -O -i -s -o inetd inetd.c *.s

echo Building PDP-11/44 kernel
cd ../sys
sh build.sh
cp unix /unix
ps -U
cp /etc/psdatabase psdatabase
echo Build complete
