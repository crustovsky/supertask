#!/bin/sh
# Copies this tree into a prefix, ~/.local by default: ./install.sh [prefix]
#
# Admin mode works only under /usr (sudo ./install.sh /usr): pkexec starts
# the helper by the one path the polkit policy names, and both must belong
# to root. Under any other prefix the window is installed without them and
# everything but admin mode works.
set -eu
prefix="${1:-$HOME/.local}"
case "$prefix" in /*) ;; *) prefix="$PWD/$prefix" ;; esac
cd "$(dirname "$0")"
mkdir -p "$prefix/bin" "$prefix/share/applications"
cp bin/supertask "$prefix/bin/"
cp share/applications/supertask.desktop "$prefix/share/applications/"
cp -r share/icons "$prefix/share/"
if [ "$prefix" = /usr ]; then
    mkdir -p /usr/lib/supertask /usr/share/polkit-1/actions
    cp lib/supertask/supertask-helper /usr/lib/supertask/
    cp share/polkit-1/actions/io.github.crustovsky.supertask.policy /usr/share/polkit-1/actions/
    echo "supertask installed under /usr, with admin mode"
else
    if command -v update-desktop-database >/dev/null 2>&1; then
        update-desktop-database "$prefix/share/applications" || true
    fi
    echo "supertask installed under $prefix, without admin mode; make sure $prefix/bin is on PATH"
fi
