#!/usr/bin/env bash
# Writes tests/fixtures/proc-a and proc-b: two made-up /proc trees one
# sample apart. Made up on purpose: a saved real tree would carry the
# command lines of whoever saved it. The files are committed; run this only
# to change them, and change the numbers in tests/test_core.cpp with them.
set -euo pipefail
cd "$(dirname "$0")/../tests/fixtures"
rm -rf proc-a proc-b

USERSLICE=/user.slice/user-1000.slice/user@1000.service
KTHREAD=2129984   # PF_KTHREAD | PF_NOFREEZE
PLAIN=4194304

# proc <tree> <pid> <comm> <ppid> <flags> <utime> <stime> <start> <resident> <shared> <cgroup> <cmdline, \0 separated>
proc() {
    local dir=$1/$2
    mkdir -p "$dir"
    echo "$2 ($3) S $4 $2 $2 0 -1 $5 0 0 0 0 $6 $7 0 0 20 0 1 0 $8 1000000 $9 18446744073709551615 0 0 0 0 0 0 0 0 0 0 0 0 17 3 0 0 0 0 0" > "$dir/stat"
    echo "250000 $9 ${10} 100 0 5000 0" > "$dir/statm"
    echo "0::${11}" > "$dir/cgroup"
    printf "${12}" > "$dir/cmdline"
}
# io <tree> <pid> <read_bytes> <write_bytes>
io() {
    printf 'rchar: 1\nwchar: 2\nsyscr: 3\nsyscw: 4\nread_bytes: %s\nwrite_bytes: %s\ncancelled_write_bytes: 77\n' "$3" "$4" > "$1/$2/io"
}
system() {
    mkdir -p "$1"
    printf 'cpu  %s\ncpu0 1 2 3 4 5 6 7 8 9 10\nintr 5\n' "$2" > "$1/stat"
    printf 'MemTotal:       16000000 kB\nMemFree:         1000000 kB\nMemAvailable:   %s kB\nBuffers: 5 kB\n' "$3" > "$1/meminfo"
    mkdir -p "$1/self" "$1/sys"   # not processes
}

# 1000 ticks pass between the two trees, 700 of them idle.
system proc-a "100 0 100 700 100 0 0 0 0 0" 12000000
system proc-b "300 0 200 1300 200 0 0 0 0 0" 10000000

for t in proc-a proc-b; do
    proc $t 1 systemd 0 $PLAIN 50 50 1 3000 2000 /init.scope '/sbin/init\0'
    proc $t 2 kthreadd 0 $KTHREAD 0 5 2 0 0 / ''
    proc $t 100 systemd 1 $PLAIN 5 5 900 2500 2000 $USERSLICE/init.scope '/usr/lib/systemd/systemd\0--user\0'
    proc $t 400 xdg-desktop-por 100 $PLAIN 1 1 1500 2000 1500 $USERSLICE/session.slice/xdg-desktop-portal-hyprland.service '/usr/lib/xdg-desktop-portal-hyprland\0'
    proc $t 300 'Web Content (x)' 200 $PLAIN 7 7 2100 9000 4000 $USERSLICE/app.slice/app-graphical.slice/app-Hyprland-kitty-abc123.scope '/usr/lib/browser/browser\0-contentproc\0'
done
# kitty uses 100 of the 1000 ticks and moves 2,000,000 bytes.
proc proc-a 200 kitty 100 $PLAIN 10 5 2000 3000 1000 $USERSLICE/app.slice/app-graphical.slice/app-Hyprland-kitty-abc123.scope '/usr/bin/kitty\0--single-instance\0'
proc proc-b 200 kitty 100 $PLAIN 60 55 2000 3500 1000 $USERSLICE/app.slice/app-graphical.slice/app-Hyprland-kitty-abc123.scope '/usr/bin/kitty\0--single-instance\0'
io proc-a 200 1000 2000
io proc-b 200 1501000 502000
# PID 201 exits and the PID is taken by a new process; 500 is new.
proc proc-a 201 bash 200 $PLAIN 40 0 2050 1000 500 $USERSLICE/app.slice/app-graphical.slice/app-Hyprland-kitty-abc123.scope 'bash\0'
proc proc-b 201 sleep 200 $PLAIN 90 0 7000 300 200 $USERSLICE/app.slice/app-graphical.slice/app-Hyprland-kitty-abc123.scope 'sleep\0100\0'
proc proc-b 500 cat 201 $PLAIN 3 0 7100 300 200 $USERSLICE/app.slice/app-graphical.slice/app-Hyprland-kitty-abc123.scope 'cat\0'
# A process that exits mid-read: a directory with nothing readable in it.
mkdir -p proc-b/600
