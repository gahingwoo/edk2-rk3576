#!/bin/sh
# Host test of the write order. usage: run.sh OLD.bin NEW.bin [stride [unit]]
# OLD and NEW are firmware images that start at sector 64 (TaishanPi 3M, CM5-IO).
set -e
D=$(dirname "$0")
O=${TMPDIR:-/tmp}/rk-safe-write-test
cc -O2 -Wall -Wextra -Werror -DRK_SAFE_WRITE_HOST -o "$O" "$D/host_test.c" "$D/../SafeWrite.c"
"$O" "$@"
