#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Encode a test picture on the console and measure it.  SRC is another source of FFmpeg.
# usage: enc.sh <firmware> <hil|native|own> <name> [option=value...]    options of run_enc
fw=$(realpath "$1") mode=$2 name=$3
shift 3
cd "$(dirname "$0")/.." || exit 1
. scripts/console.sh

w=640 h=480 n=8 codec=h264
format=nv12 decoded=nv12            # of the input, and of the stream
for option in "$@"; do
    case $option in
    w=*) w=${option#*=} ;;
    h=*) h=${option#*=} ;;
    n=*) n=${option#*=} ;;
    hevc=1) codec=hevc ;;
    fmt=1) format=p010le decoded=p010le ;;
    fmt=4) format=bgra ;;
    fmt=5) format=x2rgb10le ;;
    fmt=7) format=rgba ;;
    fmt=8) format=x2bgr10le ;;
    esac
done

set_mode "$mode"
dir=work/console/enc
out=$dir/$name.$mode
mkdir -p $dir
input=$dir/in_${w}x${h}_$n.$format
if [ ! -s "$input" ]; then
    ffmpeg -v error -y -f lavfi \
        -i "${SRC:-testsrc2}=size=${w}x$h:rate=30,noise=alls=6:allf=t" \
        -frames:v "$n" -pix_fmt $format -f rawvideo "$input" || exit 1
fi

push_tools "$fw" build/run_enc
console push -q "$input" $REMOTE/in.yuv > /dev/null
console shell "rm -f $REMOTE/o.enc"
run_with_module "./run_enc fw.bin in.yuv $TRACE o.enc $*"
rm -f "$out.$codec"
console pull -q $REMOTE/o.enc "$out.$codec" > /dev/null
[ $TRACE = /dev/null ] || console pull -q $REMOTE/$TRACE "$out.txt" > /dev/null

compare="psnr=stats_file=-"
if [ $format != $decoded ]; then
    compare="[1]scale=out_range=tv:out_color_matrix=bt709,format=$decoded[r];"
    compare+="[0]format=$decoded[t];[t][r]psnr=stats_file=-"
fi
psnr=$(ffmpeg -v error -f $codec -i "$out.$codec" \
    -f rawvideo -pix_fmt $format -s "${w}x$h" -i "$input" -lavfi "$compare" -f null - 2>&1 |
    sed 's/.*psnr_avg:\([^ ]*\) .*/\1/' | tr '\n' ' ' | cut -c1-300)
echo "$name ($mode) $(md5sum < "$out.$codec" | cut -c1-12) $psnr"
