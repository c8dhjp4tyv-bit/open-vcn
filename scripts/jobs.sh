#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# jobs.sh <fw> <mode: hil|native|own> <name>...  run job files on the console and check the pictures
A=${PS5_ADB:?set PS5_ADB to the adb address of the console}; T=/data/local/tmp/hil; cd "$(dirname "$0")/.."; FW=$1; M=$2; shift 2
case $M in hil) E=$HIL_ENV; TR=1; TF=t.txt;; native) E="NATIVE=1 $HIL_ENV"; TR=;; own) E="NATIVE=1 OWN=1"; TR=;; esac
[ -z "$TR" ] && TF=/dev/null
O=work/console/jobs; mkdir -p $O
adb -s $A shell "mkdir -p $T; grep -q vcn_tests /sys/power/wake_lock || echo vcn_tests > /sys/power/wake_lock"
adb -s $A push $FW $T/fw.bin >/dev/null 2>&1; adb -s $A push kmod/hil/vcn_hil.ko build/run_jobs $T/ >/dev/null 2>&1
adb -s $A get-state >/dev/null || exit 1
for n in "$@"; do rm -f $O/$n.$M.nv12; adb -s $A shell rm -f $T/o.nv12; adb -s $A push work/streams/$n.job $T/ >/dev/null 2>&1
  timeout 58 adb -s $A shell "cd $T; chmod 755 run_jobs; insmod vcn_hil.ko && $E timeout 52 ./run_jobs fw.bin $n.job $TF o.nv12 2>&1; rmmod vcn_hil" | sed 's/^/  /;s/\r//' | tail -${LINES_MAX:-4}
  adb -s $A pull $T/o.nv12 $O/$n.$M.nv12 >/dev/null 2>&1
  [ -n "$TR" ] && adb -s $A pull $T/t.txt $O/$n.$M.txt >/dev/null 2>&1
  [ -s $O/$n.$M.nv12 ] || { echo "$n ($M) no output"; continue; }
  echo -n "$n ($M) "; python3 scripts/cmp_jobs.py $(ls work/streams/$n.{h264,h265,ivf} 2>/dev/null) work/streams/$n.job $O/$n.$M.nv12; done
