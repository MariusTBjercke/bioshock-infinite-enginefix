#!/usr/bin/env python3
"""Turns the raw pictures of a frame trace into PNG and prints what range the values have.

    python dlaa/tools/trace_pictures.py <dlaa-trace folder or .raw files> [--exposure 1.0]

Float colour is shown as x / (1 + x) with gamma 2.2, depth stretched between its lowest and
highest value, two-channel data (velocity) with 0 as grey. Only the standard library is needed.
"""
import argparse
import math
import struct
import sys
import zlib
from pathlib import Path

HEADER = struct.Struct("<4s15I")

RGBA32F, RGBA16F, RGBA16, RG32F, D32S8 = 2, 10, 11, 16, (19, 20, 21)
RGB10A2, R11G11B10F, RGBA8, RG16F, RG16, RG16S = 24, 26, (27, 28, 29), 34, 35, 37
R32F, D24S8, R16F, R16, R8, BGRA8 = (39, 40, 41), (44, 45, 46), 54, (53, 55, 56), (61, 65), (87, 88, 90, 91, 92, 93)


def small_float(bits, mantissa):
    """The unsigned 11 and 10 bit floats of R11G11B10."""
    exponent, fraction = bits >> mantissa, bits & ((1 << mantissa) - 1)
    if exponent == 0:
        return fraction / (1 << mantissa) * 2.0 ** -14
    if exponent == 31:
        return math.inf if not fraction else math.nan
    return (1 + fraction / (1 << mantissa)) * 2.0 ** (exponent - 15)


def decode(fmt, data):
    """Returns (kind, channels), each channel a list of floats; kind is color, display, depth or two."""
    if fmt in (RGBA16F, RGBA32F):
        values = struct.unpack(f"<{len(data) // (2 if fmt == RGBA16F else 4)}{'e' if fmt == RGBA16F else 'f'}", data)
        return "color", [values[0::4], values[1::4], values[2::4], values[3::4]]
    if fmt == RGBA16:
        values = [v / 65535 for v in struct.unpack(f"<{len(data) // 2}H", data)]
        return "display", [values[0::4], values[1::4], values[2::4], values[3::4]]
    if fmt == R11G11B10F:
        table11, table10 = [small_float(i, 6) for i in range(2048)], [small_float(i, 5) for i in range(1024)]
        words = struct.unpack(f"<{len(data) // 4}I", data)
        return "color", [[table11[w & 2047] for w in words], [table11[w >> 11 & 2047] for w in words], [table10[w >> 22] for w in words]]
    if fmt == RGB10A2:
        words = struct.unpack(f"<{len(data) // 4}I", data)
        return "display", [[(w >> s & 1023) / 1023 for w in words] for s in (0, 10, 20)] + [[(w >> 30) / 3 for w in words]]
    if fmt in RGBA8 or fmt in BGRA8:
        order = (0, 1, 2, 3) if fmt in RGBA8 else (2, 1, 0, 3)
        return "display", [[v / 255 for v in data[i::4]] for i in order]
    if fmt in (RG16F, RG32F):
        values = struct.unpack(f"<{len(data) // (2 if fmt == RG16F else 4)}{'e' if fmt == RG16F else 'f'}", data)
        return "two", [values[0::2], values[1::2]]
    if fmt == RG16:
        values = [v / 65535 for v in struct.unpack(f"<{len(data) // 2}H", data)]
        return "two", [values[0::2], values[1::2]]
    if fmt == RG16S:
        values = [max(v / 32767, -1) for v in struct.unpack(f"<{len(data) // 2}h", data)]
        return "two", [values[0::2], values[1::2]]
    if fmt in D24S8:
        return "depth", [[(w & 0xFFFFFF) / 0xFFFFFF for w in struct.unpack(f"<{len(data) // 4}I", data)]]
    if fmt in D32S8:
        return "depth", [struct.unpack(f"<{len(data) // 4}f", data)[0::2]]
    if fmt in R32F:
        return "depth", [struct.unpack(f"<{len(data) // 4}f", data)]
    if fmt == R16F:
        return "depth", [struct.unpack(f"<{len(data) // 2}e", data)]
    if fmt in R16:
        return "depth", [[v / 65535 for v in struct.unpack(f"<{len(data) // 2}H", data)]]
    if fmt in R8:
        return "display", [[v / 255 for v in data]]
    raise ValueError(f"DXGI format {fmt} is not supported")


