#!/bin/sh
# Builds the engine tests and runs the independent sections, three at a time.
set -e
cd "$(dirname "$0")"; out=${TMPDIR:-/tmp}/firewall-tests; mkdir -p "$out"
${CXX:-g++} -std=c++17 -O3 -ffast-math -fno-finite-math-only ${ARCH--mavx2 -mfma} -pthread -Wall -Wextra engine_test.cpp -o "$out/t"
printf '%s\n' 1 2 3 4 5 6 9 | xargs -P 3 -I{} sh -c '"$0/t" {} > "$0/{}.log" || true' "$out"
"$out/t" 7 > "$out/7.log"; "$out/t" 8 > "$out/8.log"   # one is multi-threaded, one measures time
cat "$out"/[1-9].log; ! grep -q FAIL "$out"/[1-9].log
