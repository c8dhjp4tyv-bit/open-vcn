#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build decode jobs (driver-format messages) from an H.264 Annex B file.

4:2:0 8-bit streams.  Long-term references only for whole frames.
usage: mkjob.py <in.h264> <out.job> [max frames]

SWIZZLE=25 in the environment asks for a tiled target like the Android driver.
"""
import os
import struct
import sys


class Bits:
    def __init__(s, b):
        s.b = b.replace(b"\0\0\3", b"\0\0")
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


Z4 = [0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15]
Z8 = [0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21,
      28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61,
      54, 47, 55, 62, 63]
# default matrices in coded order (tables 7-3 and 7-4)
DEFAULT = [[6, 13, 13, 20, 20, 20, 28, 28, 28, 28, 32, 32, 32, 37, 37, 42],
           [10, 14, 14, 20, 20, 20, 24, 24, 24, 24, 27, 27, 27, 30, 30, 34],
           [6, 10, 10, 13, 11, 13, 16, 16, 16, 16, 18, 18, 18, 18, 18, 23, 23, 23, 23, 23, 23, 25, 25, 25, 25, 25, 25, 25,
            27, 27, 27, 27, 27, 27, 27, 27, 29, 29, 29, 29, 29, 29, 29, 31, 31, 31, 31, 31, 31, 33, 33, 33, 33, 33, 36, 36,
            36, 36, 38, 38, 38, 40, 40, 42],
           [9, 13, 13, 15, 13, 15, 17, 17, 17, 17, 19, 19, 19, 19, 19, 21, 21, 21, 21, 21, 21, 22, 22, 22, 22, 22, 22, 22,
            24, 24, 24, 24, 24, 24, 24, 24, 25, 25, 25, 25, 25, 25, 25, 27, 27, 27, 27, 27, 27, 28, 28, 28, 28, 28, 30, 30,
            30, 30, 32, 32, 32, 33, 33, 35]]
FLAT = [[16] * 16] * 6 + [[16] * 64] * 2


def matrices(b, count, base):
    """scaling_list() for all lists; base: what a missing first list falls back to"""
    out = []
    for i in range(8):
        size = 16 if i < 6 else 64
        default = DEFAULT[(0 if i < 3 else 1) if i < 6 else i - 4]
        fallback = out[-1] if i in (1, 2, 4, 5) else base[i] if base else default
        if i >= count or not b.u(1):
            out.append(fallback)
            continue
        last, nxt, v = 8, 8, []
        for j in range(size):
            if nxt:
                nxt = (last + b.se()) & 255
                if j == 0 and nxt == 0:
                    v = default
                    break
            last = nxt or last
            v.append(last)
        out.append(v)
    return out


def al(v, a):
    return (v + a - 1) // a * a


def sps(d):
    b = Bits(d)
    s = {"profile": b.u(8)}
    b.u(8)
    s["level"] = b.u(8)
    b.ue()
    s["cf"], s["bdl"], s["bdc"], s["lists"] = 1, 0, 0, None
    if s["profile"] in (100, 110, 122):
        s["cf"], s["bdl"], s["bdc"] = b.ue(), b.ue(), b.ue()
        b.u(1)
        s["lists"] = matrices(b, 8, None) if b.u(1) else None
    s["l2fn"], s["poct"], s["l2poc"] = b.ue(), b.ue(), 0
    if s["poct"] == 0:
        s["l2poc"] = b.ue()
    elif s["poct"] == 1:
        s["zero"], s["nonref"], s["bottom"] = b.u(1), b.se(), b.se()
        s["cycle"] = [b.se() for _ in range(b.ue())]
    s["refs"], s["gaps"] = b.ue(), b.u(1)
    s["w"], s["h"] = (b.ue() + 1) * 16, (b.ue() + 1) * 16
    s["fmo"] = b.u(1)
    s["mbaff"] = 0 if s["fmo"] else b.u(1)
    s["h"] *= 2 - s["fmo"]
    s["d8"] = b.u(1)
    return s


def pps(d, s):
    b = Bits(d)
    b.ue(), b.ue()
    p = {"cabac": b.u(1), "bfpoc": b.u(1)}
    if b.ue():
        sys.exit("slice groups are not supported")
    p["l0"], p["l1"], p["wp"], p["wb"] = b.ue(), b.ue(), b.u(1), b.u(2)
    p["qp"], p["qs"], p["cqp"], p["dbc"] = b.se(), b.se(), b.se(), b.u(1)
    p["cip"], p["rpc"], p["t8"], p["cqp2"], p["lists"] = b.u(1), b.u(1), 0, p["cqp"], s["lists"]
    n = len(b.b) * 8 - 1
    while not b.b[n >> 3] >> (7 - (n & 7)) & 1:
        n -= 1
    if b.p < n:
        p["t8"] = b.u(1)
        if b.u(1):
            p["lists"] = matrices(b, 6 + 2 * p["t8"], s["lists"])
        p["cqp2"] = b.se()
    return p


def marking(b, s, p, t, st, ref, field):
    """Read the slice header from the reference counts to dec_ref_pic_marking() -> its commands, or None"""
    if st == 1:
        b.u(1)
    count = [p["l0"], p["l1"]]
    if st != 2 and b.u(1):
        count = [b.ue(), b.ue() if st == 1 else 0]
    lists = {0: 1, 1: 2, 2: 0}[st]
    for _ in range(lists):                              # ref_pic_list_modification()
        if b.u(1):
            while b.ue() != 3:
                b.ue()
    if (p["wp"] and st == 0) or (p["wb"] == 1 and st == 1):
        b.ue(), b.ue()
        for k in range(lists):
            for _ in range(count[k] + 1):
                if b.u(1):
                    b.se(), b.se()
                if b.u(1):
                    b.se(), b.se(), b.se(), b.se()
    if not ref:
        return None
    if t == 5:
        b.u(1)
        if b.u(1):
            sys.exit("long-term IDR pictures are not supported")
        return None
    if not b.u(1):
        return None
    ops = []
    while op := b.ue():
        ops.append((op, *(b.ue() for _ in range(2 if op == 3 else op != 5))))
    if field and ops:
        sys.exit("marking commands of fields are not supported")
    return ops


def mark(refs, f, most, max_fn):
    """Reference marking of 8.2.5: the references that are left before this picture joins them"""
    f["lt"] = None
    if f["ops"] is None:                                # the oldest short-term one goes
        short = [r for r in refs if r["lt"] is None]
        if len(refs) >= most and short:
            refs.remove(min(short, key=lambda r: r["fn"] - (max_fn if r["fn"] > f["fn"] else 0)))
        return refs
    for op, *v in f["ops"]:
        pic = (f["fn"] - v[0] - 1) % max_fn if op in (1, 3) else None
        if op == 1:
            refs = [r for r in refs if r["lt"] is not None or r["fn"] != pic]
        elif op == 2:
            refs = [r for r in refs if r["lt"] != v[0]]
        elif op == 3:
            refs = [r for r in refs if r["lt"] != v[1]]
            for r in refs:
                if r["lt"] is None and r["fn"] == pic:
                    r["lt"] = v[1]
        elif op == 4:
            refs = [r for r in refs if r["lt"] is None or r["lt"] < v[0]]
        elif op == 6:
            refs = [r for r in refs if r["lt"] != v[0]]
            f["lt"] = v[0]
        else:
            sys.exit("memory_management_control_operation 5 is not supported")
    return refs


def poc_type_1(s, offset, f):
    """-> what 8.2.1.2 expects for the top field and for the bottom field"""
    n = offset + f["fn"] if s["cycle"] else 0
    if n and not f["ref"]:
        n -= 1
    expected = sum(s["cycle"][k % len(s["cycle"])] for k in range(n)) + (0 if f["ref"] else s["nonref"])
    return expected, expected + s["bottom"]


def nal_units(data):
    pos, i = [], data.find(b"\0\0\1")
    while i >= 0:
        pos.append(i)
        i = data.find(b"\0\0\1", i + 3)
    for k, a in enumerate(pos):
        yield data[a + 3:pos[k + 1] if k + 1 < len(pos) else len(data)].rstrip(b"\0")


def main():
    limit = int(sys.argv[3]) if len(sys.argv) > 3 else 1000
    S = P = None
    frames = []
    for n in nal_units(open(sys.argv[1], "rb").read()):
        t, ref = n[0] & 31, n[0] >> 5 & 3
        if t == 7:
            S = sps(n[1:])
        elif t == 8:
            P = pps(n[1:], S)
        elif t in (1, 5):
            b = Bits(n[1:400])
            first, st, _ = b.ue(), b.ue() % 5, b.ue()
            fn = b.u(S["l2fn"] + 4)
            field = 0 if S["fmo"] else b.u(1)           # 1 top, 2 bottom
            if field:
                field += b.u(1)
            if t == 5:
                b.ue()
            lsb = b.u(S["l2poc"] + 4) if S["poct"] == 0 else 0
            deltas = S["poct"] == 0 or S["poct"] == 1 and not S["zero"]
            shift = b.se() if S["poct"] == 1 and deltas else 0
            delta = b.se() if deltas and P["bfpoc"] and not field else 0
            if P["rpc"]:
                b.ue()
            if first == 0:
                frames.append(dict(idr=t == 5, ref=ref, fn=fn, lsb=lsb, S=S, P=P, bs=b"", st=st, n=0, field=field, delta=delta, second=False,
                                   shift=shift, ops=marking(b, S, P, t, st, ref, field)))
                f = frames[-2] if len(frames) > 1 else None
                frames[-1]["second"] = bool(f and field and f["field"] == 3 - field and not f["second"] and f["fn"] == fn)
            frames[-1]["bs"] += b"\0\0\1" + n
            frames[-1]["n"] += 1
    frames = frames[:limit]
    s = frames[0]["S"]
    W, H, nr = s["w"], s["h"], max(s["refs"], 1) + 1
    dpb = al(al(W, 32) * al(H, 32) * 3 // 2, 1024) * nr
    swz = int(os.environ.get("SWIZZLE", "0"))
    mode = 0 if swz else 1              # address mode: GFX10 or GFX9
    pitch, dh = al(W, 256), al(H, 256 if swz else 32)
    dt = pitch * dh * 3 // 2
    ctx = nr * al(W // 16 * al(H // 16, 2) * 192, 256)
    out = [struct.pack("<8I", 0x424A4356, W, H, pitch, dh, dt, len(frames), 0x107)]
    refs, pmsb, plsb, off, pfn, info = [], 0, 0, 0, 0, []
    for f in frames:
        s, p = f["S"], f["P"]
        if f["idr"]:
            refs, pmsb, plsb, off, pfn = [], 0, 0, 0, 0
        if s["poct"] == 0:
            m = 1 << (s["l2poc"] + 4)
            msb = pmsb
            if f["lsb"] < plsb and plsb - f["lsb"] >= m // 2:
                msb += m
            elif f["lsb"] > plsb and f["lsb"] - plsb > m // 2:
                msb -= m
            poc = msb + f["lsb"]
            if f["ref"]:
                pmsb, plsb = msb, f["lsb"]
        else:
            if pfn > f["fn"]:
                off += 1 << (s["l2fn"] + 4)
            poc = 2 * (off + f["fn"]) - (0 if f["ref"] else 1)
            if s["poct"] == 1:
                top, bottom = poc_type_1(s, off, f)
                poc = f["shift"] + (bottom if f["field"] == 2 else top)
                f["delta"] += s["bottom"]
        pfn = f["fn"]
        pocs = [poc, poc + f["delta"]]
        if f["second"]:                 # shares the picture with the first field
            pocs = [first_poc, poc] if f["field"] == 2 else [poc, first_poc]
        else:
            slot = min(set(range(nr)) - {r["slot"] for r in refs})
            first_poc = poc
        bs = f["bs"].ljust(al(len(f["bs"]), 128), b"\0")
        dec = struct.pack("<18I", 7, 0, W, H, len(bs), dpb, dt, 0, 0, ctx, 0x20000, 0, 0, 0, 0, 0, 0,
                          0x1 | 0x2 | 0x4 | 0x8 | 0x10 | 0x200 | 0x800)
        dec += struct.pack("<7I", al(W, 32), al(H, 64), 0, 0, mode, 0, 0)               # DPB
        dec += struct.pack("<11I", pitch, pitch // 2, 0, swz, mode, 0, 0, 0, 0, 0, 0)     # target
        dec += struct.pack("<6I", pitch * dh, 0, 0, 0, 0, al(W // 2, 32))
        dec = dec.ljust(192, b"\0")
        spsf = s["d8"] | s.get("zero", 0) << 3 | s["mbaff"] << 1 | s["fmo"] << 2 | s["gaps"] << 5 | 0x80
        ppsf = (p["t8"] | p["rpc"] << 1 | p["cip"] << 2 | p["dbc"] << 3 | p["wb"] << 4 | p["wp"] << 6 |
                p["bfpoc"] << 7 | p["cabac"] << 8)
        avc = struct.pack("<4I8B4b4B2H", {66: 0, 77: 1, 100: 2}[s["profile"]], s["level"], spsf, ppsf,
                          s["cf"], s["bdl"], s["bdc"], s["l2fn"], s["poct"], s["l2poc"], s["refs"], 0,
                          p["qp"], p["qs"], p["cqp"], p["cqp2"], 0, 0, p["l0"], p["l1"], 0, 0) + b"\x10" * 224
        fnl, pl, idl = [0] * 16, [0] * 32, [0xFF] * 16
        for k, r in enumerate(refs):
            fnl[k], pl[2 * k], pl[2 * k + 1] = r["fn"] if r["lt"] is None else r["lt"], *r["poc"]
            idl[k] = r["slot"] | (r["lt"] is not None) << 7
        avc += struct.pack("<I16I2i32i2I16B", f["fn"], *fnl, *pocs, *pl, slot, len(refs), *idl)
        # reserved[122], then the MVC block (8 + one 132-byte element)
        avc += b"\0" * (488 + 140) + struct.pack("<2I", 0, sum(r["used"] << 2 * k for k, r in enumerate(refs)))
        head = struct.pack("<6I", 40, 56 + 192 + len(avc), 2, 1, 0x1234, len(info) + 1)
        head += struct.pack("<4I", 2, 56, 192, 0) + struct.pack("<4I", 6, 248, len(avc), 0)
        msg = head + dec + avc
        for i, m in enumerate(f["P"]["lists"] or FLAT):              # matrices in raster order
            raster = [0] * len(m)
            for k, v in enumerate(m):
                raster[(Z4 if i < 6 else Z8)[k]] = v
            msg = (msg if i else msg.ljust(0x1000, b"\0")) + bytes(raster)
        out.append(struct.pack("<2I", len(msg), len(bs) | (f["field"] > 0) << 30 | f["second"] << 31) + msg + bs)
        info.append(f"{'PBI'[f['st']]}{'*' if f['idr'] else ''} fn{f['fn']} poc{pocs} slot{slot} refs{len(refs)} "
                    f"slices{f['n']} {len(f['bs'])}B")
        if f["ref"] and f["second"] and refs and refs[0]["slot"] == slot:
            refs[0].update(poc=pocs, used=3)
        elif f["ref"]:
            refs = mark(refs, f, max(s["refs"], 1), 1 << (s["l2fn"] + 4))
            refs.insert(0, dict(fn=f["fn"], poc=pocs, slot=slot, used=f["field"] or 3, lt=f["lt"]))
    open(sys.argv[2], "wb").write(b"".join(out))
    print(f"{sys.argv[2]}: {W}x{H} pitch {pitch} height {dh} frames {len(frames)}:", "; ".join(info[:4]))


if __name__ == "__main__":
    main()
