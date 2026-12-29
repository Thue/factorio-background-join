#!/bin/sh
# test/pack.sh <version> : compiles the library and packs it into dist/, for a release. Used by .github/workflows/release.yml.
set -eu
cd "$(dirname "$0")/.."; name=factorio-background-join-$1-linux-x64
make clean; make; strip --strip-debug background_join.so
new=$(objdump -T background_join.so | grep -o 'GLIBC_[0-9.]*' | sort -Vu | tail -1)
[ "$(printf '%s\n' GLIBC_2.35 "$new" | sort -V | tail -1)" = GLIBC_2.35 ] || { echo "needs $new, but the game only 2.35: compile on an older system"; exit 1; }
rm -rf dist; mkdir -p "dist/$name"
cp background_join.so factorio-background-join README.md NOTES.md LICENSE background_join.c Makefile "dist/$name/"
cd dist; tar czf "$name.tar.gz" --owner=0 --group=0 "$name"; sha256sum "$name.tar.gz" > "$name.tar.gz.sha256"; tar tzvf "$name.tar.gz"
