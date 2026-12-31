#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""cmp_jobs.py <in.h264|in.h265> <file.job> <out.nv12>
Compare decoded pictures with the checksums in the stream, or else with ffmpeg.
ffmpeg 9.0.2 gets some chroma samples wrong with 16x16 coding tree blocks.
Pictures are in decode order, so for ffmpeg they are matched by content."""
import hashlib
import struct
import subprocess
import sys

import numpy as np

jobs = open(sys.argv[2], "rb").read()
W, H, P, DH, DT, N = struct.unpack("<6I", jobs[4:28])
if jobs[28] == 7:                       # H.264: a job for each field, one picture for two
    at, jobs_left = 32, N
    for _ in range(jobs_left):
        size, data = struct.unpack("<2I", jobs[at:at + 8])
        N -= data >> 30 == 1
        at += 8 + size + (data & 0x3fffffff)
deep = DT == P * DH * 3
pixel = np.uint16 if deep else np.uint8


def checksums(data):
    """-> MD5 of the three planes of every picture, from its SEI message"""
    found = []
    for n in data.split(b"\0\0\1")[1:]:
        n = n.replace(b"\0\0\3", b"\0\0")
        if n[0] >> 1 & 63 == 40 and n[2:5] == b"\x84\x31\0":
            found.append([n[5 + 16 * k:21 + 16 * k] for k in range(3)])
    return found


sums = checksums(open(sys.argv[1], "rb").read()) if sys.argv[1].endswith("5") else []
if len(sums) == N:
    d = np.fromfile(sys.argv[3], np.uint8)
    d = d[:len(d) // DT * DT].view(pixel).reshape(-1, DH * 3 // 2, P) >> (6 if deep else 0)
    ok = [[hashlib.md5(np.ascontiguousarray(p).tobytes()).digest() for p in
           (k[:H, :W], k[DH:DH + H // 2, :W:2], k[DH:DH + H // 2, 1:W:2])] == s for k, s in zip(d, sums)]
    print(f"{W}x{H}: {sum(ok)}/{N} frames bit-exact", "" if all(ok) else [k for k, v in enumerate(ok) if not v])
    sys.exit()
r = subprocess.run(["ffmpeg", "-v", "error", "-i", sys.argv[1], "-pix_fmt", "p010le" if deep else "nv12", "-fps_mode", "passthrough",
                    "-f", "rawvideo", "-"], stdout=subprocess.PIPE).stdout
info = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "stream=width,height", "-of", "csv=p=0", sys.argv[1]],
                      stdout=subprocess.PIPE, text=True).stdout.split()[0].split(",")
vw, vh = int(info[0]), int(info[1])
r = np.frombuffer(r, pixel).reshape(-1, vh * 3 // 2, vw)
d = np.fromfile(sys.argv[3], np.uint8)
d = d[:len(d) // DT * DT].view(pixel).reshape(-1, DH * 3 // 2, P)
if sys.argv[1].endswith("ivf"):         # some pictures are never shown, others twice
    show = [int(x) for x in open(sys.argv[2] + ".show").read().split()][:len(r)]
    ok = [(d[k, :vh, :vw] == p[:vh]).all() and (d[k, DH:DH + vh // 2, :vw] == p[vh:]).all() if k < len(d) else False
          for k, p in zip(show, r)]
    print(f"{W}x{H}: {sum(ok)}/{len(show)} frames bit-exact", "" if all(ok) else [k for k, v in enumerate(ok) if not v][:20])
    sys.exit()
bad, good = [], 0
for k in range(len(d)):
    y, c = d[k, :vh, :vw], d[k, DH:DH + vh // 2, :vw]
    best = (0, 0)
    for j in [k] + [j for j in range(max(0, k - 16), min(len(r), k + 17)) if j != k]:
        if j < len(r):
            m = ((y == r[j, :vh]).mean(), (c == r[j, vh:]).mean())
            best = max(best, m)
            if m == (1, 1):
                break
    if best == (1, 1):
        good += 1
    else:
        bad.append(f"{k}:{best[0]:.3f}/{best[1]:.3f}")
print(f"{W}x{H}: {good}/{N} frames bit-exact", " ".join(bad)[:300])
