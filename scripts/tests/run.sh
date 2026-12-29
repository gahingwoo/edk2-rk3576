#!/usr/bin/env bash
#
# Every check of the firmware that needs neither a board nor an EDK2 build.
#
#   scripts/tests/run.sh             all of them
#   scripts/tests/run.sh eqos acpi   those whose name has one of the words
#
# Needs gcc, make, python3 (3.11 or later) and iasl: on Debian and Ubuntu
# "apt install build-essential acpica-tools". A new test is a folder here with
# a Makefile that has a "run" target; it is found by itself.
#
# SPDX-License-Identifier: BSD-2-Clause-Patent
#
set -uo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TOP="$(cd "$HERE/../.." && pwd)"
cd "$TOP" || exit 1
export PYTHONDONTWRITEBYTECODE=1
LOG="$(mktemp)"
trap 'rm -f "$LOG"' EXIT
names=() results=() times=() failed=0

wanted() {
    [ "${#WORDS[@]}" -eq 0 ] && return 0
    local w
    for w in "${WORDS[@]}"; do [[ "$1" == *"$w"* ]] && return 0; done
    return 1
}

run() {     # name, command...
    local name="$1" start result=ok
    shift
    wanted "$name" || return 0
    start=$(date +%s%N)
    "$@" >"$LOG" 2>&1 || { result=FAIL; failed=1; }
    names+=("$name") results+=("$result")
    times+=("$(( ($(date +%s%N) - start) / 1000000 ))")
    echo "== $name: $result"
    if [ "$result" = FAIL ]; then
        tail -n 200 "$LOG"
        echo "   again: $*"
    else
        grep -E '^known:' "$LOG"
    fi
    return 0
}

WORDS=("$@")
run fwcheck-sources python3 "$HERE/fwcheck/sources.py"
run assert-on-write python3 "$HERE/assert-on-write.py"
run fwcheck-acpi    python3 "$HERE/fwcheck/acpi.py" check
for mk in "$HERE"/*/Makefile Silicon/Rockchip/*/*/HostTest/Makefile; do
    [ -f "$mk" ] || continue
    dir="$(dirname "$mk")"
    name="$(basename "$dir")"
    [ "$name" = HostTest ] && name="$(basename "$(dirname "$dir")")"
    # Two need a source tree that this script does not fetch; the firmware
    # build (.github/workflows/build.yml) runs them.
    case "$name" in
        dtfixup-host) need="${LINUX:-}"; what="LINUX=<a kernel tree>" ;;
        emmc-host)    need="$(ls "${EDK2:-third_party/edk2}/MdeModulePkg/Bus/Sd/EmmcDxe/EmmcBlockIo.c" 2>/dev/null)"
                      what="the patched EDK2 (scripts/setup-host.sh)" ;;
        *)            need=yes ;;
    esac
    if [ -z "$need" ]; then
        ! wanted "$name" || echo "== $name: skipped, needs $what"
        continue
    fi
    run "$name" make -s -C "$dir" run
done
run settings-list   python3 scripts/test_features.py
run emmc-image      python3 scripts/test_emmc_fit.py
run new-board       python3 scripts/test_new_board.py
run kd-bugcheck     python3 scripts/test_kd_bugcheck.py
run network-time    env EDK2_DIR="$(python3 "$HERE/fwcheck/acpi.py" headers)" \
    Silicon/Rockchip/Drivers/NetworkTimeSyncDxe/HostTest/run.sh

{
    echo
    echo "| test | result | seconds |"
    echo "| --- | --- | --- |"
    for i in "${!names[@]}"; do
        printf '| %s | %s | %d.%d |\n' "${names[$i]}" "${results[$i]}" "$((times[i] / 1000))" "$((times[i] % 1000 / 100))"
    done
} | tee -a "${GITHUB_STEP_SUMMARY:-/dev/null}"
[ "${#names[@]}" -gt 0 ] || { echo "no test of that name"; exit 1; }
exit "$failed"
