#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build decode jobs (driver-format messages) from a VP9 IVF file.

Profile 0 and 2 (8 and 10 bit), one frame size per file.
usage: mkjob_vp9.py <in.ivf> <out.job> [max frames]      SWIZZLE=25: tiled target
Also writes <out.job>.show: the job that decoded each frame of the output.
"""
import base64
import os
import struct
import sys
import zlib

# Start values of the probability tables, as the driver puts them into memory.
DEFAULTS = zlib.decompress(base64.b85decode(
    'c-rNZ=~t8a7012LLl$FpHi0}z*hvUWScI@h*!O)CC=g@^84y9)i31F91O$wNETS-qRuoVv15PzE4Cu%y%;*%TfVhv)QCe%Ap1x=w'
    '&YXrfJ^cszd-*;0+|Rl9`@O$iyZ-n41{;qOH;{$CDutJO#W1yx712cYC`3d-pw2g|eSj6-'
    'rX}=}0;^G{WZ+nNx2y`w9xxL6h@Pb&3<ef2L-'
    'EqHc#aj(MRYDiOap;|^+?_xlRS2^9>B~hsN8Ur%DbEUyrOtcC$(F}!W2IkS51)<dl9drVCoGleL=^Mdgb@fh*ogQ2EGf>be;QFw5'
    'w*+4s?J=A(;3A+n})FC)>jLJ(1n0V>al!1IysF`$nl`(N%njV^m1h2|}5|KZ;js-'
    'M$vOH>z0CjjLHTOX7T`W^6Yijs+$sZs2u%;|i8GPVuQngyA^-'
    '(BRJwb!&{2n`(abU=a=KCKc^l9u@1X1H)=gWndHtY~$w8zf}3W@NoJaSJXf?kRcjYuTuYUGJn%DPpM)>ocnW9`?^l?-'
    'QBULQO8u!mqZT!?A5kL$s9%eYCsSQ8m6g(@2#5GDOooV|2hywgO*iw+Xvs{FIkDBsA~lXqCnHGH{@?kes8>;zT$}*=_c7^ZP!YJ+'
    'jfFFBF|C9GR`||n{i4zR!;Uz2Z0-?W4x{jR`oDZ)`s{Of^7tFEVKviQ)(uVL<M-}gTNc;d$EyaYTE-ey$8JW!PE`t+7jhkovuY<-'
    'XI!s6s)~L6Z<av<Dr}-'
    'c6_Ufr9bpUdioFa;!#3;Gvb;I#uELTD|?z|AWi`;S@@Vh)#Q$?lAC8Bwhf%pfad^I4gTahsbvOYPX0&Hk|<wjoSZ{tUEoy!LT@}{'
    'j|~?OTV27dvsJ8s;}3I69*T2ss7JM`*+c<D$9HI1)cido;~Fuj4zZ1cy+Y~48=hi`oH>jJ)PQ9;u(|Hjn>xL#gzW3!Spp{Bz~H*i'
    'z2o+*lX6E9p9&EA<N0|O^Uv0-O=0TTPBw<$7hHUWHQc9W_7j845&NjX@%P;BRW#=+1jqru0v5-'
    'AVoR@Y4apsX!0PQjENuUscbdN{eq~^WCzJ0wyQO#Gx!U1d5Of?Y!$4a=(mPAwCIgeJV%Y>%O9CtOJP%R!#elvYP}$~{9lD1Uq{uS'
    'FISx!*fTgG1IzTJvLIR7yCLDOSxI66r31azG2&n|y7~t*06~^of^voP2w1Y!3aP47_hPuO+y7M$@x3fdRrTMJ0v%K;#dU_|pF9(e'
    '53`ZVOYwjQiTEQh9j9l<5;EexB{^Bmgw1A^*yAM@E<IbX5y%M5MfPDgR#CT`g^b*pj+;&is3VcVP?R|tT%dC2|%wtuokdk}(MU$2'
    'pUoyhvh&Tw?9N!BMg|$k`!853L9*BH^jY%dSahs;q65C;a2AH@5Q_pI4ncg-'
    'H2U<XK5RCQ%Ls$37D?;}?Bz0^j3Rjq%x7aW3Rx9RqO)6H}z)v?Xthu$!86Uo`8`sG8N{JqO&2Rsnl=da+TM8Dz+ex_nT0=39r1XJ'
    'T5t#V^9W$GHK|VDHN!{RH0Hz*5*JUoeL_6l;;Cb*Y20;M+kFiXeNCsiJxjXk2C>I3Dbv=rxc1Z}|0VqtH>MrBFPG&?Y!8sZX_W@1'
    'AtYwh(Suf&S03tuovw%G;?(o;UE3QC55m<)+7vCY9vi1}?GX;@yunzsT#z?S<8Qr7k<?rP1;@W8c;%D{WNDg1tjx3>wU8C<jH9B#'
    'h5Z?|incEv<bN#-1s@*(`#593p3K+TKJ9PNdGg{kyh-uz-'
    '$IumMT8z!dQ2W)kgOU_5aKzIxruo3txSV3L^Uqu53?*k>6DIbtgKO0An6b3?pPChY{(DYF7d!9>B60_+y2IHY_I^Hv;(ocN0M7=W'
    'T|D`erI-U*3)n}3t_Yukw)_}rxCJ2<U=s<L7-'
    'xM;`xL=i(_!_iSXGmsHtv2H8QsV_x8fn6bck=v|Mstz=br4&x{A10f(T!DLe|1Z)645<UO$B5tunwoBWmUEywNwvky{Y@1vmtQOQ'
    '`vWE%L2pIC2T1O2O6>m_&CzyS0BxV0*CEi+yo<+QKa4TA2FC);+1A<!Zgj)Gwv7Xsm=3G_p{|*_UZe?dm=eZ%};9lc+QI;T%m<mO'
    '>EKjGVCcN{J*0d-'
    '6MV#hqaUryBv0`up2r2>dSPWxCctG=bl<q)^BFgGth&+A`y+l61}7F=eK@XQe(fIH09v=(q1aZT1`e%K$yyI$PF!%B@dPceFIC@V'
    'bBOZv>GMsW$eerlU^IUb=2}p*k!&b<Ke5#}qm7sT2|sxn@9WizZ!iBPDr|rIxI4o({%U%B8zAZa;fJeoQ8?sVZN6jy4z*>}VRDjP'
    'x`QzEmb(Z&hAajwoklJ}xyhDb9~5*Ecq{<Z`L3Kq{3<&&%aY@{#i++XV{?|FvM(|I7O~lG1|<'
))


class Bits:
    def __init__(s, b):
        s.b, s.p = b + b"\0" * 8, 0

    def u(s, n=1):
        v = 0
        for _ in range(n):
            v = v << 1 | (s.b[s.p >> 3] >> (7 - (s.p & 7)) & 1)
            s.p += 1
        return v

    def su(s, n):
        v = s.u(n)
        return -v if s.u() else v


def al(v, a):
    return (v + a - 1) // a * a


def frames_of(data):
    """IVF packets, with superframes split up"""
    p = struct.unpack_from("<H", data, 6)[0]
    while p < len(data):
        n = struct.unpack_from("<I", data, p)[0]
        f, p = data[p + 12:p + 12 + n], p + 12 + n
        m = f[-1]
        if m & 0xE0 == 0xC0:
            k, w = (m & 7) + 1, (m >> 3 & 3) + 1
            if f[-2 - k * w] == m:
                at = 0
                for i in range(k):
                    size = int.from_bytes(f[-1 - k * w + i * w:][:w], "little")
                    if size:
                        yield f[at:at + size]
                    at += size
                continue
        yield f


class State:
    def __init__(s):
        s.size = [None] * 8
        s.last = None
        s.depth = 8


def default_filter(s):
    s.ref_delta, s.mode_delta = [1, 0, -1, -1], [0, 0]
    s.seg = dict(on=0, map=0, temporal=0, data=0, abs=0, tree=[255] * 7, pred=[255] * 3, feat=[[None] * 4 for _ in range(8)])


def header(s, f):
    b, h = Bits(f), {}
    assert b.u(2) == 2
    profile = b.u() | b.u() << 1
    if profile == 3:
        b.u()
    if b.u():
        return dict(existing=b.u(3))
    h["key"], h["show"], h["er"] = not b.u(), b.u(), b.u()
    h["intra"], h["reset"], h["refs"], h["bias"], h["hp"], h["interp"] = 0, 0, [0] * 3, [0] * 3, 0, 0

    def color():
        s.depth = (12 if b.u() else 10) if profile >= 2 else 8
        if b.u(3) != 7:
            b.u()

    def render():
        if b.u():
            b.u(32)

    if h["key"]:
        assert b.u(24) == 0x498342
        color()
        h["refresh"], h["size"] = 255, (b.u(16) + 1, b.u(16) + 1)
        render()
    else:
        h["intra"] = 0 if h["show"] else b.u()
        h["reset"] = 0 if h["er"] else b.u(2)
        if h["intra"]:
            assert b.u(24) == 0x498342
            if profile > 0:
                color()
            else:
                s.depth = 8
            h["refresh"], h["size"] = b.u(8), (b.u(16) + 1, b.u(16) + 1)
            render()
        else:
            h["refresh"] = b.u(8)
            for i in range(3):
                h["refs"][i], h["bias"][i] = b.u(3), b.u()
            for i in range(3):
                if b.u():
                    h["size"] = s.size[h["refs"][i]]
                    break
            else:
                h["size"] = (b.u(16) + 1, b.u(16) + 1)
            render()
            h["hp"] = b.u()
            h["interp"] = 4 if b.u() else [1, 0, 2, 3][b.u(2)]
    h["refresh_ctx"], h["parallel"] = (0, 1) if h["er"] else (b.u(), b.u())
    h["ctx"] = b.u(2)
    if h["key"] or h["intra"] or h["er"]:
        default_filter(s)
    h["level"], h["sharp"] = b.u(6), b.u(3)
    h["delta_on"], h["delta_up"] = b.u(), 0
    if h["delta_on"]:
        h["delta_up"] = b.u()
        if h["delta_up"]:
            for t in (s.ref_delta, s.mode_delta):
                for i in range(len(t)):
                    if b.u():
                        t[i] = b.su(6)
    h["q"] = b.u(8)
    h["dq"] = [b.su(4) if b.u() else 0 for _ in range(3)]       # y dc, uv dc, uv ac
    g = s.seg
    g["on"], g["map"], g["temporal"], g["data"] = b.u(), 0, 0, 0
    if g["on"]:
        g["map"] = b.u()
        if g["map"]:
            g["tree"] = [b.u(8) if b.u() else 255 for _ in range(7)]
            g["temporal"] = b.u()
            g["pred"] = [b.u(8) if g["temporal"] and b.u() else 255 for _ in range(3)]
        g["data"] = b.u()
        if g["data"]:
            g["abs"] = b.u()
            for i in range(8):
                for k, (n, sign) in enumerate(((8, 1), (6, 1), (2, 0), (0, 0))):
                    g["feat"][i][k] = (b.su(n) if sign else b.u(n)) if b.u() else None
    cols64 = (h["size"][0] + 63) // 64
    lo = 0
    while 64 << lo < cols64:
        lo += 1
    hi = 1
    while cols64 >> hi >= 4:
        hi += 1
    hi -= 1
    h["cols"] = lo
    while h["cols"] < hi and b.u():
        h["cols"] += 1
    h["rows"] = b.u()
    if h["rows"]:
        h["rows"] += b.u()
    h["first"] = b.u(16)
    h["bytes"] = (b.p + 7) // 8
    return h


def main():
    data, s = open(sys.argv[1], "rb").read(), State()
    limit = int(sys.argv[3]) if len(sys.argv) > 3 else 100000
    swz = int(os.environ.get("SWIZZLE", "0"))
    ref, slots, jobs, show, by_slot, info = [None] * 8, [None] * 9, [], [], {}, []
    default_filter(s)
    W = H = None
    for f in frames_of(data):
        h = header(s, f)
        if "existing" in h:
            show.append(ref[h["existing"]][1])
            continue
        if len(jobs) == limit:
            break
        if W is None:
            W, H = h["size"]
            deep = s.depth > 8
            pitch, dh = al(W, 256), al(H, 256 if swz else 32)
            dt = pitch * dh * 3 // (1 if deep else 2)
            align = 64
            store_h = al(H, 32)
            luma = al(W, align) * store_h * (2 if deep else 1)
            dpb = luma * 3 // 2 * 9
        if h["size"] != (W, H):
            sys.exit("a change of the frame size is not supported")
        used = {r[0] for r in ref if r}
        cur = min(set(range(9)) - used)
        prev = s.last
        flags = (h["key"] ^ 1) << 1 | h["er"] << 2 | h["intra"] << 3 | h["hp"] << 4 | h["refresh_ctx"] << 5 | h["parallel"] << 6
        g = s.seg
        flags |= g["on"] << 7 | g["map"] << 8 | g["temporal"] << 9 | g["data"] << 10 | h["delta_on"] << 11
        flags |= h["delta_up"] << 12 | bool(not h["er"] and (not prev or prev["show"])) << 13
        clamp = lambda v: max(0, min(63, v))
        scale, lf = 1 << (h["level"] >> 5), b""
        for i in range(8):
            base = h["level"]
            if g["on"] and g["feat"][i][1] is not None:
                base = clamp(g["feat"][i][1] + (0 if g["abs"] else base))
            for r in range(4):
                for m in range(2):
                    v = base
                    if h["delta_on"]:
                        v = clamp(base + (s.ref_delta[r] + (s.mode_delta[m] if r else 0)) * scale)
                    lf += bytes([v if r or not m else 0])
        idx = [r[0] if r else 0x7F for r in ref]
        if h["key"]:
            idx = [0x7F] * 8
        m = struct.pack("<I6B", flags, h["ctx"], h["reset"], cur, h["interp"], h["level"], h["sharp"]) + lf
        m += struct.pack("<B3b5B", h["q"], h["dq"][0], h["dq"][2], h["dq"][1], h["cols"], h["rows"], 0, 0, 1)
        m += bytes(idx) + bytes(idx[i] for i in h["refs"]) + bytes(h["bias"]) + b"\0" + bytes([s.depth - 8] * 2)
        m += bytes([deep, deep, 0, 0])
        m = m.ljust(al(len(m), 4), b"\0") + struct.pack("<3I", 0, h["first"], h["bytes"]) + b"\0" * 4
        bs = f.ljust(al(len(f), 128), b"\0")
        ctx = 2304 * 5 + (32 * 2 + 9 * 64 * 2) * 128 * 68 + 32 * 8192 + (65536 if deep else 0)
        dec = struct.pack("<18I", 0x11, 9, W, H, len(bs), dpb, dt, 0, 0, ctx, 0x20000, 0, 0, 0, 0, 0, 0, 0)
        dec += struct.pack("<7I", al(W, align), al(H, 64), 0, 0, 0 if swz else 1, 0, 0)
        dec += struct.pack("<11I", pitch, pitch // 2, 0, swz, 0 if swz else 1, 0, 0, 0, 0, 0, 0)
        dec += struct.pack("<6I", pitch * dh * (2 if deep else 1), 0, 0, 0, 0, al(W // 2, align))
        dec = dec.ljust(192, b"\0")
        store = struct.pack("<8I", 0, al(W, align), store_h, luma, al(W, align) // 2, store_h // 2, luma // 2, 9).ljust(46, b"\0") + b"\x40"
        store = store.ljust(116, b"\0")
        msg = struct.pack("<6I", 40, 380 + len(m), 3, 1, 0x1234, len(jobs) + 1)
        msg += struct.pack("<12I", 2, 72, 192, 0, 14, 380, len(m), 0, 16, 264, 116, 0) + dec + store + m
        seg = b"\0" * 2304
        feat = [[v or 0 for v in x] for x in g["feat"]] if g["on"] else [[0] * 4] * 8
        seg += b"".join(struct.pack("<I", (a & 0xFFFF) | (l & 0xFF) << 16 | r << 24 | k << 28) for a, l, r, k in feat)
        if g["on"]:
            seg += bytes(g["tree"] + g["pred"] + [g["abs"]])
            seg += bytes(sum((v is not None) << k for k, v in enumerate(x)) for x in g["feat"])
        seg = seg.ljust(2560, b"\0")
        jobs.append(struct.pack("<2I", len(msg), len(bs)) + msg + bs + seg)
        for i in range(8):
            if h["refresh"] >> i & 1:
                ref[i], s.size[i] = (cur, len(jobs) - 1), h["size"]
        if h["show"]:
            show.append(len(jobs) - 1)
        s.last = dict(show=h["show"], intra=h["intra"])
        info.append(f"{'K' if h['key'] else 'I' if h['intra'] else 'P'}{'' if h['show'] else '-'} slot{cur} q{h['q']} {len(f)}B")
    head = struct.pack("<8I", 0x424A4356, W, H, pitch, dh, dt, len(jobs), 0x11)
    open(sys.argv[2], "wb").write(head + DEFAULTS + b"".join(jobs))
    open(sys.argv[2] + ".show", "w").write(" ".join(map(str, show)) + "\n")
    print(f"{sys.argv[2]}: {W}x{H} {s.depth} bit, {len(jobs)} jobs, {len(show)} shown:", "; ".join(info[:5]))


main()
