#!/bin/sh
# Build and run the 2048 logic tests on a PC:  sh test/run.sh
cd "$(dirname "$0")" || exit 1
mkdir -p build
gcc -std=gnu99 -Istubs -I../src test_2048.c -o build/test_2048 && ./build/test_2048
