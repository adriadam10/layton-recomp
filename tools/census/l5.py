"""Open the game's resources: vs1.fa (XFSA) and the XPCK packages in it, both with Level-5's compression.

Why: a static census of what the native GPU must read (shaders, meshes, textures) without running the game.
Usage: python3 tools/census/l5.py DATA            counts the kinds of files and lists the distinct shaders
       python3 tools/census/l5.py DATA OUT GLOB   writes the files whose path matches GLOB, packages opened, to OUT
DATA is the extracted game (tools/extract.py). Layout of both containers found on this game's file (22/12/2026)."""

import collections
import fnmatch
import glob
import hashlib
import os
import struct
import sys
import zlib
from concurrent.futures import ProcessPoolExecutor


def huffman(s, size, bits):
    tree = 4
    p = tree + (s[tree] + 1) * 2
    need = size if bits == 8 else size * 2
    out, pos = [], 1
    while len(out) < need:
        word = struct.unpack_from("<I", s, p)[0]
        p += 4
        for i in range(31, -1, -1):
            node, bit = s[tree + pos], word >> i & 1
            child = (pos & ~1) + (node & 0x3F) * 2 + 2 + bit
            if node & 0x80 >> bit:
                out.append(s[tree + child])
                pos = 1
                if len(out) == need:
                    break
            else:
                pos = child
    if bits == 8:
        return bytes(out)
    return bytes(out[i] | out[i + 1] << 4 for i in range(0, need, 2))


def unpack(s):
    """u32 = size << 3 | method (0 stored, 1 LZ10, 2 and 3 Huffman of 4 and 8 bits, 4 RLE, 5 zlib), then the data."""
    head = struct.unpack_from("<I", s)[0]
    size, method, p, out = head >> 3, head & 7, 4, bytearray()
    if method == 0:
        return bytes(s[4 : 4 + size])
    if method in (2, 3):
        return huffman(s, size, 4 if method == 2 else 8)
    if method == 5:
        return zlib.decompress(s[4:])
    if method not in (1, 4):
        raise ValueError(f"compression method {method}")
    while len(out) < size:
        flag = s[p]
        p += 1
        if method == 4:
            if flag & 0x80:
                out += s[p : p + 1] * ((flag & 0x7F) + 3)
                p += 1
            else:
                out += s[p : p + flag + 1]
                p += flag + 1
            continue
        for i in range(8):
            if len(out) >= size:
                break
            if flag & 0x80 >> i:
                pair = s[p] << 8 | s[p + 1]
                p += 2
                for _ in range((pair >> 12) + 3):
                    out.append(out[-(pair & 0xFFF) - 1])
            else:
                out.append(s[p])
                p += 1
    return bytes(out[:size])


def cstr(names, at):
    return names[at : names.index(b"\0", at)].decode("shift_jis", "replace")


def archive(fa):
    """XFSA: (path, offset, size) of every file."""
    dirs_at, _, files_at, names_at, data_at, counts, nfiles = struct.unpack_from("<7I", fa, 4)
    names = unpack(fa[names_at:data_at])
    files = unpack(fa[files_at:names_at])
    for i in range(nfiles):
        _, a, b = struct.unpack_from("<III", files, 12 * i)
        yield i, data_at + ((a & 0x3FFFFFF) << 4), b & 0x7FFFFF, (a >> 26 << 9) | b >> 23, names


def package(b):
    """XPCK: (name, data) of every sub-file."""
    if b[:4] != b"XPCK":
        return
    count = struct.unpack_from("<H", b, 4)[0] & 0xFFF
    info, names_at, data_at, _, names_size = (x * 4 for x in struct.unpack_from("<5H", b, 6))
    names = unpack(b[names_at : names_at + names_size])
    for i in range(count):
        _, name, off, size, off_hi, size_hi = struct.unpack_from("<IHHHBB", b, info + 12 * i)
        at = data_at + (off | off_hi << 16) * 4
        yield cstr(names, name), b[at : at + (size | size_hi << 16)]


def shaders(b):
    """Hash and instruction count of each PICA200 program (DVLP) in a file."""
    at = b.find(b"DVLP")
    while at >= 0:
        code, count = struct.unpack_from("<II", b, at + 8)
        body = b[at + code : at + code + count * 4]
        if 0 < count <= 4096 and len(body) == count * 4:
            yield hashlib.sha1(body).hexdigest()[:10], count
        at = b.find(b"DVLP", at + 4)


def leaves(b, name, depth=0):
    """The file, opened as far as it goes: compressed blocks and packages in packages."""
    if b[:4] == b"XPCK" and depth < 4:
        try:
            for sub, data in package(b):
                yield from leaves(data, name + "/" + sub, depth + 1)
            return
        except (ValueError, IndexError, struct.error, zlib.error):
            yield name + "!roto", b
            return
    yield name, b


def scan(job):
    path, chunk = job
    with open(path, "rb") as f:
        fa = f.read()
    kinds, progs, blocks = collections.Counter(), {}, collections.Counter()
    for i, off, size, _, _ in chunk:
        for name, data in leaves(fa[off : off + size], str(i)):
            ext = os.path.splitext(name)[1] or "-"
            plain = data
            if data[:4].isalnum() is False and len(data) > 8:
                try:
                    plain = unpack(data)
                except (ValueError, IndexError, struct.error, zlib.error, MemoryError):
                    plain = data
            kinds[ext, plain[:4]] += 1
            for h, n in shaders(plain):
                progs.setdefault(h, [n, 0, name])[1] += 1
            # headers of texture-combiner blocks (register C0), as in lists built beforehand
            if struct.pack("<I", 0x804F00C0) in plain or struct.pack("<I", 0x000F00C0) in plain:
                blocks[ext] += 1
    return kinds, progs, blocks


def main():
    fa_path = glob.glob(sys.argv[1] + "/romfs/**/vs1.fa", recursive=True)[0]
    with open(fa_path, "rb") as f:
        fa = f.read()
    entries = list(archive(fa))
    if len(sys.argv) > 3:
        out, pattern = sys.argv[2:4]
        for i, off, size, _, _ in entries:
            for name, data in leaves(fa[off : off + size], str(i)):
                if fnmatch.fnmatch(name, pattern):
                    path = os.path.join(out, name)
                    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
                    with open(path, "wb") as f:
                        f.write(data)
        return
    n = os.cpu_count() or 4
    jobs = [(fa_path, [(*e[:3], 0, 0) for e in entries[k :: n * 4]]) for k in range(n * 4)]
    kinds, progs, blocks = collections.Counter(), {}, collections.Counter()
    with ProcessPoolExecutor(4) as pool:
        for k, p, b in pool.map(scan, jobs):
            kinds.update(k)
            blocks.update(b)
            for h, v in p.items():
                progs.setdefault(h, [v[0], 0, v[2]])[1] += v[1]
    print(len(entries), "files in the archive")
    for (ext, magic), c in kinds.most_common(45):
        print(f"{c:7} {ext:8} {magic!r}")
    print(len(progs), "distinct shader programs")
    for h, (count, uses, name) in sorted(progs.items(), key=lambda x: -x[1][1])[:40]:
        print(f"  {h} instructions={count} uses={uses} first={name}")
    print("files with ready-made combiner blocks:", dict(blocks))


if __name__ == "__main__":
    main()
