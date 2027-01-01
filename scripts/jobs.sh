#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Decode jobs from work/streams on the console and check the pictures.
# usage: jobs.sh <firmware> <hil|native|own> <name>...
# Exits with 1 when one of them is not right.
fw=$(realpath "$1") mode=$2
shift 2
cd "$(dirname "$0")/.." || exit 1
. scripts/console.sh

set_mode "$mode"
push_tools "$fw" build/run_jobs
# the console must not fall asleep
console shell "grep -q vcn_tests /sys/power/wake_lock || echo vcn_tests > /sys/power/wake_lock"
mkdir -p work/console/jobs
failed=0

for name in "$@"; do
    job=work/streams/$name.job
    out=work/console/jobs/$name.$mode
    rm -f "$out.nv12"
    console shell "rm -f $REMOTE/o.nv12"
    console push -q "$job" $REMOTE/ > /dev/null
    run_with_module "./run_jobs fw.bin $name.job $TRACE o.nv12"
    console pull -q $REMOTE/o.nv12 "$out.nv12" > /dev/null 2>&1
    [ $TRACE = /dev/null ] || console pull -q $REMOTE/$TRACE "$out.txt" > /dev/null
    if [ ! -s "$out.nv12" ]; then
        echo "$name ($mode) no output"
        failed=1
        continue
    fi
    for stream in work/streams/"$name".{h264,h265,ivf}; do
        [ -e "$stream" ] && break
    done
    result=$(python3 scripts/cmp_jobs.py "$stream" "$job" "$out.nv12") || failed=1
    echo "$name ($mode) $result"
done
exit $failed
