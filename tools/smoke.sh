#!/bin/sh
# Headless smoke runs of the built app: each tab opened on the offscreen
# platform over this machine's real /proc and /sys, grabbed and closed,
# and checked for a clean exit and what it leaves on disk. CI runs this
# after the unit tests. Usage: tools/smoke.sh [path/to/supertask]
set -eu
BIN=${1:-build/src/app/supertask}
BIN=$(realpath "$BIN")
T=$(mktemp -d)
trap 'kill "${first:-}" 2>/dev/null || true; rm -rf "$T"' EXIT
export QT_QPA_PLATFORM=offscreen XDG_CONFIG_HOME=$T/cfg XDG_STATE_HOME=$T/state
export SUPERTASK_SOCKET=$T/instance.sock
export QT_LOGGING_RULES='*.warning=false'
fail=0
ini=$XDG_CONFIG_HOME/supertask/supertask.ini

# run NAME TAB SAMPLES: a session that opens TAB, grabs the window after
# SAMPLES samples and quits.
run() {
    name=$1
    if SUPERTASK_TAB="$2" SUPERTASK_GRAB="$T/$name.png" SUPERTASK_GRAB_AFTER="$3" \
        timeout 60 "$BIN" > "$T/$name.log" 2>&1 && [ -s "$T/$name.png" ]; then
        echo "ok   $name"
    else
        echo "FAIL $name (exit $?)"; sed 's/^/     /' "$T/$name.log" | head -20; fail=1
    fi
}
check() {  # check NAME CONDITION...
    name=$1; shift
    if "$@"; then echo "ok   $name"; else echo "FAIL $name"; fail=1; fi
}

check "--version names the program" sh -c "'$BIN' --version | grep -q '^supertask [0-9]'"
run processes "" 4
check "config written with its sections" grep -q '^\[general\]' "$ini"
before=$(cat "$ini")
# Where there is no GPU, no drive or no systemd to ask, the tab opens empty.
run performance performance 4
run services services 4
check "later starts leave the config alone" test "$before" = "$(cat "$ini")"

printf '[general]\nrefresh=banana\n[theme]\nname=no-such-theme\n[colors]\nwindow=not-a-colour\n' > "$ini"
run badconfig "" 3
printf '[general]\nrefresh=100\n' > "$ini"
run fastrefresh performance 8
rm -f "$ini"

# One instance: a second launch returns at once and the first lives on.
# Started bare, not under timeout: the PID must be the app's own, or the
# SIGKILL below would hit the wrapper and leave the app running.
"$BIN" > "$T/first.log" 2>&1 &
first=$!
sleep 1
check "second launch exits cleanly" timeout 5 "$BIN"
check "and the first is still running" kill -0 "$first"
# Killed outright, it leaves its socket behind, as a crash would. That
# must not keep the next start out.
kill -9 "$first"; wait "$first" 2>/dev/null || true
first=
check "the killed instance left its socket" test -e "$SUPERTASK_SOCKET"
run afterstale "" 2

exit $fail
