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
# Switchable external encoder (add-switchable-ext-source): needs the frontend network.
try "" -DCFG_EXT_SWITCHABLE=1
try "" -DCFG_EXT_SWITCHABLE=1 -DCFG_BENCH_EXT_ON_FRONTEND
try SINGLE_NIC -DCFG_EXT_SWITCHABLE=1 -DCFG_SINGLE_NIC=1
# Zone inhibit (add-az-el-zone-inhibit): one passing zone set-up, one failure per assert.
try "" -DCFG_ZONE_INHIBIT=1 -DCFG_AZ_ZERO_RAW=100000 -DCFG_EL_ZERO_RAW=1000 -DCFG_EL_SSI_SHARED_CLOCK=1
try AZ_RATIO -DCFG_AZ_RATIO=0
try EL_RATIO -DCFG_EL_RATIO=65
try ZONE_CELL_MDEG -DCFG_ZONE_CELL_MDEG=50
try AZ_TRAVEL -DCFG_AZ_TRAVEL_MIN_MDEG=10000 -DCFG_AZ_TRAVEL_MAX_MDEG=10000
try AZ_TRAVEL -DCFG_AZ_ZERO_RAW=16776000
try AZ_TRAVEL -DCFG_AZ_ZERO_RAW=1000
try EL_TRAVEL -DCFG_EL_ZERO_RAW=3500
try EL_TRAVEL -DCFG_EL_RATIO=8
try AZ_LIMIT -DCFG_AZ_LIMIT_MIN_MDEG=-200000 -DCFG_AZ_LIMIT_MAX_MDEG=200000
try AZ_LIMIT -DCFG_AZ_ZERO_RAW=3200 -DCFG_AZ_TRAVEL_MIN_MDEG=-280000 -DCFG_AZ_LIMIT_MIN_MDEG=-300000
try PITCH_SIGN -DCFG_PITCH_SIGN=0
try PITCH_OFFSET_RAD -DCFG_PITCH_OFFSET_RAD=7.0
try GPIO_INHIBIT -DCFG_GPIO_INHIBIT=17
try GPIO_INHIBIT -DCFG_GPIO_EL_SSI_DATA=9
try GPIO_INHIBIT -DCFG_GPIO_EL_SSI_CLOCK=27
try "" -DCFG_EL_SSI_SHARED_CLOCK=1 -DCFG_GPIO_EL_SSI_CLOCK=11
try GPIO_INHIBIT -DCFG_GPIO_INHIBIT=28
# Manual elevation test build (add-manual-elevation-test-input).
try "" -DCFG_ZONE_INHIBIT=1 -DCFG_EL_SOURCE_MANUAL=1
try EL_SOURCE_MANUAL -DCFG_EL_SOURCE_MANUAL=1
try EL_SOURCE_MANUAL -DCFG_ZONE_INHIBIT=1 -DCFG_EL_SOURCE_MANUAL=1 -DCFG_EL_SSI_SHARED_CLOCK=1
try EL_MANUAL_START_MDEG -DCFG_EL_MANUAL_START_MDEG=95000
try EL_MANUAL_START_MDEG -DCFG_EL_MANUAL_START_MDEG=-1
try EL_MANUAL_SLEW_MDEG_PER_MS -DCFG_EL_MANUAL_SLEW_MDEG_PER_MS=0
try EL_MANUAL_SLEW_MDEG_PER_MS -DCFG_EL_MANUAL_SLEW_MDEG_PER_MS=30000
exit $fail
