#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Do two builds tell the engine the same?  Runs decode jobs (see mkjob.py) in the
# emulator, with emu/ports.c in place of the engine, and compares what they write.
# usage: compare_fw.sh <old firmware> <new firmware> <file.job>...
set -u
cd "$(dirname "$0")/.." && make -s build/run_jobs || exit 2
cd - > /dev/null || exit 2
run=$(dirname "$0")/../build/run_jobs
tmp=$(mktemp -d) && trap 'rm -rf "$tmp"' EXIT
old=$1 new=$2; shift 2
export run tmp old new
compare() {
    local name; name=$tmp/$(basename "$1").$$
    for side in old new; do
        # without the reads, which depend on speed, and the addresses of the code
        if ! MOCK=1 "$run" "${!side}" "$1" "$name.t" /dev/null > "$name.log" || [ ! -s "$name.t" ]; then
            echo "FAILED: $1"
            rm -f "$name".*
            return
        fi
        tail -n 1 "$name.log" > "$name.$side"
        sed -E '/^R /d; s/ ?(@|pc=)[0-9a-f]+//' "$name.t" >> "$name.$side"
        rm -f "$name.t"
    done
    if cmp -s "$name.old" "$name.new"; then echo "same: $1"; else echo "DIFFERENT: $1"; fi
    rm -f "$name.old" "$name.new" "$name.log"
}
export -f compare
printf '%s\0' "$@" | xargs -0 -P "$(nproc)" -I{} bash -c 'compare "$1"' _ {} > "$tmp/result"
grep -v ^same "$tmp/result"
echo "$(grep -c ^same "$tmp/result") of $# the same"
[ "$(grep -c ^same "$tmp/result")" = $# ]
