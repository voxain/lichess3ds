#!/usr/bin/env python3
"""Builds a 3DS Home Menu banner (.bnr) from a 256x128 PNG and a WAV jingle. Standard library only.

A .bnr is a CBMD container: an LZ11-compressed CGFX model holding the banner image as a
256x128 RGBA4444 texture, followed by the jingle as a CWAV. The fixed CGFX model header in
tools/banner/cgfx_header.bin comes from bannertool by Steveice10 (MIT, see
tools/banner/LICENSE-bannertool.txt); the rest of this file is an independent implementation
of the formats documented at https://www.3dbrew.org/wiki/CBMD and /CWAV.

Usage: make_banner.py banner.png jingle.wav out.bnr
"""
import os
import struct
import sys
import wave
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))


# ---------- PNG (8-bit RGB/RGBA, non-interlaced) ----------

def read_png(path):
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    pos, idat, w = 8, b"", 0
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            w, h, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if depth != 8 or ctype not in (2, 6) or interlace:
                raise ValueError("need 8-bit RGB(A), non-interlaced PNG")
            bpp = 4 if ctype == 6 else 3
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            break
    raw = zlib.decompress(idat)
    stride = w * bpp
    out, prev, i = bytearray(), bytearray(stride), 0
    for _ in range(h):
        f = raw[i]
        line = bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if f == 1: line[x] = (line[x] + a) & 0xFF
            elif f == 2: line[x] = (line[x] + b) & 0xFF
            elif f == 3: line[x] = (line[x] + ((a + b) >> 1)) & 0xFF
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 0xFF
        prev = line
        for x in range(w):
            px = line[x * bpp:(x + 1) * bpp]
            out += px if bpp == 4 else px + b"\xff"
    return w, h, bytes(out)


# ---------- texture: 8x8 Morton-tiled RGBA4444 ----------

def to_tiles_rgba4444(rgba, w, h):
    out = bytearray(w * h * 2)
    for y in range(h):
        for x in range(w):
            idx = ((((y >> 3) * (w >> 3) + (x >> 3)) << 6) +
                   ((x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3)))
            r, g, b, a = rgba[(y * w + x) * 4:(y * w + x) * 4 + 4]
            struct.pack_into("<H", out, idx * 2, ((r >> 4) << 12) | ((g >> 4) << 8) | ((b >> 4) << 4) | (a >> 4))
    return bytes(out)


# ---------- LZ11 ----------

def lz11_compress(src):
    n = len(src)
    out = bytearray([0x11, n & 0xFF, (n >> 8) & 0xFF, (n >> 16) & 0xFF])
    i = 0
    # hash of 3-byte prefixes -> recent positions, for fast match search
    table = {}
    while i < n:
        flag_pos = len(out)
        out.append(0)
        flags = 0
        for bit in range(8):
            if i >= n:
                break
            best_len, best_disp = 0, 0
            if i + 3 <= n:
                key = src[i:i + 3]
                for j in reversed(table.get(key, [])[-48:]):
                    disp = i - j
                    if disp > 0x1000:
                        break
                    L = 3
                    maxl = min(0x10110, n - i)
                    while L < maxl and src[j + L] == src[i + L]:
                        L += 1
                    if L > best_len:
                        best_len, best_disp = L, disp
                        if L == maxl:
                            break
            if best_len >= 3:
                flags |= 0x80 >> bit
                d = best_disp - 1
                if best_len <= 0x10:
                    out += bytes([((best_len - 1) << 4) | (d >> 8), d & 0xFF])
                elif best_len <= 0x110:
                    L = best_len - 0x11
                    out += bytes([L >> 4, ((L & 0xF) << 4) | (d >> 8), d & 0xFF])
                else:
                    L = best_len - 0x111
                    out += bytes([0x10 | (L >> 12), (L >> 4) & 0xFF, ((L & 0xF) << 4) | (d >> 8), d & 0xFF])
                step = best_len
            else:
                out.append(src[i])
                step = 1
            for k in range(i, min(i + step, n - 2)):
                table.setdefault(src[k:k + 3], []).append(k)
            i += step
        out[flag_pos] = flags
    return bytes(out)


