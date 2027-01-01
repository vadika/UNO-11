import os
import select
import subprocess
import sys

p = subprocess.Popen(sys.argv[1:], stdin=subprocess.PIPE)
try:
    while p.poll() is None:
        if not select.select([0], [], [], 0.2)[0]:
            continue
        s = os.read(0, 256)
        if not s or b"\x1e" in s:
            break
        p.stdin.write(s)
        p.stdin.flush()
finally:
    p.terminate()
    p.wait()
