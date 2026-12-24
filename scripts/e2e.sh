#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# e2e.sh orig|ours <clip on the console>: decode with Android's MediaCodec.
# Stops at the first memory fault or timeout and puts the original firmware
# back only after the driver has finished the job.
A=${PS5_ADB:?}; T=/data/local/tmp/hil; W=$1; F=$2; cd "$(dirname "$0")/.."
adb -s $A push kmod/vcn_swap.ko $T/ >/dev/null 2>&1
timeout 57 adb -s $A shell "
bad() { dmesg | tac | sed '/== e2e/q' | grep -cE 'page fault|timeout, signaled'; }
echo '== e2e $W' > /dev/kmsg
[ $W = ours ] && { insmod $T/vcn_swap.ko dry_run=0 || exit 1; }
CLASSPATH=/data/local/tmp/mcc2.dex timeout 25 app_process / ProsperoMediaCodecCheck --allow-default $T/$F > $T/e2e.log 2>&1 & P=\$!
while kill -0 \$P 2>/dev/null; do [ \$(bad) -gt 0 ] && { echo 'FAULT, stopping'; kill \$P; sleep 12; break; }; sleep 0.3; done
echo $F \$(grep DONE $T/e2e.log) distinct=\$(grep ^FRAME $T/e2e.log | cut -d' ' -f5 | sort -u | wc -l) digest=\$(grep ^FRAME $T/e2e.log | sha256sum | cut -c1-16) faults=\$(bad)
sleep 2; [ $W = ours ] && rmmod vcn_swap
dmesg | tac | sed '/== e2e/q' | tac | grep -E 'vcn_swap|page fault|starting at|timeout' | cut -c1-130 | head -16"
