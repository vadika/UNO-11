"""Assemble the compiler disk and UNO disk from BSD files and guest build outputs."""

import hashlib
import struct
import subprocess
import tarfile
import urllib.request
from pathlib import Path

from guest import boot
from rkfs import DIR, PACK, extract, mkfs, pack

BSD = Path("bsd")
CACHE = Path("build/bsd")
OUT = Path("build/net44")
URL = "https://www.tuhs.org/Archive/Distributions/UCB/2BSD/2.9BSD/"
ARCHIVES = {
    "root.tar.gz": "b3ee7908be3dbfd8a49f8319dbb3abaf599c063a3c768b5c282044f81b7183b8",
    "usr.tar.gz": "f2b0ad29bd71991dc682f3ce6dc507e4cf3c3327d8e8315a438fa6235ef7b2ef",
}
GAMES = [
    "arithmetic",
    "backgammon",
    "bj",
    "chess",
    "cubic",
    "moo",
    "reversi",
    "snake",
    "snscore",
    "ttt",
    "wump",
]


def archive(name):
    path = CACHE / name
    if path.exists():
        data = path.read_bytes()
    else:
        print("Downloading", name, flush=True)
        with urllib.request.urlopen(URL + name, timeout=60) as response:
            data = response.read()
    if hashlib.sha256(data).hexdigest() != ARCHIVES[name]:
        raise ValueError("Bad distribution archive: " + name)
    if not path.exists():
        path.write_bytes(data)
    return tarfile.open(path)


def file(data, mode=0o644, uid=0, gid=0):
    return 0o100000 | mode, uid, gid, data


def link(target):
    return 0, 0, 0, target


def directory(path):
    files = {"": DIR}
    for obj in sorted(path.rglob("*")):
        files[obj.relative_to(path).as_posix()] = (
            DIR if obj.is_dir() else file(obj.read_bytes())
        )
    return files


def tree(tape, keep):
    files = {"": DIR}
    for member in tape:
        path = member.name.removeprefix("./").rstrip("/")
        if not path or not keep(path):
            continue
        target = member.linkname.removeprefix("./")
        if member.isdir():
            files[path] = (0o40000 | member.mode, member.uid, member.gid, b"")
        elif member.islnk() and target in files:
            files[path] = link(target)
        else:
            files[path] = file(
                tape.extractfile(member).read(), member.mode, member.uid, member.gid
            )
    return files


def root_disk():
    with archive("root.tar.gz") as tape:
        root = tree(
            tape,
            lambda p: (
                p not in ("hkunix", "rlunix", "rpunix", "xpunix", "etc/psdatabase")
            ),
        )
    root.update(directory(BSD / "root"))
    for path in ("usr", "user", "mnt", "tmp", "dev"):
        root.setdefault(path, DIR)
    for path, major, minor in [
        ("console", 0, 0),
        ("mem", 8, 0),
        ("kmem", 8, 1),
        ("null", 8, 2),
        ("tty", 17, 0),
    ]:
        root["dev/" + path] = (
            0o20666 if path in ("null", "tty") else 0o20600,
            0,
            0,
            256 * major + minor,
        )
    for i in range(3):
        root[f"dev/rk{i}"] = (0o60600, 0, 0, i)
        root[f"dev/rrk{i}"] = (0o20600, 0, 0, 9 * 256 + i)
    root["dev/swap"] = link("dev/rk0")
    return root


def base_usr(tape):
    paths = {
        "adm",
        "tmp",
        "include",
        "bin",
        "lib",
        "lib/libm.a",
        "lib/libtermlib.a",
        "lib/libcurses.a",
        "lib/libtermcap.a",
        "ucb",
        "ucb/w",
        "ucb/uptime",
        "ucb/clear",
        "ucb/whoami",
        "ucb/more",
        "ucb/head",
        "ucb/strings",
        "ucb/which",
        "ucb/tset",
        "ucb/vmstat",
    }
    return tree(tape, lambda p: p in paths or p.startswith(("include/", "bin/")))


def compile_bsd(root, usr):
    # Keep the stock 11/40 compiler disk pristine. The guest builds in /user on RK2.
    image = bytearray((CACHE / "packs.bin").read_bytes())
    sources = directory(BSD)
    sources = {
        p: v for p, v in sources.items() if p.split("/")[0] not in ("root", "user")
    }
    # Run the guest strip utility on copies of the distribution executables.
    programs = [
        (root, "bin/" + n) for n in ("edit", "df", "chown", "rmdir", "newgrp", "yes")
    ]
    programs += [
        (usr, "bin/" + n)
        for n in ("pix", "remind", "delrem", "prfile", "ovadb", "crypt", "login")
    ]
    programs += [(usr, "games/wump"), (usr, "ucb/w")]
    sources["dist"] = DIR
    for disk, path in programs:
        sources["dist/" + Path(path).name] = disk[path]
    image[2 * PACK : 3 * PACK] = mkfs(sources, 2436)
    scratch = OUT / "cc.bin"
    scratch.write_bytes(image)
    boot(
        scratch,
        [("cd /user", ""), ("sh build.sh", "Build complete"), ("sync", "")],
        timeout=300,
    )
    fs = subprocess.check_output(["build/host", "--rk2", scratch])
    for disk, path in programs:
        mode, uid, gid, _ = disk[path]
        disk[path] = file(extract(fs, "dist/" + Path(path).name), mode, uid, gid)
    return fs


