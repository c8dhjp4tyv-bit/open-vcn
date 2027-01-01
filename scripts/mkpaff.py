#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mkpaff.py <in.h264> <out.h264> [frames.h264 [every]]: turn a progressive CAVLC stream into one of field pictures.

Only the headers change: two pictures become the two fields of a frame of twice the
height.  The result looks odd but is valid, and no free encoder makes such streams.
Fields that are used for reference are paired with each other, and so are the rest.
With a second stream of the full height, its P and B pictures come in between as
frames, one after every four fields.  It may be an interlaced one."""
import sys

from bitstream import BitReader, BitWriter, escape, nal_units, unescape
from mkjob import sps


def paired(nals):
    """Move reference pictures forward until they and the others come in pairs."""
    head, refs, others, order = [], [], [], []
    for n in nals:
        if n[0] & 31 in (1, 5):
            group = refs if n[0] >> 5 & 3 else others
            if BitReader(unescape(n[1:])).ue() == 0:
                group.append([])
            group[-1].append(n)
        elif n[0] & 31 in (7, 8):
            head.append(n)
    while len(refs) > 1:
        order += refs[:2]
        del refs[:2]
        order += others[:2 * (len(others) // 2)][:2 if refs else None]
        del others[:2 if refs else None]
    return head + [n for p in order for n in p]


def mixed(fields, frames, every):
    """-> (NAL unit, is it a field) with frames in between"""
    pictures = []
    for n in frames:
        if n[0] & 31 == 1:
            if BitReader(unescape(n[1:])).ue() == 0:
                pictures.append([])
            if pictures:
                pictures[-1].append(n)
    k = 0
    for n in fields:
        if n[0] & 31 in (1, 5) and BitReader(unescape(n[1:])).ue() == 0:
            if k and k % every == 0 and pictures:
                yield from ((x, False) for x in pictures.pop(0))
            k += 1
        yield n, True


def main():
    out, k, S, mbaff, other = [], -1, {"cur": 0, "was": 0}, 0, []
    if len(sys.argv) > 3:
        other = list(nal_units(open(sys.argv[3], "rb").read()))
        their = sps(next(n for n in other if n[0] & 31 == 7)[1:])
        mbaff = 1 - their["fmo"]
    nals = paired(nal_units(open(sys.argv[1], "rb").read()))
    for n, field in mixed(nals, other, int(sys.argv[4]) if len(sys.argv) > 4 else 4):
        t, b, o = n[0] & 31, BitReader(unescape(n[1:])), BitWriter()
        if t == 7:
            S["profile"] = b.u(8)
            o.u(8, S["profile"])
            o.u(8, b.u(8) & 0x3f)
            o.u(8, max(b.u(8), 30))
            o.ue(b.ue())
            if S["profile"] == 100:
                for _ in range(3):
                    o.ue(b.ue())
                o.u(2, b.u(2))
            S["fn"] = b.ue()
            o.ue(S["fn"])
            S["poct"] = b.ue()
            o.ue(S["poct"])
            if S["poct"] == 0:
                S["poc"] = b.ue()
                o.ue(S["poc"])
            # references, gaps, width, height
            o.ue(b.ue())
            o.u(1, b.u(1))
            o.ue(b.ue())
            o.ue(b.ue())
            b.u(1)
            b.u(1)
            # fields, MBAFF, direct 8x8
            o.u(1, 0)
            o.u(1, mbaff)
            o.u(1, 1)
            o.bits += b.rest()
            out.append(b"\0\0\0\1" + n[:1] + escape(o.bytes()))
        elif t in (1, 5):
            first = b.ue()
            k += first == 0 and field
            o.ue(first)
            o.ue(b.ue())
            o.ue(b.ue())
            b.u((S["fn"] if field else their["l2fn"]) + 4)
            if not field and mbaff:
                b.u(1)
            ref = n[0] >> 5 & 3
            if first == 0 and not (k & 1 and field):
                S["cur"] = 0 if t == 5 else (S["cur"] + S["was"]) % (1 << S["fn"] + 4)
            S["was"] = 1 if ref else 0
            o.u(S["fn"] + 4, S["cur"])
            o.u(1, int(field))
            if field:
                o.u(1, k & 1)
            if t == 5:
                o.ue(b.ue())
            if not field and S["poct"] == 0:
                o.u(S["poc"] + 4, b.u(their["l2poc"] + 4) % (1 << S["poc"] + 4))
                if mbaff:               # x264 sends the bottom field's count, our PPS does not
                    b.se()
            o.bits += b.rest()
            out.append(b"\0\0\0\1" + n[:1] + escape(o.bytes()))
        elif t == 8:
            out.append(b"\0\0\0\1" + n)
    open(sys.argv[2], "wb").write(b"".join(out))


if __name__ == "__main__":
    main()
