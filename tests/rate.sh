#!/usr/bin/env bash
# Offline test for the host-rate bridge (#26: exports and project previews at another rate came out sharp). No ROMs, no SDK.
# Must print OK.
set -euo pipefail
cd "$(dirname "$0")/.."
T=build/test; mkdir -p "$T"
S="-fsanitize=address,undefined -fno-sanitize-recover=undefined -O1 -g"
cc $S -w -Isrc/dsp/resample -c src/dsp/resample/resample.c -o "$T/rs_resample.o"
cc $S -w -Isrc/dsp/resample -c src/dsp/resample/resamplesubs.c -o "$T/rs_resamplesubs.o"
cc $S -w -Isrc/dsp/resample -c src/dsp/resample/filterkit.c -o "$T/rs_filterkit.o"
g++ $S -std=c++17 -Isrc -o "$T/ratetest" tests/rate_test.cpp "$T/rs_resample.o" "$T/rs_resamplesubs.o" "$T/rs_filterkit.o" -lm
"$T/ratetest"
