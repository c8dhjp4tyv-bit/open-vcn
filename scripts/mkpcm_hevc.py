#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Write a small HEVC file with features that x265 lacks: tiles and PCM blocks.

usage: mkpcm_hevc.py <out.h265> <width> <height> <log2 CTB> <tile columns> <tile rows> [frames] [options]
Options, comma separated: slices (one per tile), nolf (no loop filter across
tiles), pcmnolf (no loop filter on PCM), uniform, wpp, d10 (10 bit)
"""
import random
import sys

LPS = """128 176 208 240 128 167 197 227 128 158 187 216 123 150 178 205 116 142 169 195 111 135 160 185 105 128 152 175
100 122 144 166 95 116 137 158 90 110 130 150 85 104 123 142 81 99 117 135 77 94 111 128 73 89 105 122 69 85 100 116 66 80
95 110 62 76 90 104 59 72 86 99 56 69 81 94 53 65 77 89 51 62 73 85 48 59 69 80 46 56 66 76 43 53 63 72 41 50 59 69 39 48 56
65 37 45 54 62 35 43 51 59 33 41 48 56 32 39 46 53 30 37 43 50 29 35 41 48 27 33 39 45 26 31 37 43 24 30 35 41 23 28 33 39
22 27 32 37 21 26 30 35 20 24 29 33 19 23 27 31 18 22 26 30 17 21 25 28 16 20 23 27 15 19 22 25 14 18 21 24 14 17 20 23 13
16 19 22 12 15 18 21 12 14 17 20 11 14 16 19 11 13 15 18 10 12 15 17 10 12 14 16 9 11 13 15 9 11 12 14 8 10 12 14 8 9 11
13 7 9 11 12 7 9 10 12 7 8 10 11 6 8 9 11 6 7 9 10 6 7 8 9 2 2 2 2"""
LPS = [int(x) for x in LPS.split()]
NEXT_LPS = [0, 0, 1, 2, 2, 4, 4, 5, 6, 7, 8, 9, 9, 11, 11, 12, 13, 13, 15, 15, 16, 16, 18, 18, 19, 19, 21, 21, 22, 22, 23, 24, 24,
            25, 26, 26, 27, 27, 28, 29, 29, 30, 30, 30, 31, 32, 32, 33, 33, 33, 34, 34, 35, 35, 35, 36, 36, 36, 37, 37, 37, 38, 38, 63]
SPLIT, PREV, CHROMA, PART, CBF_L, CBF_C = 0, 3, 4, 5, 6, 8
INIT = [139, 141, 157, 184, 63, 184, 111, 141, 94, 138]


class Bits:
    def __init__(s):
        s.b = []

    def u(s, n, v):
        s.b += [v >> i & 1 for i in range(n - 1, -1, -1)]

    def ue(s, v):
        n = (v + 1).bit_length()
        s.u(2 * n - 1, v + 1)

    def se(s, v):
        s.ue(2 * v - 1 if v > 0 else -2 * v)

    def end(s):
        s.b.append(1)
        s.align()

    def align(s):
        s.b += [0] * (-len(s.b) % 8)

    def bytes(s):
        return bytes(int("".join(map(str, s.b[i:i + 8])), 2) for i in range(0, len(s.b), 8))


class Cabac:
    """9.3.4: arithmetic encoder"""

    def __init__(s, qp):
        s.out, s.qp = Bits(), qp
        s.contexts()
        s.start()

    def contexts(s):
        s.state = []
        for v in INIT:
            pre = max(1, min(126, (((v >> 4) * 5 - 45) * s.qp >> 4) + ((v & 15) << 3) - 16))
            s.state.append([pre - 64, 1] if pre > 63 else [63 - pre, 0])

    def start(s):
        s.low, s.range, s.first, s.wait = 0, 510, 1, 0

    def put(s, b):
        if s.first:
            s.first = 0
        else:
            s.out.b.append(b)
        s.out.b += [1 - b] * s.wait
        s.wait = 0

    def renorm(s):
        while s.range < 256:
            if s.low < 256:
                s.put(0)
            elif s.low >= 512:
                s.low -= 512
                s.put(1)
            else:
                s.low -= 256
                s.wait += 1
            s.range <<= 1
            s.low <<= 1

    def bin(s, ctx, b):
        st = s.state[ctx]
        r = LPS[st[0] * 4 + (s.range >> 6 & 3)]
        s.range -= r
        if b != st[1]:
            s.low += s.range
            s.range = r
            if st[0] == 0:
                st[1] ^= 1
            st[0] = NEXT_LPS[st[0]]
        else:
            st[0] = min(62, st[0] + 1)
        s.renorm()

    def bypass(s, b):
        s.low <<= 1
        if b:
            s.low += s.range
        if s.low >= 1024:
            s.put(1)
            s.low -= 1024
        elif s.low < 512:
            s.put(0)
        else:
            s.low -= 512
            s.wait += 1

    def terminate(s, b):
        s.range -= 2
        if not b:
            s.renorm()
            return
        s.low += s.range
        s.range = 2
        s.renorm()
        s.put(s.low >> 9 & 1)
        s.out.u(2, (s.low >> 7 & 3) | 1)


def nal(kind, bits):
    data, out = bits if isinstance(bits, bytes) else bits.bytes(), bytearray(b"\0\0\0\1" + bytes([kind << 1, 1]))
    return bytes(out + escape(data))


def escape(data):
    out, zeros = bytearray(), 0
    for b in data:
        if zeros >= 2 and b < 4:
            out.append(3)
            zeros = 0
        out.append(b)
        zeros = zeros + 1 if b == 0 else 0
    return bytes(out)


def main():
    path, (W, H, C, TC, TR) = sys.argv[1], map(int, sys.argv[2:7])
    frames = int(sys.argv[7]) if len(sys.argv) > 7 else 2
    opt = sys.argv[8].split(",") if len(sys.argv) > 8 else []
    depth = 10 if "d10" in opt else 8
    r, qp, size = random.Random(W + TC * 7 + TR), 30, 1 << C
    cols, rows = (W + size - 1) // size, (H + size - 1) // size

    def borders(n, total):
        if "uniform" in opt:
            return [i * total // n for i in range(n + 1)]
        return sorted(r.sample(range(1, total), n - 1)) and [0] + sorted(r.sample(range(1, total), n - 1)) + [total] if n > 1 else [0, total]

    X, Y = borders(TC, cols), borders(TR, rows)
    out = b""

    def profile(b):
        b.u(8, 1 if depth == 8 else 2)
        b.u(32, 0x60000000 if depth == 8 else 0x20000000)
        b.u(4, 0b1001)
        b.u(32, 0)
        b.u(12, 0)
        b.u(8, 120)

    v = Bits()
    v.u(4, 0), v.u(2, 3), v.u(6, 0), v.u(3, 0), v.u(1, 1), v.u(16, 0xFFFF)
    profile(v)
    v.u(1, 1), v.ue(1), v.ue(0), v.ue(0), v.u(6, 0), v.ue(0), v.u(1, 0), v.u(1, 0), v.end()
    s = Bits()
    s.u(4, 0), s.u(3, 0), s.u(1, 1)
    profile(s)
    s.ue(0), s.ue(1), s.ue(W), s.ue(H), s.u(1, 0), s.ue(depth - 8), s.ue(depth - 8), s.ue(0), s.u(1, 1), s.ue(1), s.ue(0), s.ue(0)
    s.ue(0), s.ue(C - 3), s.ue(0), s.ue(min(C, 5) - 2), s.ue(0), s.ue(0)
    s.u(1, 0), s.u(1, 0), s.u(1, 0)                                     # lists, AMP, SAO
    s.u(1, 1), s.u(4, depth - 1), s.u(4, depth - 1), s.ue(0), s.ue(min(C, 5) - 3), s.u(1, "pcmnolf" in opt)
    s.ue(0), s.u(1, 0), s.u(1, 0), s.u(1, 0), s.u(1, 0), s.u(1, 0), s.end()
    p = Bits()
    p.ue(0), p.ue(0), p.u(1, 0), p.u(1, 0), p.u(3, 0), p.u(1, 0), p.u(1, 0), p.ue(0), p.ue(0), p.se(qp - 26), p.u(3, 0)
    p.se(0), p.se(0), p.u(1, 0), p.u(2, 0), p.u(1, 0), p.u(1, 1), p.u(1, "wpp" in opt)
    p.ue(TC - 1), p.ue(TR - 1), p.u(1, "uniform" in opt)
    if "uniform" not in opt:
        for i in range(TC - 1):
            p.ue(X[i + 1] - X[i] - 1)
        for i in range(TR - 1):
            p.ue(Y[i + 1] - Y[i] - 1)
    p.u(1, "nolf" not in opt), p.u(1, 0), p.u(1, 0), p.u(1, 0), p.u(1, 0), p.ue(0), p.u(1, 0), p.u(1, 0), p.end()

    for n in range(frames):
        out += nal(32, v) + nal(33, s) + nal(34, p)
        tile_of = {}
        level = {}                                                      # (x, y) in 8 pixel units -> depth of the block
        tiles = [(tx, ty) for ty in range(TR) for tx in range(TC)]
        groups = [[t] for t in tiles] if "slices" in opt else [tiles]
        for g, group in enumerate(groups):
            parts = []
            for t in group:
                tx, ty = t
                c = Cabac(qp)
                saved = None

                def unit(x, y, log2, d):
                    fits = x + (1 << log2) <= W and y + (1 << log2) <= H
                    if log2 > 3 and fits:
                        split = log2 == 6 or r.random() < 0.55
                        near = lambda a, b: tile_of.get((a >> 3, b >> 3)) == t and level[a >> 3, b >> 3] > d
                        c.bin(SPLIT + near(x - 1, y) + near(x, y - 1), int(split))
                    else:
                        split = log2 > 3
                    if split:
                        half = 1 << (log2 - 1)
                        for q in range(4):
                            a, b = x + half * (q & 1), y + half * (q >> 1)
                            if a < W and b < H:
                                unit(a, b, log2 - 1, d + 1)
                        return
                    for a in range(x >> 3, (x + (1 << log2)) >> 3):
                        for b in range(y >> 3, (y + (1 << log2)) >> 3):
                            tile_of[a, b], level[a, b] = t, d
                    if log2 == 3:
                        c.bin(PART, 1)
                    pcm = r.random() < 0.6
                    c.terminate(int(pcm))
                    if pcm:
                        c.out.align()
                        k = 1 << log2
                        base = r.randrange(40, 180) << (depth - 8)
                        sx, sy = r.randint(-2, 2), r.randint(-2, 2)
                        for b in range(k):
                            for a in range(k):
                                c.out.u(depth, max(0, min((1 << depth) - 1, base + sx * a + sy * b + r.randint(0, 6))))
                        for _ in range(2):
                            base = r.randrange(90, 160) << (depth - 8)
                            for _ in range(k * k // 4):
                                c.out.u(depth, base + r.randint(0, 5))
                        c.start()
                        return
                    c.bin(PREV, 1)
                    m = r.randrange(3)
                    c.bypass(int(m > 0))
                    if m:
                        c.bypass(m - 1)
                    c.bin(CHROMA, 0)
                    c.bin(CBF_C, 0), c.bin(CBF_C, 0), c.bin(CBF_L + 1, 0)

                last = (X[tx + 1] - 1, Y[ty + 1] - 1)
                for y in range(Y[ty], Y[ty + 1]):
                    for x in range(X[tx], X[tx + 1]):
                        unit(x * size, y * size, C, 0)
                        if "wpp" in opt and x == X[tx] + 1:
                            saved = [list(q) for q in c.state]
                        end = (x, y) == last
                        c.terminate(int(end and t == group[-1]))
                        if end and t != group[-1]:
                            c.terminate(1)
                        if end:
                            c.out.align()
                            parts.append(c.out.bytes())
                        elif "wpp" in opt and x == X[tx + 1] - 1:
                            c.terminate(1)
                            c.out.align()
                            parts.append(c.out.bytes())
                            c.out = Bits()
                            c.start()
                            c.contexts()
                            if saved:
                                c.state = saved
                            saved = None
            address = Y[group[0][1]] * cols + X[group[0][0]]
            h = Bits()
            h.u(1, g == 0), h.u(1, 0), h.ue(0)
            if g:
                h.u((cols * rows - 1).bit_length(), address)
            h.ue(2), h.se(0)
            sizes, whole = [], b"\x80"                                  # entry points count the escape bytes too
            for q in parts:
                before = len(escape(whole))
                whole += q
                sizes.append(len(escape(whole)) - before)
            h.ue(len(parts) - 1)
            if len(parts) > 1:
                h.ue(31)
                for q in sizes[:-1]:
                    h.u(32, q - 1)
            h.end()
            out += nal(19, h.bytes() + b"".join(parts))
    open(path, "wb").write(out)


main()
