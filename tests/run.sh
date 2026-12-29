#!/usr/bin/env bash
# Host tests of the logic: bash tests/run.sh
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
san="-fsanitize=address,undefined"
# Without libasan/libubsan g++ cannot link the sanitizers; then use clang++ (has its own).
cxx=g++
echo 'int main() {}' | g++ $san -x c++ - -o "$tmp/probe" 2>/dev/null || cxx=clang++
"$cxx" -std=c++20 -Wall -Wextra -Werror $san -fno-sanitize-recover=all \
  -Iinclude tests/test_takeover.cpp -o "$tmp/t"
"$tmp/t"