def install_distribution(root, usr, tape):
    # Install the split I/D tools. vi, ex, view and e link to edit.
    for name in ("ex", "adb", "make", "restor"):
        path = "bin/edit" if name == "ex" else "bin/" + name
        mode, uid, gid, _ = root[path]
        # Sticky vi would retain 147 swap blocks after its last exit.
        if name == "ex":
            mode &= ~0o1000
        root[path] = file(tape.extractfile("./70/" + name).read(), mode, uid, gid)

    libs = [
        "ex3.7strings",
        "lex",
        "lex/ncform",
        "libln.a",
        "yaccpar",
        "pi1.2strings",
        "how_pi",
        "npx_header",
        "libF77.a",
        "libU77.a",
        "libI77.a",
    ]
    libraries = {"lib/" + name for name in libs}
    usr.update(tree(tape, libraries.__contains__))
    usr["games"] = usr["games/lib"] = DIR
    for name in GAMES:
        usr["games/" + name] = file(tape.extractfile("./games/" + name).read(), 0o755)
    usr["games/ttt.k"] = file(tape.extractfile("./games/ttt.k").read(), 0o644, 100, 100)
    usr["games/lib/snakerawscores"] = file(b"", 0o644, 100, 100)


def install_guest_build(root, usr, fs):
    kernel = extract(fs, "sys/unix")
    header = struct.unpack_from("<16H", kernel)
    if header[0] != 0o431 or sum(header[1:4]) + sum(header[9:]) > 127 * 1024:
        raise ValueError("kernel overlaps bootstrap")
    root["boot"] = file(extract(fs, "stand/boot"), 0o755)
    root["unix"] = file(kernel, 0o755)
    root["rkunix"] = link("unix")
    root["etc/psdatabase"] = file(extract(fs, "sys/psdatabase"))
    root["etc/inetd"] = file(extract(fs, "apps/inetd"), 0o700)
    for name in ("cc", "fgrep"):
        root["bin/" + name] = file(extract(fs, "tools/" + name), 0o755)
    root["bin/tcptest"] = file(extract(fs, "apps/tcptest"), 0o755)
    root["bin/ifconfig"] = file(extract(fs, "apps/ifconfig"), 0o4755)
    root["bin/netstat"] = root["bin/dmesg"] = link("bin/ifconfig")
    for i in range(2):
        root[f"dev/ptyp{i}"] = (0o20600, 0, 0, 24 * 256 + i)
        root[f"dev/ttyp{i}"] = (0o20600, 0, 0, 25 * 256 + i)
    for path, entry in directory(BSD / "apps").items():
        root[("nettest/" + path).rstrip("/")] = entry

    usr["lib/liby.a"] = file(extract(fs, "tools/liby.a"))
    usr["net44"] = (0o40700, 0, 0, b"")
    usr["net44/telnetd"] = file(extract(fs, "apps/telnetd"), 0o700)
    usr["games/reef"] = file(extract(fs, "apps/reef"), 0o755)
    usr["games/lander"] = file(extract(fs, "apps/lander"), 0o755)
    usr["games/quarry"] = link("games/reef")
    for name in GAMES + ["reef", "quarry", "lander"]:
        usr["bin/" + name] = link("games/" + name)


def build():
    CACHE.mkdir(parents=True, exist_ok=True)
    OUT.mkdir(parents=True, exist_ok=True)
    root = root_disk()
    with archive("usr.tar.gz") as tape:
        usr = base_usr(tape)
        print("Assembling the 11/40 compiler disk")
        (CACHE / "packs.bin").write_bytes(pack(root, usr, {"": DIR}))
        install_distribution(root, usr, tape)
    print("Compiling BSD in the PDP-11 guest", flush=True)
    fs = compile_bsd(root, usr)
    install_guest_build(root, usr, fs)
    user = {
        "": DIR,
        "guest": (0o40700, 100, 100, b""),
        "guest/.cshrc": file((BSD / "user/guest/.cshrc").read_bytes(), 0o600, 100, 100),
    }
    print("Assembling the 11/44 UNO disk")
    image = pack(root, usr, user)
    for name, entry in [
        ("unix", root["unix"]),
        ("inetd", root["etc/inetd"]),
        ("telnetd", usr["net44/telnetd"]),
        ("lander", usr["games/lander"]),
    ]:
        (OUT / name).write_bytes(entry[3])
    (OUT / "packs.bin").write_bytes(image)


if __name__ == "__main__":
    build()
