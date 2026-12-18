#!/bin/sh
# Host tests for the Twenty20 engine: tests/run.sh path/to/t20cli
set -e
CLI=${1:-build/t20cli}
fail=0

check() {   # check NAME EXPECTED ACTUAL
    if [ "$2" = "$3" ]; then
        echo "ok   $1"
    else
        echo "FAIL $1: expected '$2', got '$3'"
        fail=1
    fi
}

VER=$(sed -n 's/^#define T20_VERSION "\(.*\)"$/\1/p' src/version.h)
check version "Twenty20 $VER" "$("$CLI" --version)"

set +e
"$CLI" >/dev/null 2>&1
check "no arguments exits 2" 2 $?
set -e

exit $fail
