"""Drive the PDP-11 guest over its serial console."""

import os
import select
import subprocess
import time


def boot(
    path, commands, host="build/host", banner="Berkeley UNIX (Rev. 2.9.1)", timeout=30
):
    p = subprocess.Popen([host, path], stdin=-1, stdout=-1)

    def expect(prompt):
        result = b""
        end = time.monotonic() + timeout
        while not result.endswith(prompt):
            if time.monotonic() > end or p.poll() is not None:
                raise RuntimeError(result[-400:])
            if select.select([p.stdout], [], [], 0.2)[0]:
                result += os.read(p.stdout.fileno(), 4096)
        return result.replace(b"\r", b"").decode("ascii", "replace")

    try:
        expect(b": ")
        for cmd, check in [("rk(0,0)rkunix", banner), *commands]:
            p.stdin.write(cmd.encode() + b"\r")
            p.stdin.flush()
            result = expect(b"# ")
            if cmd.startswith("rk(") and (
                "rk 0 csr 177400 vector 220 attached" not in result or "ERROR" in result
            ):
                raise RuntimeError(result)
            if check not in result or (not check and result != cmd + "\n# "):
                raise RuntimeError(result)
            if "FIX?" in result or "SALVAGE?" in result:
                raise RuntimeError(result)
    finally:
        p.terminate()
        p.wait()
