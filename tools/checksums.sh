#!/bin/sh
# Writes dist/SHA256SUMS for the release files of this version: the
# pacman package (tools/mkpkg.sh) and the binary tarball
# (tools/mktarball.sh). One line a file, by its name alone, so that
# `sha256sum -c SHA256SUMS` works in the folder they were downloaded to.
set -eu
cd "$(dirname "$0")/.."
ver=$(sed -n 's/^project(supertask VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
out=dist/SHA256SUMS
mkdir -p dist
: > "$out"
check=$(mktemp -d)
trap 'rm -rf "$check"' EXIT
for f in packaging/aur/supertask-"$ver"-*.pkg.tar.zst dist/supertask-v"$ver"-*.tar.gz; do
    [ -f "$f" ] || { echo "no release file $f: run tools/mkpkg.sh and tools/mktarball.sh first" >&2; exit 1; }
    (cd "$(dirname "$f")" && sha256sum "$(basename "$f")") >> "$out"
    cp "$f" "$check/"
done
# As whoever downloads them will: the list beside the files.
cp "$out" "$check/"
(cd "$check" && sha256sum -c --quiet SHA256SUMS)
echo "$out"
