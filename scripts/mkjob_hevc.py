#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build decode jobs (driver-format messages) from an HEVC Annex B file.

Main and Main 10 profile, short-term references.
usage: mkjob_hevc.py <in.h265> <out.job> [max frames]      SWIZZLE=25: tiled target
SLOTS=n: n more picture slots, used in turn, as drivers do
"""
import os
import struct
import sys


class Bits:
    def __init__(s, b):
        s.b = b.replace(b"\0\0\3", b"\0\0") + b"\0" * 8
        s.p = 0

    def u(s, n):
        v = 0
        for _ in range(n):
            v = v << 1 | (s.b[s.p >> 3] >> (7 - (s.p & 7)) & 1)
            s.p += 1
        return v

    def ue(s):
        z = 0
        while not s.u(1):
            z += 1
        return (1 << z) - 1 + s.u(z)

    def se(s):
        k = s.ue()
        return (k + 1) // 2 if k & 1 else -(k // 2)


def al(v, a):
    return (v + a - 1) // a * a


def st_rps(b, idx, sets, num):
    """-> [(delta poc, used)], sorted: before (nearest first), then after"""
    if idx and b.u(1):
        d = b.ue() + 1 if idx == num else 1
        sign = b.u(1)
        delta = (1 - 2 * sign) * (b.ue() + 1)
        ref = [x for x in sets[idx - d]] + [(0, 1)]
        out = []
        for dp, _ in ref:
            used = b.u(1)
            keep = used or b.u(1)
            if keep:
                out.append((dp + delta, used))
        out = [x for x in out if x[0]]
        return sorted((x for x in out if x[0] < 0), reverse=True) + sorted(x for x in out if x[0] > 0)
    neg, pos, out, p = b.ue(), b.ue(), [], 0
    for _ in range(neg):
        p -= b.ue() + 1
        out.append((p, b.u(1)))
    p = 0
    for _ in range(pos):
        p += b.ue() + 1
        out.append((p, b.u(1)))
    return out


INTRA = [16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 17, 16, 17, 16, 17, 18, 17, 18, 18, 17, 18, 21, 19, 20, 21, 20, 19, 21, 24, 22,
         22, 24, 24, 22, 22, 24, 25, 25, 27, 30, 27, 25, 25, 29, 31, 35, 35, 31, 29, 36, 41, 44, 41, 36, 47, 54, 54, 47,
         65, 70, 65, 88, 88, 115]
INTER = [16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 17, 17, 17, 17, 17, 18, 18, 18, 18, 18, 18, 20, 20, 20, 20, 20, 20, 20, 24, 24,
         24, 24, 24, 24, 24, 24, 25, 25, 25, 25, 25, 25, 25, 28, 28, 28, 28, 28, 28, 33, 33, 33, 33, 33, 41, 41, 41, 41,
         54, 54, 54, 71, 71, 91]


def default_lists():
    """-> lists[size][matrix] = (DC, 16 or 64 values in coded order)"""
    return [[(16, [16] * 16) if size == 0 else (16, INTRA if m < 3 else INTER) for m in range(6)] for size in range(4)]


def scaling_lists(b):
    out = default_lists()
    for size in range(4):
        for m in range(0, 6, 3 if size == 3 else 1):
            if not b.u(1):
                d = b.ue() * (3 if size == 3 else 1)
                out[size][m] = out[size][m - d] if d else default_lists()[size][m]
                continue
            nxt, dc, v = 8, 16, []
            if size > 1:
                nxt = dc = b.se() + 8
            for _ in range(16 if size == 0 else 64):
                nxt = (nxt + b.se()) & 255
                v.append(nxt)
            out[size][m] = (dc, v)
    return out


def ptl(b, layers):
    b.u(88)
    b.u(8)
    f = [(b.u(1), b.u(1)) for _ in range(layers)]
    if layers:
        b.u(2 * (8 - layers))
    for a, c in f:
        b.u(88 if a else 0), b.u(8 if c else 0)


def sps(d):
    b, s = Bits(d), {}
    b.u(4)
    ml = b.u(3)
    b.u(1)
    ptl(b, ml)
    b.ue()
    s["cf"] = b.ue()
    s["w"], s["h"] = b.ue(), b.ue()
    if b.u(1):
        [b.ue() for _ in range(4)]
    s["bdl"], s["bdc"], s["l2poc"] = b.ue(), b.ue(), b.ue()
    for _ in range(ml + 1 if b.u(1) else 1):
        s["dpbm1"] = b.ue()
        b.ue(), b.ue()
    s["mincb"], s["dcb"], s["mintb"], s["dtb"], s["hinter"], s["hintra"] = (b.ue() for _ in range(6))
    s["sl"] = b.u(1)
    s["lists"] = scaling_lists(b) if s["sl"] and b.u(1) else default_lists()
    s["amp"], s["sao"], s["pcm"], s["pcmf"] = b.u(1), b.u(1), b.u(1), [0] * 5
    if s["pcm"]:
        s["pcmf"] = [b.u(4), b.u(4), b.ue(), b.ue(), b.u(1)]
    n = b.ue()
    s["rps"] = []
    for i in range(n):
        s["rps"].append(st_rps(b, i, s["rps"], n))
    s["lt"] = b.u(1)
    if s["lt"]:
        sys.exit("long-term references are not supported")
    s["tmvp"], s["sis"] = b.u(1), b.u(1)
    return s


def pps(d):
    b, p = Bits(d), {}
    b.ue(), b.ue()
    p["dep"], p["outf"], p["extra"], p["sdh"], p["cinit"] = b.u(1), b.u(1), b.u(3), b.u(1), b.u(1)
    p["l0"], p["l1"], p["qp"], p["cip"], p["tskip"], p["cuqpd"] = b.ue(), b.ue(), b.se(), b.u(1), b.u(1), b.u(1)
    p["dqd"] = b.ue() if p["cuqpd"] else 0
    p["cb"], p["cr"], p["sco"], p["wp"], p["wb"], p["tqb"], p["tiles"], p["wpp"] = (
        b.se(), b.se(), b.u(1), b.u(1), b.u(1), b.u(1), b.u(1), b.u(1))
    p["cols"], p["rows"], p["uni"], p["lft"] = 0, 0, 0, 0
    p["w"], p["hh"] = [], []
    if p["tiles"]:
        p["cols"], p["rows"], p["uni"] = b.ue(), b.ue(), b.u(1)
        if not p["uni"]:
            p["w"], p["hh"] = [b.ue() for _ in range(p["cols"])], [b.ue() for _ in range(p["rows"])]
        p["lft"] = b.u(1)
    p["lfs"], p["dbo"], p["dbd"], p["beta"], p["tc"] = b.u(1), 0, 0, 0, 0
    if b.u(1):
        p["dbo"], p["dbd"] = b.u(1), b.u(1)
        if not p["dbd"]:
            p["beta"], p["tc"] = b.se(), b.se()
    p["lists"] = scaling_lists(b) if b.u(1) else None
    p["lm"], p["pml"], p["she"] = b.u(1), b.ue(), b.u(1)
    return p


def tiles(p, sizes, count, n, total):
    """-> sizes of the tile columns or rows minus 1"""
    k = p[count] + 1
    v = [(i + 1) * total // k - i * total // k - 1 for i in range(k)] if p["uni"] else list(p[sizes])
    if not p["uni"]:
        v.append(total - sum(x + 1 for x in v) - 1)
    return (v + [0] * n)[:n]


def main():
    data = open(sys.argv[1], "rb").read()
    limit = int(sys.argv[3]) if len(sys.argv) > 3 else 1000
    pos, i = [], data.find(b"\0\0\1")
    while i >= 0:
        pos.append(i)
        i = data.find(b"\0\0\1", i + 3)
    S = P = None
    frames, prev = [], 0
    for k, a in enumerate(pos):
        n = data[a + 3:pos[k + 1] if k + 1 < len(pos) else len(data)].rstrip(b"\0")
        t, tid = n[0] >> 1 & 63, (n[1] & 7) - 1
        if t == 33:
            S = sps(n[2:])
        elif t == 34:
            P = pps(n[2:])
        elif t < 32:
            b = Bits(n[2:300])
            if b.u(1):
                if 16 <= t <= 23:
                    b.u(1)
                b.ue(), b.u(P["extra"])
                st, poc, rps, bits, sidx = b.ue(), 0, [], 0, 0
                if P["outf"]:
                    b.u(1)
                if t not in (19, 20):
                    m = 1 << (S["l2poc"] + 4)
                    lsb = b.u(S["l2poc"] + 4)
                    msb = prev - prev % m if not 16 <= t <= 23 else 0
                    if not 16 <= t <= 23:
                        if lsb < prev % m and prev % m - lsb >= m // 2:
                            msb += m
                        elif lsb > prev % m and lsb - prev % m > m // 2:
                            msb -= m
                    poc = msb + lsb
                    num = len(S["rps"])
                    if not b.u(1):
                        q = b.p
                        rps = st_rps(b, num, S["rps"], num)
                        bits = b.p - q
                    elif num > 1:
                        sidx = b.u((num - 1).bit_length())
                        rps = S["rps"][sidx]
                    else:
                        rps = S["rps"][0]
                if tid == 0 and not (t <= 14 and t % 2 == 0) and not 6 <= t <= 9:
                    prev = poc
                frames.append(dict(t=t, st=st, poc=poc, rps=rps, bits=bits, S=S, P=P, bs=b"", n=0,
                                   ref=not (t <= 14 and t % 2 == 0)))
            frames[-1]["bs"] += b"\0\0\1" + n
            frames[-1]["n"] += 1
    frames = frames[:limit]
    s = frames[0]["S"]
    deep = s["bdl"] > 0 or s["bdc"] > 0
    if s["cf"] != 1 or s["bdl"] not in (0, 2) or s["bdc"] != s["bdl"]:
        sys.exit("only 4:2:0 with 8 or 10 bit is supported")
    more = int(os.environ.get("SLOTS", "0"))
    W, H, nr = s["w"], s["h"], s["dpbm1"] + 2 + more
    last = -1
    swz = int(os.environ.get("SWIZZLE", "0"))
    mode = 0 if swz else 1
    pitch, dh = al(W, 256), al(H, 256 if swz else 32)
    align = 64 if deep else 32
    dpb = al(al(W, align) * al(H, align) * (9 if deep else 6) // 4, 256) * nr
    dt = pitch * dh * 3 // (1 if deep else 2)
    ctx = ((W + 255) // 16) * ((H + 255) // 16) * 16 * nr + 52 * 1024
    if deep:
        ctx = nr * ((W + 63) // 64) * 256 * ((H + 63) // 64) + 24576 + 2 * ((H + 255) // 256 * 4096 + 1024)
    out = [struct.pack("<8I", 0x424A4356, W, H, pitch, dh, dt, len(frames), 0x110)]
    have, info = {}, []                             # poc -> slot
    for f in frames:
        s, p, poc = f["S"], f["P"], f["poc"]
        if 16 <= f["t"] <= 20:
            have = {}
        want = [poc + d for d, _ in f["rps"]]
        missing = [x for x in want if x not in have]
        if missing:
            sys.exit(f"missing references {missing} for POC {poc}")
        have = {x: have[x] for x in want}
        free = set(range(nr)) - set(have.values())
        slot = min(free, key=lambda x: (x <= last, x)) if more else min(free)
        last = slot
        bs = f["bs"].ljust(al(len(f["bs"]), 128), b"\0")
        dec = struct.pack("<18I", 0x10, 0, W, H, len(bs), dpb, dt, 0, 0, ctx, 0x20000, 0, 0, 0, 0, 0, 0, 0xA1F)
        dec += struct.pack("<7I", al(W, align), al(H, 64), 0, 0, mode, 0, 0)
        dec += struct.pack("<11I", pitch, pitch // 2, 0, swz, mode, 0, 0, 0, 0, 0, 0)
        dec += struct.pack("<6I", pitch * dh * (2 if deep else 1), 0, 0, 0, 0, al(W // 2, 32))
        dec = dec.ljust(192, b"\0")
        sf = (s["sl"] | s["amp"] << 1 | s["sao"] << 2 | s["pcm"] << 3 | s["pcmf"][4] << 4 | s["lt"] << 5 |
              s["tmvp"] << 6 | s["sis"] << 7 | bool(f["bits"]) << 11)
        pf = 0
        for sh, v in enumerate(("dep", "outf", "sdh", "cinit", "cip", "tskip", "cuqpd", "sco", "wp", "wb", "tqb",
                                "tiles", "wpp", "uni", "lft", "lfs", "dbo", "dbd", "lm", "she")):
            pf |= p[v] << sh
        lst = list(have.items())
        idx = {x: k for k, (x, _) in enumerate(lst)}
        before = [idx[poc + d] for d, u in f["rps"] if u and d < 0]
        after = [idx[poc + d] for d, u in f["rps"] if u and d > 0]
        pad = lambda v, n: bytes(v) + b"\xff" * (n - len(v))
        h = struct.pack("<2I20B4b4B", sf, pf, 1, s["bdl"], s["bdc"], s["l2poc"], s["dpbm1"], s["mincb"], s["dcb"], s["mintb"],
                        s["dtb"], s["hinter"], s["hintra"], s["pcmf"][0], s["pcmf"][1], s["pcmf"][2], s["pcmf"][3],
                        p["extra"], len(s["rps"]), 0, p["l0"], p["l1"], p["cb"], p["cr"], p["beta"], p["tc"],
                        p["dqd"], p["cols"], p["rows"], p["pml"])
        ctb = 1 << (s["mincb"] + 3 + s["dcb"])
        h += struct.pack("<40H", *(tiles(p, "w", "cols", 19, (W + ctb - 1) // ctb) + tiles(p, "hh", "rows", 21, (H + ctb - 1) // ctb)))
        h += struct.pack("<b3Bi", p["qp"], 0, slot, 0, poc)
        h += pad([v for _, v in lst], 16) + struct.pack("<16i", *([x for x, _ in lst] + [0] * (16 - len(lst))))
        h += pad(before, 8) + pad(after, 8) + pad([], 8)
        lists = p["lists"] or s["lists"]
        h += bytes(lists[2][m][0] for m in range(6)) + bytes(lists[3][m][0] for m in (0, 3))
        h += bytes([0xFF, 0 if f["ref"] else 1, deep, deep, 0, 0, 0, 0]) + b"\0" * 30
        h = h.ljust(276, b"\0") + struct.pack("<I", f["bits"]) + b"\0" * 16
        assert len(h) == 296
        msg = struct.pack("<6I", 40, 248 + len(h), 2, 1, 0x1234, len(info) + 1)
        msg += struct.pack("<4I", 2, 56, 192, 0) + struct.pack("<4I", 13, 248, len(h), 0) + dec + h
        msg = msg.ljust(0x1000, b"\0") + b"".join(bytes(lists[size][m][1]) for size in range(3) for m in range(6))
        msg += bytes(lists[3][0][1] + lists[3][3][1])
        out.append(struct.pack("<2I", len(msg), len(bs)) + msg + bs)
        info.append(f"{'BPI'[f['st']]}{f['t']} poc{poc} slot{slot} b{len(before)} a{len(after)} n{f['n']} {len(f['bs'])}B")
        have[poc] = slot
    open(sys.argv[2], "wb").write(b"".join(out))
    print(f"{sys.argv[2]}: {W}x{H} pitch {pitch} height {dh} frames {len(frames)}:", "; ".join(info[:5]))


main()
