#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Make the small H.264 test streams and their job files in work/streams.
cd "$(dirname "$0")/.." && mkdir -p work/streams && cd work/streams || exit 1
mk() { n=$1; sz=$2; fr=$3; x=$4; shift 4
  ffmpeg -v error -y -f lavfi -i "testsrc2=size=$sz:rate=30,noise=alls=12:allf=t" -frames:v $fr -pix_fmt yuv420p \
    -c:v libx264 -threads 1 "$@" -x264-params "scenecut=0:$x" -bsf:v h264_mp4toannexb -f h264 $n.h264 && python3 ../../scripts/mkjob.py $n.h264 $n.job; }
M="-profile:v main"
mk i720_q20 1280x720 1 a=1 $M -qp 20 & mk i720_q35 1280x720 1 a=1 $M -qp 35 &
mk i1080_q28 1920x1088 1 a=1 $M -qp 28 & mk i640 640x480 1 a=1 $M -qp 28 &
mk i320 320x240 1 a=1 $M -qp 28 & mk i720_cavlc 1280x720 1 a=1 -profile:v baseline -qp 28 &
wait
mk i720_hi 1280x720 1 a=1 -profile:v high -qp 28 & mk i720_nodb 1280x720 1 no-deblock=1 $M -qp 28 &
mk i640_db 640x480 1 deblock=2,-3 $M -qp 28 & mk i640_cqp 640x480 1 chroma-qp-offset=5 $M -qp 30 &
mk i640_sl4 640x480 1 slices=4 $M -qp 28 & mk p640_cavlc 640x480 4 weightp=0 -profile:v baseline -qp 30 -refs 2 &
wait
mk p720 1280x720 4 weightp=0 $M -qp 28 -refs 1 -bf 0 & mk p640r3 640x480 6 weightp=0 $M -qp 30 -refs 3 -bf 0 &
mk p640_wp 640x480 5 weightp=2 $M -qp 30 -refs 3 -bf 0 & mk b640 640x480 8 weightb=0:direct=spatial:b-pyramid=0:weightp=0 $M -qp 30 -refs 2 -bf 2 &
mk p1080 1920x1080 4 weightp=0 -profile:v high -qp 30 -refs 2 -bf 0 & mk p640_sl2 640x480 3 slices=2:weightp=0 $M -qp 30 -refs 1 -bf 0 &
wait
for w in 704 736 800 960 1024; do mk iw$w ${w}x480 1 a=1 $M -qp 28 & done
mk ih704 704x720 1 a=1 $M -qp 28 &
wait
mk p640_idc2 640x480 3 cabac-idc=2:weightp=0 $M -qp 30 -refs 1 -bf 0 & mk p640_idc1 640x480 3 cabac-idc=1:weightp=0 $M -qp 30 -refs 1 -bf 0 &
mk b640_wb 640x480 10 weightb=1:direct=spatial:b-pyramid=2:weightp=0 $M -qp 30 -refs 4 -bf 3 & mk b640_tmp 640x480 8 weightb=0:direct=temporal:b-pyramid=0:weightp=0 $M -qp 30 -refs 3 -bf 2 &
mk p640_mbs 640x480 3 slice-max-mbs=333:weightp=0 $M -qp 30 -refs 2 -bf 0 & mk p640_hi 640x480 6 weightp=2 -profile:v high -crf 26 -refs 4 -bf 2 &
wait
n=p640_fade; ffmpeg -v error -y -f lavfi -i "testsrc2=size=640x480:rate=30,fade=in:0:12" -frames:v 10 -pix_fmt yuv420p -c:v libx264 -threads 1 $M -qp 26 -refs 3 -bf 0 -x264-params scenecut=0:weightp=2 -bsf:v h264_mp4toannexb -f h264 $n.h264 && python3 ../../scripts/mkjob.py $n.h264 $n.job
mk s848 848x480 6 a=1 $M -crf 26 -bf 2 & mk s400 400x240 6 a=1 $M -crf 26 -bf 2 & mk s720 720x576 6 a=1 $M -crf 26 -bf 2 &
mk s1366 1366x768 6 a=1 $M -crf 26 -bf 2 & mk s176 176x144 6 a=1 $M -crf 24 & mk s432 432x240 6 a=1 -profile:v baseline -crf 26 &
wait
H="-profile:v high -crf 26 -bf 2"
mk cavlc_b 640x480 6 a=1 -coder 0 $H & mk cavlc_b720 1280x720 5 a=1 -coder 0 $H & mk cavlc_main 640x480 6 a=1 -coder 0 -profile:v main -crf 26 -bf 2 &
mk cqm 640x480 5 cqm=jvt $H & mk cqm_cavlc 640x480 5 cqm=jvt -coder 0 $H &
wait