def byte(v):
    return 0 if not v > 0 else 255 if v >= 1 else int(v * 255 + 0.5)


def to_rgb(kind, channels, exposure):
    if kind == "display":
        planes = [[byte(v) for v in c] for c in channels[:3]]
    elif kind == "color":
        planes = [[byte((max(v, 0) * exposure / (1 + max(v, 0) * exposure)) ** (1 / 2.2)) if v < math.inf else 255 for v in c]
                  for c in channels[:3]]
    elif kind == "two":
        top = max((abs(v) for c in channels for v in c if math.isfinite(v)), default=0) or 1
        planes = [[byte(v / top / 2 + 0.5) for v in c] for c in channels]
        planes.append([128] * len(planes[0]))
    else:
        finite = [v for v in channels[0] if math.isfinite(v)] or [0]
        low, high = min(finite), max(finite)
        planes = [[byte((v - low) / ((high - low) or 1)) for v in channels[0]]]
    if len(planes) == 1:
        planes *= 3
    out = bytearray(len(planes[0]) * 3)
    for i in range(3):
        out[i::3] = bytes(planes[i])
    return bytes(out)


def write_png(path, width, height, rgb):
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))
    rows = b"".join(b"\0" + rgb[y * width * 3:(y + 1) * width * 3] for y in range(height))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))


def convert(path, exposure):
    raw = path.read_bytes()
    magic, _, width, height, fmt, size, step, full_w, full_h, number, event, *_ = HEADER.unpack_from(raw)
    data = raw[HEADER.size:]
    if magic != b"DLTP" or len(data) != width * height * size:
        raise ValueError("not a complete picture")
    kind, channels = decode(fmt, data)
    write_png(path.with_suffix(".png"), width, height, to_rgb(kind, channels, exposure))
    print(f"{path.stem}: pass {number}, event {event}, {full_w}x{full_h}, every {step}. pixel, format {fmt}")
    for name, c in zip("xyzw" if kind in ("two", "depth") else "rgba", channels):
        values = sorted(v for v in c if math.isfinite(v)) or [0]
        n = len(values)
        print(f"    {name}: min {values[0]:.6g}  5% {values[n // 20]:.6g}  median {values[n // 2]:.6g}  "
              f"95% {values[n * 19 // 20]:.6g}  max {values[-1]:.6g}" + (f"  ({len(c) - n} not finite)" if n < len(c) else ""))
    if kind == "depth":
        # Things near the camera are mostly at the bottom of the picture, the sky is at the top.
        def middle(rows):
            values = sorted(v for y in rows for v in channels[0][y * width:(y + 1) * width])
            return values[len(values) // 2]
        edge = max(1, height // 10)
        print(f"    median of the top tenth {middle(range(edge)):.6g}, of the bottom tenth {middle(range(height - edge, height)):.6g}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("paths", nargs="+", type=Path)
    parser.add_argument("--exposure", type=float, default=1.0)
    args = parser.parse_args()
    files = []
    for path in args.paths:
        files += sorted(path.rglob("*.raw")) if path.is_dir() else [path]
    if not files:
        sys.exit("no .raw files found")
    bad = 0
    for path in files:
        try:
            convert(path, args.exposure)
        except (ValueError, struct.error) as error:
            print(f"{path.name}: {error}")
            bad = 1
    return bad


if __name__ == "__main__":
    sys.exit(main())
