#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Make the small VP9 test streams and their job files in work/streams.
cd "$(dirname "$0")/.." && mkdir -p work/streams && cd work/streams || exit 1
L=$(mktemp -d); trap 'rm -rf "$L"' EXIT
# mk <name> <size> <pictures> [option of FFmpeg...].  TWO: in two passes.
mk() {
  local name=v9_$1 in out
  in="-f lavfi -i testsrc2=size=$2:rate=30,noise=alls=8:allf=t -frames:v $3"
  out="-pix_fmt ${F:-yuv420p} -c:v libvpx-vp9 -b:v 0 -deadline good -cpu-used 5 -threads 1"
  out+=" -frame-parallel 0"
  shift 3
  if [ -n "$TWO" ]; then
    ffmpeg -v error -y $in $out "$@" -pass 1 -passlogfile "$L/$name" -f null -
    set -- "$@" -pass 2 -passlogfile "$L/$name"
  fi
  ffmpeg -v error -y $in $out "$@" -f ivf "$name.ivf" &&
    python3 ../../scripts/mkjob_vp9.py "$name.ivf" "$name.job"
}
O="-crf 35 -lag-in-frames 0"; A="-crf 36 -lag-in-frames 16 -auto-alt-ref 1"
mk i 640x480 1 -crf 30 &
mk p 640x480 4 $O &
mk 848 848x480 4 $O &
mk 400 400x240 4 $O &
mk 176 176x144 4 $O &
mk 322 322x182 4 $O &
wait
mk ll 320x240 3 -lossless 1 &
mk er 640x480 5 $O -error-resilient 1 &
mk fp 640x480 6 $O -frame-parallel 1 &
mk aq 640x480 6 $O -aq-mode 1 &
mk aq3 640x480 6 $O -aq-mode 3 &
mk 1366 1366x768 3 $O &
mk 1080 1920x1080 3 $O -tile-columns 2 -tile-rows 1 &
wait
TWO=1
mk arf 640x480 30 $A &
mk arf7 1280x720 12 $A -tile-columns 1 &
mk arfaq 640x480 24 $A -aq-mode 2 &
mk keys 640x480 24 $A -g 10 &
F=yuv420p10le
mk 10 848x480 4 $O -profile:v 2 &
mk 10arf 640x480 24 $A -profile:v 2 &
mk 10tile 1280x720 4 $O -profile:v 2 -tile-columns 2 &
wait
