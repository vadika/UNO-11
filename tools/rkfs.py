"""Read and write the 1 KiB 2.9BSD filesystem and flash pack format."""

import struct
import zlib

BLOCK = 1024
PACK = 4872 * 512


def words(*v):
    return struct.pack("<" + "H" * len(v), *v)


def longword(v):
    return words(v >> 16, v & 65535)


def entry(i, name):
    if len(name) > 14:
        raise ValueError(name)
    return struct.pack("<H14s", i, name.encode())


def mkfs(files, size, boot=b""):
    disk = bytearray(PACK)
    disk[: len(boot)] = boot
    nodes = {"": 2}
    children = {"": []}
    links = {2: 2}
    for path in sorted(files, key=lambda p: files[p][0] == 0):
        if not path:
            continue
        parent, _, name = path.rpartition("/")
        mode, uid, gid, value = files[path]
        if mode == 0:
            i = nodes[value]
            links[i] += 1
        else:
            i = len(links) + 2
            links[i] = 1
            if mode & 0o170000 == 0o40000:
                children[path] = []
                links[i] += 1
                links[nodes[parent]] += 1
        nodes[path] = i
        children[parent].append(entry(i, name))
    isize = 2 + (len(links) + 160) // 16
    free = isize

    def alloc(data):
        nonlocal free
        if free >= size:
            raise ValueError("volume full: " + path)
        disk[free * BLOCK : free * BLOCK + len(data)] = data
        free += 1
        return free - 1

    stamp = longword(400000000)
    disk[2048:2050] = words(0o100000)  # reserved bad-block inode
    for path, (mode, uid, gid, data) in files.items():
        if mode == 0:
            continue
        i = nodes[path]
        if path in children:
            data = (
                entry(i, ".")
                + entry(nodes[path.rpartition("/")[0]], "..")
                + b"".join(children[path])
            )
        if isinstance(data, int):
            addr = [data]
            length = 0
        else:
            length = len(data)
            addr = [alloc(data[j : j + BLOCK]) for j in range(0, length, BLOCK)]
            if len(addr) > 260:
                raise ValueError(path)
            if len(addr) > 4:
                addr = addr[:4] + [alloc(b"".join(map(longword, addr[4:])))]
        a = b"".join(b"\0" + words(v) for v in addr)
        pos = 2 * BLOCK + (i - 1) * 64
        disk[pos : pos + 64] = (
            words(mode, links[i], uid, gid)
            + longword(length)
            + a.ljust(40, b"\0")
            + stamp * 3
        )
    # Free blocks form a stack, with the next stack stored in its bottom block.
    stack = [0]

    def freelist():
        return words(len(stack)) + b"".join(map(longword, stack))

    for j in range(size - 1, free - 1, -1):
        if len(stack) == 50:
            disk[j * BLOCK : j * BLOCK + 202] = freelist()
            stack = []
        stack.append(j)
    unused = (isize - 2) * 16 - len(links) - 1
    sb = words(isize) + longword(size) + freelist().ljust(202, b"\0") + bytes(206)
    sb += stamp + longword(size - free) + words(unused, 1, 12)
    disk[BLOCK : BLOCK + len(sb)] = sb
    print(f"{free}/{size} KiB used, {unused} free inodes")
    return disk


DIR = (0o40755, 0, 0, b"")


def extract(fs, path):
    # Inverse of mkfs for files with four direct and one indirect block.
    def block(n):
        return fs[n * 1024 : (n + 1) * 1024]

    def inode(i):
        pos = 2048 + (i - 1) * 64
        hi, lo = struct.unpack_from("<HH", fs, pos + 8)
        blocks = [struct.unpack_from("<H", fs, pos + 13 + j * 3)[0] for j in range(5)]
        if blocks[4]:
            blocks = blocks[:4] + list(struct.unpack("<512H", block(blocks[4]))[1::2])
        return b"".join(map(block, blocks))[: hi * 65536 + lo]

    data = inode(2)
    for part in path.split("/"):
        entries = {
            n.rstrip(b"\0"): i for i, n in struct.iter_unpack("<H14s", data) if i
        }
        data = inode(entries[part.encode()])
    return data


def pack(root, usr, user):
    loader = root["mdec/rkuboot"][3]
    packs = mkfs(root, 2000, loader) + mkfs(usr, 2436) + mkfs(user, 2436)
    pages = len(packs) // 4096
    header = struct.pack("<IIH", 0x394B5250, 1, pages) + words(*range(pages))
    checkpoint = header + struct.pack("<I", zlib.crc32(header))
    image = packs.ljust(1880 * 4096, b"\xff") + checkpoint
    image = image.ljust(0x780000, b"\xff")
    return image
