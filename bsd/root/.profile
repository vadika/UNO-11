PATH=/bin:/etc:/usr/bin:/usr/ucb:.
TERM=vt100; export PATH TERM
stty new 9600 crt nl0 cr0 erase '^?' kill '^U' intr '^C'
if test ! -d /usr/bin
then
	cp /dev/null /etc/mtab
	mount -a
fi
if test -f /etc/inetd
then
	if ifconfig ue0 >/dev/null
	then
		/etc/inetd
	fi
fi
