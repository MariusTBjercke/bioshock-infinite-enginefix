#!/usr/bin/env python3
"""Extracts the game's compiled pixel shaders (Shader Model 5) that use all the given names.

    python dlaa/tools/game_shaders.py "<game>" <new folder> [--name SceneColorTexture ...] [--sm4]

Looks in both places: the level packages (the add-ons too), and the global shader cache with post processing and light
shafts. Writes <hash>.dxbc and <hash>.txt (Direct3D's disassembly, Windows only) and list.txt with
where each is from. The hash is the one in the plugin's log and in frame traces. Takes one to three minutes.
"""
import argparse
import collections
import ctypes
import glob
import os
import re
import struct
import sys
import zlib
from concurrent.futures import ProcessPoolExecutor

TAG = b"\xc1\x83\x2a\x9e"


def lzo(src, size):
    """LZO1X, the compression of the packages."""
    out, at, state = bytearray(), 0, 0

    def longer(base):
        nonlocal at
        n = 0
        while src[at] == 0:
            n += 255
            at += 1
        n += src[at] + base
        at += 1
        return n

    def literal(n):
        nonlocal at
        out.extend(src[at:at + n])
        at += n

    if src[0] > 17:
        at = 1
        n = src[0] - 17
        literal(n)
        state = min(n, 4)
    while True:
        t = src[at]
        at += 1
        if t >= 64:
            distance, n, state = 1 + ((t >> 2) & 7) + (src[at] << 3), (t >> 5) + 1, t & 3
            at += 1
        elif t >= 16:
            n = ((t & 31) or longer(31)) if t >= 32 else ((t & 7) or longer(7))
            v = src[at] | src[at + 1] << 8
            at += 2
            distance, state = 1 + (v >> 2), v & 3
            if t < 32:
                distance += ((t & 8) << 11) - 1
                if distance == 0:
                    break
                distance += 0x4000
            n += 2
        elif state == 0:
            literal((t or longer(15)) + 3)
            state = 4
            continue
        else:
            distance, n = (0x801, 3) if state == 4 else (1, 2)
            distance += (t >> 2) + (src[at] << 2)
            at += 1
            state = t & 3
        start = len(out) - distance
        for i in range(n):
            out.append(out[start + i])
        literal(state)
    if len(out) != size:
        raise ValueError("a block has the wrong size")
    return bytes(out)


def blocks(d, at):
    _, block, _, size = struct.unpack_from("<4I", d, at)
    n = (size + block - 1) // block
    data = at + 16 + 8 * n
    for i in range(n):
        packed, plain = struct.unpack_from("<II", d, at + 16 + 8 * i)
        yield lzo(d[data:data + packed], plain)
        data += packed


def package(path):
    with open(path, "rb") as f:
        d = f.read()
    if d[4:8] == b"\0\0\2\0":
        return b"".join(blocks(d, 0))
    for i in range(0x40, 0x400):        # flags 2, a count, then (place, size, stored place, stored size)
        flags, count = struct.unpack_from("<II", d, i)
        if flags == 2 and 0 < count < 600:
            chunks = [struct.unpack_from("<4I", d, i + 8 + 16 * k) for k in range(count)]
            if d[chunks[0][2]:chunks[0][2] + 4] == TAG:
                return d[:chunks[0][0]] + b"".join(b for c in chunks for b in blocks(d, c[2]))
    raise ValueError("no chunks")


_seen = set()


def shaders_in(job):
    path, names, model = job
    found, count = {}, 0
    try:
        d = package(path) if path.endswith(".xxx") else open(path, "rb").read()
    except (ValueError, IndexError, struct.error) as e:
        return path, found, 0, str(e)
    for m in re.finditer(rb"\x78[\xda\x9c\x01]", d):
        key = d[m.start():m.start() + 48]
        if key in _seen:                # the same shaders are in many packages
            continue
        try:
            z = zlib.decompressobj().decompress(d[m.start():m.start() + 3000000])
        except zlib.error:
            continue
        if b"DXBC" not in z:
            continue
        _seen.add(key)
        for s in re.finditer(b"DXBC", z):
            size = struct.unpack_from("<I", z, s.start() + 24)[0] if s.start() + 28 <= len(z) else 0
            b = z[s.start():s.start() + size]
            if size < 100 or len(b) != size:
                continue
            count += 1
            if all(n in b for n in names) and kind(b) in model:
                found[b[4:20]] = b
    return path, found, count, None


