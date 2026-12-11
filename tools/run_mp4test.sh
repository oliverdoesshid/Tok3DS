#!/bin/sh
# Host test: MP4 parser + ADTS output.
# Compiles tiktok3ds/source/mp4.c on the PC and runs it on the test sample.
set -e
cd "$(dirname "$0")/.."

if [ ! -f .tmp/sample.mp4 ]; then
    echo "no .tmp/sample.mp4 — run the app once on a New 3DS and it will cache one"
    exit 1
fi

gcc -O2 -Wall -I source tools/mp4test.c source/mp4.c -o /tmp/mp4test \
  || clang -O2 -Wall -I source tools/mp4test.c source/mp4.c -o /tmp/mp4test \
  || { echo "need gcc or clang"; exit 1; }

/tmp/mp4test .tmp/sample.mp4