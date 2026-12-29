#!/bin/bash
# Builds the Boost 1.85 libraries the miner links on macOS.
#
# Homebrew disabled boost@1.85 and newer Boost no longer has the Asio and
# Process APIs this code uses, so the release is built here instead.
#
# usage: scripts/macos-boost.sh [install dir]     default ~/.veil-boost-1.85
set -euo pipefail

prefix="${1:-$HOME/.veil-boost-1.85}"
url=https://github.com/boostorg/boost/releases/download/boost-1.85.0/boost-1.85.0-b2-nodocs.tar.xz
sum=09f0628bded81d20b0145b30925d7d7492fd99583671586525d5d66d4c28266a

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"

curl -fsSL --retry 3 --retry-all-errors -o boost.tar.xz "$url"
echo "$sum  boost.tar.xz" | shasum -a 256 -c -
tar xJf boost.tar.xz
cd boost-1.85.0
./bootstrap.sh --with-libraries=system,filesystem,thread --prefix="$prefix"
./b2 -d0 link=static variant=release threading=multi install

echo "Boost 1.85 is in $prefix"
