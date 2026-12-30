#!/bin/sh
# Build the native tool: build.sh [OUTPUT]. Needs Homebrew's snappy.
set -e
src=$(cd "$(dirname "$0")" && pwd)
brew=${HOMEBREW_PREFIX:-$(brew --prefix)}
out=${1:-${TMPDIR:-/tmp}/d3d9trace}
clang++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$brew/include" "$src"/*.cpp -L"$brew/lib" -lsnappy -lz -o "$out"
echo "$out"