def lz11_decompress(src):
    assert src[0] == 0x11
    n = src[1] | (src[2] << 8) | (src[3] << 16)
    out, i = bytearray(), 4
    while len(out) < n:
        flags = src[i]; i += 1
        for bit in range(8):
            if len(out) >= n:
                break
            if flags & (0x80 >> bit):
                b0 = src[i]
                ind = b0 >> 4
                if ind == 0:
                    L = (((b0 & 0xF) << 4) | (src[i + 1] >> 4)) + 0x11
                    d = ((src[i + 1] & 0xF) << 8) | src[i + 2]; i += 3
                elif ind == 1:
                    L = (((b0 & 0xF) << 12) | (src[i + 1] << 4) | (src[i + 2] >> 4)) + 0x111
                    d = ((src[i + 2] & 0xF) << 8) | src[i + 3]; i += 4
                else:
                    L = ind + 1
                    d = ((b0 & 0xF) << 8) | src[i + 1]; i += 2
                for _ in range(L):
                    out.append(out[-d - 1])
            else:
                out.append(src[i]); i += 1
    return bytes(out)


# ---------- CWAV (PCM16) ----------

def align(v, a):
    return (v + a - 1) & ~(a - 1)


def build_cwav(pcm16, channels, rate):
    frames = len(pcm16) // (2 * channels)
    header_size = align(0x2C, 0x20)
    info_size = align(0x20 + channels * (8 + 20), 0x20)
    data_hdr = align(8, 0x20)
    data_size = data_hdr + len(pcm16)
    total = header_size + info_size + data_size
    out = bytearray(total)
    struct.pack_into("<4sHHIIHH", out, 0, b"CWAV", 0xFEFF, header_size, 0x02010000, total, 2, 0)
    struct.pack_into("<HHII", out, 0x14, 0x7000, 0, header_size, info_size)
    struct.pack_into("<HHII", out, 0x20, 0x7001, 0, header_size + info_size, data_size)
    o = header_size
    struct.pack_into("<4sIBBHIIII", out, o, b"INFO", info_size, 1, 0, 0, rate, 0, frames, 0)
    struct.pack_into("<I", out, o + 0x1C, channels)                     # channel reference table
    per_channel = len(pcm16) // channels
    for c in range(channels):
        struct.pack_into("<HHI", out, o + 0x20 + c * 8, 0x7100, 0, 4 + channels * 8 + c * 20)
        info = o + 0x20 + channels * 8 + c * 20
        struct.pack_into("<HHIHHII", out, info, 0x1F00, 0, (data_hdr - 8) + c * per_channel, 0, 0, 0xFFFFFFFF, 0)
    d = header_size + info_size
    struct.pack_into("<4sI", out, d, b"DATA", data_size)
    samples = struct.unpack("<%dh" % (len(pcm16) // 2), pcm16)
    for c in range(channels):   # de-interleave
        chan = samples[c::channels]
        struct.pack_into("<%dh" % len(chan), out, d + data_hdr + c * per_channel, *chan)
    return bytes(out)


def read_wav(path):
    with wave.open(path, "rb") as w:
        if w.getsampwidth() != 2:
            raise ValueError("WAV must be 16-bit PCM")
        return w.readframes(w.getnframes()), w.getnchannels(), w.getframerate()


# ---------- CBMD / BNR ----------

def build_bnr(png, wav):
    w, h, rgba = read_png(png)
    if (w, h) != (256, 128):
        raise ValueError("banner image must be 256x128, got %dx%d" % (w, h))
    cgfx = open(os.path.join(HERE, "banner", "cgfx_header.bin"), "rb").read() + to_tiles_rgba4444(rgba, w, h)
    comp = lz11_compress(cgfx)
    assert lz11_decompress(comp) == cgfx, "LZ11 round trip failed"
    pcm, ch, rate = read_wav(wav)
    cwav = build_cwav(pcm, ch, rate)
    header_size = 0x88
    cgfx_off = header_size
    cwav_off = align(cgfx_off + len(comp), 0x10)
    out = bytearray(cwav_off + len(cwav))
    struct.pack_into("<4sI", out, 0, b"CBMD", 0)
    struct.pack_into("<I", out, 8, cgfx_off)             # common CGFX; 13 regional slots stay 0
    struct.pack_into("<I", out, 0x84, cwav_off)
    out[cgfx_off:cgfx_off + len(comp)] = comp
    out[cwav_off:] = cwav
    return bytes(out)


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    data = build_bnr(sys.argv[1], sys.argv[2])
    open(sys.argv[3], "wb").write(data)
    print("wrote %s (%d bytes)" % (sys.argv[3], len(data)))
