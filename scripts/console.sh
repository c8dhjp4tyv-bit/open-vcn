# shellcheck shell=bash
# SPDX-License-Identifier: GPL-2.0-only
# Parts that jobs.sh and enc.sh share.  Sets MODE_ENV and TRACE for the mode:
#   hil      firmware in the emulator on the console, with a register trace
#   native   the driver's firmware on the real VCPU
#   own      the given firmware on the real VCPU
# HIL_ENV has more variables for the test program.
: "${PS5_ADB:?set PS5_ADB to the adb address of the console}"
REMOTE=/data/local/tmp/hil

console() { adb -s "$PS5_ADB" "$@"; }

set_mode() {
    TRACE=/dev/null
    case $1 in
    hil) MODE_ENV="" TRACE=t.txt ;;
    native) MODE_ENV="NATIVE=1" ;;
    own) MODE_ENV="NATIVE=1 OWN=1" ;;
    *) echo "unknown mode $1" >&2; exit 2 ;;
    esac
    MODE_ENV="$MODE_ENV ${HIL_ENV:-}"
}

# push_tools <firmware> <test program>
push_tools() {
    console shell "mkdir -p $REMOTE" || exit 1
    console push -q "$1" $REMOTE/fw.bin > /dev/null || exit 1
    console push -q kmod/hil/vcn_hil.ko "$2" $REMOTE/ > /dev/null || exit 1
}

# Run a command with the module loaded, and show the last lines.
run_with_module() {
    timeout 58 adb -s "$PS5_ADB" shell \
        "cd $REMOTE; insmod vcn_hil.ko && $MODE_ENV timeout 52 $1 2>&1; rmmod vcn_hil" |
        tr -d '\r' | sed 's/^/  /' | tail -n "${LINES_MAX:-4}"
}
