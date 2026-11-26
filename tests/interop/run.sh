#!/bin/sh
# Host cross-test (task 2.5): proves interoperability of core/zmtp_codec with
# real libzmq (pyzmq PUB) and of core/status_codec with the Python frontend.
set -u
cd "$(dirname "$0")/../.."
PY=tools/.venv/bin/python
BUILD=tests/build
PORT=${PORT:-15556}
mkdir -p $BUILD
fail=0

if ! $PY -c "import zmq" 2>/dev/null; then
    echo "FAIL pyzmq missing: python3 -m venv tools/.venv && tools/.venv/bin/pip install pyzmq"
    exit 1
fi

clang++ -std=c++17 -Wall -Wextra -Werror -O1 -g -I. -fsanitize=address,undefined \
    -o $BUILD/zmq_sub_probe tests/interop/zmq_sub_probe.cpp \
    core/zmtp_codec.cpp core/ext_message.cpp core/json_lite.cpp || exit 1

# 1. Golden XRSP from the C++ codec validated by the Python frontend.
if $PY tools/frontend_check.py --verify-hex tests/golden/xrsp_golden.hex; then
    echo "ok   frontend_check.py validates golden XRSP"
else
    echo "FAIL frontend_check.py rejected golden XRSP"; fail=1
fi
# A corrupted copy must be rejected.
python3 -c "
h=open('tests/golden/xrsp_golden.hex').read().strip(); b=bytearray.fromhex(h); b[17]^=1
open('$BUILD/xrsp_corrupt.hex','w').write(b.hex())"
if $PY tools/frontend_check.py --verify-hex $BUILD/xrsp_corrupt.hex >/dev/null; then
    echo "FAIL corrupted XRSP accepted"; fail=1
else
    echo "ok   frontend_check.py rejects corrupted XRSP"
fi

# 2. SUB probe against a real pyzmq PUB: single frame, then topic + body.
for topic in "" "enc"; do
    $PY tools/ext_encoder_sim.py --bind tcp://127.0.0.1:$PORT --rate 500 --yaw -1.5708 \
        --pitch 0.125 --seq --topic "$topic" --no-stdin 2>/dev/null &
    SIM=$!
    if $BUILD/zmq_sub_probe 127.0.0.1 $PORT 100 -1.5708 0.125; then
        echo "ok   SUB probe received 100 messages (topic='$topic')"
    else
        echo "FAIL SUB probe (topic='$topic')"; fail=1
    fi
    kill $SIM 2>/dev/null; wait $SIM 2>/dev/null
done
exit $fail
