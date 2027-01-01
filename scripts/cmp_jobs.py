#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compare decoded pictures with the checksums in the stream, or else with FFmpeg.

usage: cmp_jobs.py <in.h264|in.h265|in.ivf> <file.job> <out.nv12>
Exits with 1 when a picture is wrong, missing or too many.

FFmpeg 9.0.2 gets some chroma samples wrong with 16x16 coding tree blocks.
"""
import hashlib
import struct
import subprocess
import sys

import numpy as np

from bitstream import nal_units, unescape


class Job:
    def __init__(self, path):
        with open(path, "rb") as f:
            data = f.read()
        (self.width, self.height, self.pitch, self.lines, self.size,
         self.pictures, codec) = struct.unpack("<7I", data[4:32])
        self.deep = self.size == self.pitch * self.lines * 3
        self.pixel = np.uint16 if self.deep else np.uint8
        if codec & 0xff == 7:               # a job for each field, one picture for two
            at = 32
            for _ in range(self.pictures):
                message, stream = struct.unpack("<2I", data[at:at + 8])
                self.pictures -= stream >> 30 == 1
                at += 8 + message + (stream & 0x3fffffff)

    def read_output(self, path):
        data = np.fromfile(path, np.uint8)
        data = data[:len(data) // self.size * self.size].view(self.pixel)
        return data.reshape(-1, self.lines * 3 // 2, self.pitch)

    def planes(self, picture, width, height):
        """-> luma, interleaved chroma"""
        return (picture[:height, :width],
                picture[self.lines:self.lines + height // 2, :width])


def checksums(path):
    """-> MD5 of the three planes of every picture, from the SEI messages of HEVC"""
    found = []
    with open(path, "rb") as f:
        for nal in nal_units(f.read()):
            nal = unescape(nal)
            if nal[0] >> 1 & 63 == 40 and nal[2:5] == b"\x84\x31\0":
                found.append([nal[5 + 16 * k:21 + 16 * k] for k in range(3)])
    return found


def decode(path, job):
    """-> the pictures as FFmpeg decodes them, in the order in which they are shown"""
    size = subprocess.check_output(
        ["ffprobe", "-v", "error", "-show_entries", "stream=width,height", "-of", "csv=p=0", path],
        text=True).split()[0].split(",")
    width, height = int(size[0]), int(size[1])
    data = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", path, "-pix_fmt", "p010le" if job.deep else "nv12",
         "-fps_mode", "passthrough", "-f", "rawvideo", "-"], stdout=subprocess.PIPE).stdout
    return np.frombuffer(data, job.pixel).reshape(-1, height * 3 // 2, width)


def compare_checksums(job, output, sums):
    wrong = []
    for k, expected in enumerate(sums):
        if k < len(output):
            y, uv = job.planes(output[k] >> (6 if job.deep else 0), job.width, job.height)
            planes = y, uv[:, ::2], uv[:, 1::2]
            if [hashlib.md5(np.ascontiguousarray(p).tobytes()).digest() for p in planes] == expected:
                continue
        wrong.append(k)
    return len(sums), wrong


def compare_shown(job, output, reference, shown):
    """VP9: some pictures are never shown, others twice."""
    height, width = reference.shape[1] * 2 // 3, reference.shape[2]
    shown = shown[:len(reference)]
    wrong = []
    for i, k in enumerate(shown):
        if k < len(output):
            y, uv = job.planes(output[k], width, height)
            if (y == reference[i, :height]).all() and (uv == reference[i, height:]).all():
                continue
        wrong.append(i)
    return len(shown), wrong


def compare_any_order(job, output, reference):
    """Our pictures are in the order of decoding, so look for each one near its place."""
    height, width = reference.shape[1] * 2 // 3, reference.shape[2]
    wrong = []
    for k, picture in enumerate(output):
        y, uv = job.planes(picture, width, height)
        best = (0, 0)
        near = range(max(0, k - 16), min(len(reference), k + 17))
        for j in sorted(near, key=lambda j: j != k):
            match = ((y == reference[j, :height]).mean(), (uv == reference[j, height:]).mean())
            best = max(best, match)
            if match == (1, 1):
                break
        if best != (1, 1):
            wrong.append(f"{k}:{best[0]:.3f}/{best[1]:.3f}")
    return job.pictures, wrong + ["missing"] * (job.pictures - len(output))


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    stream, job_path, output_path = sys.argv[1:]
    job = Job(job_path)
    output = job.read_output(output_path)
    sums = checksums(stream) if stream.endswith(".h265") else []
    if sums and len(sums) == job.pictures:
        total, wrong = compare_checksums(job, output, sums)
    elif stream.endswith(".ivf"):
        with open(job_path + ".show") as f:
            shown = [int(k) for k in f.read().split()]
        total, wrong = compare_shown(job, output, decode(stream, job), shown)
    else:
        total, wrong = compare_any_order(job, output, decode(stream, job))
    print(f"{job.width}x{job.height}: {total - len(wrong)}/{total} frames bit-exact",
          *wrong[:20])
    if len(output) > job.pictures:
        print(f"{len(output)} pictures instead of {job.pictures}")
    if wrong or len(output) > job.pictures:
        sys.exit(1)


if __name__ == "__main__":
    main()
