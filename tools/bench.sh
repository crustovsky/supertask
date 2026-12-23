#!/usr/bin/env bash
# Measures the gates of CLAUDE.md's performance budget on this machine, as
# it is right now: the process count is whatever is running.
#
#   tools/bench.sh [--offscreen] [--runs N] [--seconds N]
#
# Startup: N launches, the median of the app's own marks, counted from
# just before exec so that loading the libraries is inside.
# Steady state: one launch left running; its CPU time over --seconds and
# its anonymous memory at the end. For the 10-minute memory gate pass
# --seconds 600.
#
# --offscreen renders without a display. A window the compositor does not
# show (another workspace, a locked session) stops sampling, which is the
# "hidden" gate; offscreen is always "shown", so it is how the refresh cost
# is measured when the session is locked. Its startup marks leave out the
# Wayland connection and are not the gate.
set -euo pipefail

BIN=${SUPERTASK_BIN:-build/src/app/supertask}
RUNS=10
SECONDS_STEADY=10
while (( $# )); do
    case $1 in
    --offscreen) export QT_QPA_PLATFORM=offscreen ;;
    --runs) RUNS=$2; shift ;;
    --seconds) SECONDS_STEADY=$2; shift ;;
    *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done
[[ -x $BIN ]] || { echo "no binary at $BIN; build a Release tree first" >&2; exit 1; }

# A config, state and socket of the bench's own: the user's are not
# touched, and an open supertask does not swallow the launches.
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
export XDG_CONFIG_HOME=$TMP XDG_STATE_HOME=$TMP SUPERTASK_SOCKET=$TMP/sock SUPERTASK_BENCH=1

median() { sort -n | awk '{ v[NR] = $1 } END { if (NR) print v[int((NR + 1) / 2)]; else print "-" }'; }

for (( i = 0; i < RUNS; i++ )); do
    SUPERTASK_BENCH_EXIT=1 SUPERTASK_BENCH_T0=$(date +%s%N) "$BIN" 2>> "$TMP/marks" || true
done
mark() { awk -v name="$1" '$1 == "bench" && $2 == name { print $3 }' "$TMP/marks" | median; }

echo "processes sampled (kernel threads are read but not kept): $(mark processes) of $(ls -d /proc/[0-9]* | wc -l)"
echo "startup, median of $RUNS, ms since exec:"
printf '  %-28s %6s   %s\n' "QApplication ready" "$(mark app)" ""
printf '  %-28s %6s   %s\n' "window shown" "$(mark shown)" ""
printf '  %-28s %6s   %s\n' "first frame" "$(mark first-frame)" "gate < 80"
printf '  %-28s %6s   %s\n' "process rows visible" "$(mark rows)" "gate < 120"
printf '  %-28s %6s   %s\n' "one process sample, ms" "$(awk '$2 == "sample-us" { printf "%.1f\n", $3 / 1000 }' "$TMP/marks" | median)" "gate < 20"

"$BIN" 2> /dev/null &
PID=$!
ticks() { awk '{ sub(/.*\) /, ""); print $12 + $13 }' "/proc/$PID/stat"; }
sleep 2
BEFORE=$(ticks)
sleep "$SECONDS_STEADY"
AFTER=$(ticks)
ANON=$(awk '/^RssAnon/ { print $2 }' "/proc/$PID/status")
kill "$PID"
HZ=$(getconf CLK_TCK)
awk -v t=$(( AFTER - BEFORE )) -v hz="$HZ" -v s="$SECONDS_STEADY" -v n="$(nproc)" -v anon="$ANON" 'BEGIN {
    core = 100 * t / hz / s
    printf "steady state over %d s:\n", s
    printf "  %-28s %6.2f   %s\n", "own CPU, % of one core", core, ""
    printf "  %-28s %6.3f   %s\n", "own CPU, % of the machine", core / n, "gate < 1 (0 while hidden)"
    printf "  %-28s %6.1f   %s\n", "anonymous memory, MB", anon / 1024, "gate < 25 after 10 minutes"
}'
