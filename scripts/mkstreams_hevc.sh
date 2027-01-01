#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Make the small HEVC test streams and their job files in work/streams.
cd "$(dirname "$0")/.." && mkdir -p work/streams && cd work/streams || exit 1
# mk <name> <size> <pictures> <x265 parameters> [option of FFmpeg...]
mk() {
  local name=h_$1 size=$2 count=$3 params=$4
  shift 4
  params="log-level=none:pools=1:frame-threads=1:repeat-headers=1:scenecut=0:hash=1:$params"
  ffmpeg -v error -y -f lavfi -i "testsrc2=size=$size:rate=30,noise=alls=12:allf=t" \
    -frames:v "$count" -pix_fmt "${F:-yuv420p}" -c:v libx265 -x265-params "$params" "$@" \
    -f hevc "$name.h265" &&
    python3 ../../scripts/mkjob_hevc.py "$name.h265" "$name.job"
}
I="keyint=1:wpp=0"; P="bframes=0:weightp=0:wpp=0"
mk i640 640x480 1 $I:qp=28 &
mk i640_q20 640x480 1 $I:qp=20 &
mk i720 1280x720 1 $I:qp=28 &
mk i1080 1920x1080 1 $I:qp=28 &
mk i320 320x240 1 $I:qp=28 &
mk i640_plain 640x480 1 $I:qp=28:sao=0:deblock=0:strong-intra-smoothing=0:signhide=0 &
wait
mk i640_ctu32 640x480 1 $I:qp=28:ctu=32 &
mk i640_ctu16 640x480 1 $I:qp=28:ctu=16 &
mk p640 640x480 4 $P:qp=30:ref=1 &
mk p640r3 640x480 6 $P:qp=30:ref=3 &
mk b640 640x480 8 bframes=3:weightp=0:wpp=0:b-adapt=0:qp=30:ref=3 &
mk p640_wp 640x480 4 bframes=0:weightp=1:wpp=0:qp=30:ref=2 &
wait
mk p640_def 640x480 10 crf=28 &
mk p1080 1920x1080 4 $P:crf=28 &
B="bframes=3:b-adapt=0:weightp=0:wpp=0:qp=30:ref=3"
FADE="-vf fade=t=in:st=0:d=0.5"
mk notmvp 640x480 6 "$B:temporal-mvp=0" &
mk mm1 640x480 6 "$B:max-merge=1" &
mk mm2 640x480 6 "$B:max-merge=2" &
mk mm4 640x480 6 "$B:max-merge=4" &
mk mm5 640x480 6 "$B:max-merge=5" &
wait
mk cqp1 640x480 4 "$P:qp=30:cbqpoffs=2:crqpoffs=5" &
mk cqp2 640x480 4 "$P:qp=30:cbqpoffs=-3:crqpoffs=0" &
mk nodb 640x480 6 "$B:no-deblock=1" &
mk db 640x480 6 "$B:deblock=-2,3" &
wait
mk wpb 640x480 8 "bframes=3:b-adapt=0:weightp=1:weightb=1:wpp=0:qp=26:ref=3" $FADE &
mk b32 640x480 6 "$B:ctu=32" &
mk b16 640x480 6 "$B:ctu=16" &
mk amp 640x480 6 "$B:amp=1:rect=1" &
wait
mk wpp32 640x480 6 "bframes=3:b-adapt=0:qp=30:ctu=32" &
mk ref5 640x480 12 "bframes=4:b-adapt=0:weightp=0:wpp=0:qp=30:ref=5" &
mk def1080 1920x1080 8 crf=28 &
SLOTS=3 mk slots 640x480 12 "bframes=4:b-adapt=0:qp=30:ref=5" &
wait
S="bframes=2:qp=30";
mk c848 848x480 5 $S:ctu=32 &
mk c400 400x240 5 $S &
mk c432 432x240 5 $S:ctu=16 &
mk c720 1280x720 5 $S:ctu=32 &
wait
mk s_i4 1920x1080 1 keyint=1:qp=30:slices=4 &
mk s_p4 1280x720 5 bframes=0:qp=30:slices=4 &
mk s_b4 1920x1080 6 $S:slices=4 &
mk s_c32 1280x720 4 $S:ctu=32:slices=5 &
wait
export F=yuv420p10le
mk t640 640x480 8 $S:wpp=0 &
mk t848 848x480 4 $S:ctu=32 &
mk t720 1280x720 4 $S:slices=3 &
mk t1080 1920x1080 2 bframes=0:ref=1:qp=32 &
mk tfade 640x480 6 bframes=2:weightb=1:qp=26 $FADE &
wait
unset F
# t <name> <arguments of mkpcm_hevc.py>
t() {
  python3 ../../scripts/mkpcm_hevc.py "h_$1.h265" "${@:2}" &&
    python3 ../../scripts/mkjob_hevc.py "h_$1.h265" "h_$1.job"
}
t pcm 640 480 6 1 1 2 &
t tile21 640 480 6 2 1 2 &
t tile32 640 480 6 3 2 2 &
t tile43 1280 720 5 4 3 1 &
t tileslices 640 480 6 2 2 2 slices &
t tilenolf 640 480 6 3 2 2 nolf &
t tileuni 640 480 6 3 2 2 uniform,pcmnolf &
t tile55 1920 1080 6 5 5 1 uniform &
wait
mk sldef 640x480 5 $S:scaling-list=default &
F=yuv420p10le mk sl10 640x480 5 $S:scaling-list=default &
wait