def kind(b):
    """(0 for a pixel shader, major version)"""
    for i in range(struct.unpack_from("<I", b, 28)[0]):
        at = struct.unpack_from("<I", b, 32 + 4 * i)[0]
        if b[at:at + 4] in (b"SHEX", b"SHDR"):
            v = struct.unpack_from("<I", b, at + 8)[0]
            return v >> 16, (v >> 4) & 15
    return None


def fnv(b):
    h = 14695981039346656037
    for x in b:
        h = ((h ^ x) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def disassemble(b):
    blob = ctypes.c_void_p()
    if ctypes.WinDLL("d3dcompiler_47.dll").D3DDisassemble(b, ctypes.c_size_t(len(b)), 0, None, ctypes.byref(blob)):
        return ""
    table = ctypes.cast(ctypes.cast(blob, ctypes.POINTER(ctypes.c_void_p))[0], ctypes.POINTER(ctypes.c_void_p))
    call = lambda slot, result: ctypes.WINFUNCTYPE(result, ctypes.c_void_p)(table[slot])(blob)
    text = ctypes.string_at(call(3, ctypes.c_void_p), call(4, ctypes.c_size_t)).decode("latin1").rstrip("\0")
    call(2, ctypes.c_ulong)
    return text


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("game")
    p.add_argument("out")
    p.add_argument("--name", action="append", help="default: SceneColorTexture")
    p.add_argument("--sm4", action="store_true", help="also the versions for older cards")
    p.add_argument("--no-text", action="store_true", help="without the disassembly, faster for thousands of shaders")
    p.add_argument("--processes", type=int, default=max(1, min(10, (os.cpu_count() or 2) // 2)))
    a = p.parse_args()
    names = [n.encode() for n in a.name or ["SceneColorTexture"]]
    model = {(0, 5), (0, 4)} if a.sm4 else {(0, 5)}
    files = []
    for part in ("XGame", os.path.join("DLC", "*")):
        cooked = os.path.join(glob.escape(a.game), part, "CookedPCConsole*")
        files += glob.glob(os.path.join(cooked, "*.xxx")) + glob.glob(os.path.join(cooked, "GlobalShaderCache-PC-D3D-SM*.bin"))
    if not files:
        sys.exit("no packages found; give the folder that has XGame in it")
    os.makedirs(a.out, exist_ok=False)
    files.sort(key=os.path.getsize, reverse=True)
    codes, places, total, unread = {}, collections.defaultdict(set), 0, []
    with ProcessPoolExecutor(a.processes) as pool:
        for path, found, count, error in pool.map(shaders_in, [(f, names, model) for f in files]):
            total += count
            if error:
                unread.append(f"{os.path.basename(path)}: {error}")
            for key, code in found.items():
                codes[key] = code
                places[key].add(os.path.basename(path))
    with open(os.path.join(a.out, "list.txt"), "w", encoding="utf-8") as listing:
        for key, code in sorted(codes.items(), key=lambda c: -len(places[c[0]])):
            name = os.path.join(a.out, f"{fnv(code):016x}")
            with open(name + ".dxbc", "wb") as f:
                f.write(code)
            if os.name == "nt" and not a.no_text:
                with open(name + ".txt", "w", encoding="utf-8") as f:
                    f.write(disassemble(code))
            print(os.path.basename(name), len(places[key]), *sorted(places[key])[:8], file=listing)
    print(f"{len(files)} files, {total} shaders, {len(codes)} different ones match")
    for line in unread:
        print("not read:", line)


if __name__ == "__main__":
    main()
