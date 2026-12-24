#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# enc.sh <fw> <mode: hil|native|own> <name> [option=value...]  encode a test picture on the console and measure it
A=${PS5_ADB:?set PS5_ADB to the adb address of the console}; T=/data/local/tmp/hil; cd "$(dirname "$0")/.."; FW=$1; M=$2; N=$3; shift 3
case $M in hil) E=$HIL_ENV; TR=t.txt;; native) E="NATIVE=1 $HIL_ENV"; TR=/dev/null;; own) E="NATIVE=1 OWN=1 $HIL_ENV"; TR=/dev/null;; esac
W=640; H=480; F=8; X=h264; P=nv12; Q=nv12; for a in "$@"; do case $a in w=*) W=${a#*=};; h=*) H=${a#*=};; n=*) F=${a#*=};; hevc=1) X=hevc;; fmt=1) P=p010le; Q=p010le;; fmt=4) P=bgra;; fmt=5) P=x2rgb10le;; fmt=7) P=rgba;; fmt=8) P=x2bgr10le;; esac; done
C="psnr=stats_file=-"; [ $P != $Q ] && C="[1]scale=out_range=tv:out_color_matrix=bt709,format=$Q[r];[0]format=$Q[t];[t][r]psnr=stats_file=-"
O=work/console/enc; mkdir -p $O; I=$O/in_${W}x${H}_$F.$P
[ -s $I ] || ffmpeg -v error -y -f lavfi -i "${SRC:-testsrc2}=size=${W}x${H}:rate=30,noise=alls=6:allf=t" -frames:v $F -pix_fmt $P -f rawvideo $I
adb -s $A push $FW $T/fw.bin >/dev/null 2>&1; adb -s $A push $I $T/in.nv12 >/dev/null 2>&1; adb -s $A push kmod/hil/vcn_hil.ko build/run_enc $T/ >/dev/null 2>&1
timeout 58 adb -s $A shell "cd $T; rm -f o.enc; chmod 755 run_enc; insmod vcn_hil.ko && $E timeout 52 ./run_enc fw.bin in.nv12 $TR o.enc $* 2>&1; rmmod vcn_hil" | sed 's/^/  /;s/\r//' | tail -${LINES_MAX:-4}
adb -s $A pull $T/o.enc $O/$N.$M.$X >/dev/null 2>&1; [ $TR = t.txt ] && adb -s $A pull $T/t.txt $O/$N.$M.txt >/dev/null 2>&1
echo "$N ($M) $(md5sum < $O/$N.$M.$X | cut -c1-12) $(ffmpeg -v error -f $X -i $O/$N.$M.$X -f rawvideo -pix_fmt $P -s ${W}x$H -i $I -lavfi "$C" -f null - 2>&1 | sed 's/.*psnr_avg:\([^ ]*\) .*/\1/' | tr '\n' ' ' | cut -c1-300)"
