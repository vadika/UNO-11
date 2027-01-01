"""Exercise the stock 11/40 compiler guest and its three filesystems."""

import shutil
from pathlib import Path

from guest import boot

OUT = Path("build/bsd")


def verify():
    path = OUT / "verify.bin"
    shutil.copyfile(OUT / "packs.bin", path)
    # Give the kernel a nonzero load sample. Fractional output used to
    # loop in the guest FP simulator after a user-mode RTI lost the N bit.
    boot(
        path,
        [
            ("yes >/dev/null &", "\n"),
            ("sleep 6", ""),
            ("uptime", "load average:"),
            ("w", "login@"),
            ("vmstat", "US NI SY ID"),
            ("kill $!", ""),
            ("ps ax", "/etc/init"),
            ("df -i", "/dev/rk2"),
            ("echo Testx\x7fOK", "\nTestOK\n"),
            ("echo rk1 > /usr/tmp/test", ""),
            ("echo rk2 > /user/test", ""),
            ("sync", ""),
        ],
    )
    boot(
        path,
        [
            ("cd /tmp", ""),
            ("echo 'main(){printf(\"%.2f\",.75);}' > fp.c", ""),
            ("cc -f fp.c", ""),
            ("./a.out", "0.75"),
            ("cat /usr/tmp/test /user/test", "\nrk1\nrk2\n"),
            ("sync", ""),
            *((f"fsck -n /dev/rrk{i}", "Phase 5") for i in range(3)),
        ],
    )
    path.unlink()
    print(
        "PASS 2.9BSD C build, shell, uptime, w, vmstat, ps, df, three RK05 filesystems and persistence"
    )


if __name__ == "__main__":
    verify()
