#!/bin/sh
# Build-time configuration checks (task 1.5).
# Compiles core/config.h with good values (must succeed) and with each bad
# value (must fail with an error naming the offending constant).
set -u
cd "$(dirname "$0")/.."
CXX=${CXX:-clang++}
fail=0

try() { # $1 = expected constant name ("" = must compile), rest = -D flags
    want=$1; shift
    out=$(printf '#include "core/config.h"\nint main(){return 0;}\n' |
          $CXX -std=c++17 -fsyntax-only -x c++ -I. "$@" - 2>&1)
    rc=$?
    if [ -z "$want" ]; then
        if [ $rc -ne 0 ]; then echo "FAIL default config does not compile:"; echo "$out"; fail=1
        else echo "ok   default config compiles"; fi
    elif [ $rc -eq 0 ]; then
        echo "FAIL $* compiled but should fail naming $want"; fail=1
    elif echo "$out" | grep -q "static assertion failed.*$want"; then
        echo "ok   $* -> error names $want"
    else
        echo "FAIL $* failed without naming $want:"; echo "$out"; fail=1
    fi
}

try ""
try LIMIT_MIN -DCFG_LIMIT_MIN=50000 -DCFG_LIMIT_MAX=40000
try LIMIT_MIN -DCFG_LIMIT_MIN=-1
try LIMIT_MAX -DCFG_LIMIT_MAX=16777216
try LIMIT_MIN -DCFG_LIMIT_MIN=200000 -DCFG_LIMIT_MAX=200000
try YAW_SIGN  -DCFG_YAW_SIGN=0
try YAW_SIGN  -DCFG_YAW_SIGN=2
try CROSS_TOL_RAD -DCFG_CROSS_TOL_RAD=0.0
try YAW_OFFSET_RAD -DCFG_YAW_OFFSET_RAD=7.0
try CROSS_TOL_MIN_RAD -DCFG_CROSS_TOL_MIN_RAD=0.0
try CROSS_TOL_MAX_RAD -DCFG_CROSS_TOL_MAX_RAD=3.5
try CROSS_TOL_MIN_RAD -DCFG_CROSS_TOL_MIN_RAD=0.3 -DCFG_CROSS_TOL_MAX_RAD=0.2 -DCFG_CROSS_TOL_RAD=0.25
try CROSS_TOL_RAD -DCFG_CROSS_TOL_RAD=0.6 -DCFG_CROSS_TOL_MAX_RAD=0.5
try CROSS_TOL_RAD -DCFG_CROSS_TOL_RAD=0.005
try TEST_POS -DCFG_TEST_POS=16777216
try TEST_POS -DCFG_TEST_POS=-1
try TEST_POS_HYST -DCFG_TEST_POS=100 -DCFG_TEST_POS_HYST=101
exit $fail
