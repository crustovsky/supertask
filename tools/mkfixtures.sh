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
    printf 'cpu  %s\ncpu0 %s\ncpu1 %s\nintr 5\n' "$2" "$4" "$5" > "$1/stat"
    printf 'MemTotal:       16000000 kB\nMemFree:         1000000 kB\nMemAvailable:   %s kB\nBuffers: 5 kB\nCached:  3000000 kB\nShmem:  500000 kB\nSReclaimable:  200000 kB\nSwapTotal: 4000000 kB\nSwapFree: 3000000 kB\n' "$3" > "$1/meminfo"
    printf '1.10 1.07 0.84 1/1025 611900\n' > "$1/loadavg"
    printf '100134.36 418839.90\n' > "$1/uptime"
    printf 'processor\t: 0\nvendor_id\t: Test\nmodel name\t: Test CPU 9000\nflags\t: a b\n' > "$1/cpuinfo"
    mkdir -p "$1/net"
    mkdir -p "$1/self" "$1/sys"   # not processes
}

# 1000 ticks pass between the two trees, 700 of them idle.
# Core 0 is 60% busy over them, core 1 only waits.
system proc-a "100 0 100 700 100 0 0 0 0 0" 12000000 "50 0 50 350 50 0 0 0 0 0" "50 0 50 350 50 0 0 0 0 0"
system proc-b "300 0 200 1300 200 0 0 0 0 0" 10000000 "250 0 150 550 50 0 0 0 0 0" "50 0 50 750 150 0 0 0 0 0"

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
# kitty holds sockets 5001 and 5002, and 5003 together with its child 300,
# which is listed first by neither tree's order mattering: see the test.
for t in proc-a proc-b; do
    mkdir -p $t/200/fd $t/300/fd
    ln -s /dev/null $t/200/fd/0
    ln -s 'socket:[5001]' $t/200/fd/5
    ln -s 'socket:[5002]' $t/200/fd/6
    ln -s 'socket:[5003]' $t/200/fd/7
    ln -s 'socket:[5003]' $t/300/fd/3
    ln -s 'anon_inode:[eventfd]' $t/300/fd/4
    mkdir -p $t/400/fd   # readable, and no socket in it
    ln -s /dev/null $t/400/fd/0
done
# DRM clients. kitty holds GPU client 10 on two fds and shares it with its
# child 300, which also has client 11 of its own. 400 holds the NPU.
# drm <tree> <pid> <fd> <node> <client> <pdev> <lines...>
drm() {
    local t=$1 pid=$2 fd=$3 node=$4 client=$5 pdev=$6; shift 6
    mkdir -p $t/$pid/fd $t/$pid/fdinfo
    ln -s /dev/$node $t/$pid/fd/$fd
    { printf 'pos:\t0\nflags:\t02100002\ndrm-driver:\tmade-up\ndrm-client-id:\t%s\ndrm-pdev:\t%s\n' $client $pdev
      printf '%b\n' "$@"; } > $t/$pid/fdinfo/$fd
}
GPU=0000:62:00.0
NPU=0000:63:00.1
MEM='drm-memory-vram:\t1024 KiB\ndrm-memory-gtt: \t2048 KiB'
for fd in 8 9; do
    drm proc-a 200 $fd dri/renderD128 10 $GPU "$MEM" 'drm-engine-gfx:\t1000000000 ns' 'drm-engine-compute:\t0 ns'
    drm proc-b 200 $fd dri/renderD128 10 $GPU "$MEM" 'drm-engine-gfx:\t1500000000 ns' 'drm-engine-compute:\t200000000 ns'
done
drm proc-a 300 5 dri/renderD128 10 $GPU "$MEM" 'drm-engine-gfx:\t1000000000 ns' 'drm-engine-compute:\t0 ns'
drm proc-b 300 5 dri/renderD128 10 $GPU "$MEM" 'drm-engine-gfx:\t1500000000 ns' 'drm-engine-compute:\t200000000 ns'
drm proc-a 300 6 dri/card1 11 $GPU 'drm-engine-gfx:\t0 ns'
drm proc-b 300 6 dri/card1 11 $GPU 'drm-engine-gfx:\t100000000 ns'
# 400 also holds a client on the GPU that sleeps. Its file says the engine
# worked; it must not be read.
drm proc-a 400 4 dri/renderD129 20 0000:01:00.0 'drm-engine-gfx:\t0 ns'
drm proc-b 400 4 dri/renderD129 20 0000:01:00.0 'drm-engine-gfx:\t2000000000 ns'
for t in proc-a proc-b; do
    drm $t 400 3 accel/accel0 7 $NPU 'made-up-heap-alloc:\t848 KiB' 'drm-total-memory:\t64 MiB' 'drm-shared-memory:\t0'
done

# PID 201 exits and the PID is taken by a new process; 500 is new.
proc proc-a 201 bash 200 $PLAIN 40 0 2050 1000 500 $USERSLICE/app.slice/app-graphical.slice/app-Hyprland-kitty-abc123.scope 'bash\0'
proc proc-b 201 sleep 200 $PLAIN 90 0 7000 300 200 $USERSLICE/app.slice/app-graphical.slice/app-Hyprland-kitty-abc123.scope 'sleep\0100\0'
proc proc-b 500 cat 201 $PLAIN 3 0 7100 300 200 $USERSLICE/app.slice/app-graphical.slice/app-Hyprland-kitty-abc123.scope 'cat\0'
# A process that exits mid-read: a directory with nothing readable in it.
mkdir -p proc-b/600

# The machine. In two seconds the drive reads 4096 sectors, writes 2048 and
# is busy for 1000 ms; wlan0 receives 2,000,000 bytes and sends 1,000,000.
# disk <tree> <sectors read> <sectors written> <busy ms>
disk() {
    printf ' 259 0 nvme0n1 100 0 %s 50 200 0 %s 80 0 %s 130 0 0 0 0 0 0\n 259 1 nvme0n1p1 9 0 99 5 9 0 99 8 0 9 13 0 0 0 0 0 0\n   7 0 loop0 1 0 2 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n 251 0 zram0 5 0 40 0 5 0 40 0 0 4 4 0 0 0 0 0 0\n' "$2" "$3" "$4" > "$1/diskstats"
}
# net <tree> <wlan0 received> <wlan0 sent>
net() {
    {
        echo 'Inter-|   Receive                                                |  Transmit'
        echo ' face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed'
        echo '    lo: 5000 50 0 0 0 0 0 0 5000 50 0 0 0 0 0 0'
        echo " wlan0: $2 10 0 0 0 0 0 0 $3 10 0 0 0 0 0 0"
        echo 'tailscale0: 700 7 0 0 0 0 0 0 900 9 0 0 0 0 0 0'
        echo ' veth1: 1 1 0 0 0 0 0 0 1 1 0 0 0 0 0 0'
    } > "$1/net/dev"
}
disk proc-a 2000 4000 1000
disk proc-b 6096 6048 2000
net proc-a 1000 500
net proc-b 2001000 1000500

rm -rf sys
put() { mkdir -p "$(dirname "sys/$1")"; echo "$2" > "sys/$1"; }
put block/nvme0n1/size 2000000
put block/nvme0n1/device/model 'Test Drive 1TB   '
put block/nvme0n1/device/hwmon3/temp1_input 38850
put block/zram0/mm_stat '1310859264 614070604 704585728        0 1565417472    29557    87553    76334   192725'
put block/loop0/size 10
put class/hwmon/hwmon1/name acpitz
put class/hwmon/hwmon1/temp1_input 20000
put class/hwmon/hwmon5/name k10temp
put class/hwmon/hwmon5/temp1_input 45125
put class/hwmon/hwmon5/temp1_label Tctl
put class/hwmon/hwmon5/temp2_input junk
put class/hwmon/hwmon9/name nvme
put class/hwmon/hwmon9/temp1_input 31000
put class/hwmon/hwmon9/temp1_label Composite
put class/hwmon/hwmon8/name mt7921_phy0
put class/hwmon/hwmon8/temp1_input 44000
put class/hwmon/hwmon10/name nvme
put class/hwmon/hwmon10/temp1_input 32000
put class/hwmon/hwmon10/temp1_label Composite
put class/net/wlan0/device/uevent DRIVER=test
put class/net/wlan0/type 1
put class/net/wlan0/operstate up
put class/net/wlan0/speed -1
put class/net/tailscale0/type 65534
put class/net/tailscale0/operstate unknown
put class/net/veth1/type 1
put class/net/veth1/operstate up
put class/net/lo/type 772
put devices/system/cpu/cpu0/cpufreq/scaling_cur_freq 2000000
put devices/system/cpu/cpu1/cpufreq/scaling_cur_freq 3000000

# Two GPUs and an NPU. The first GPU is awake, the second and the NPU
# sleep: of those only power/runtime_status may be read.
rm -rf sys/class/drm sys/class/accel sys/devices/pci0000:00
device() { # <class entry> <pci address> <driver>
    mkdir -p "sys/class/$1"
    ln -s "../../../devices/pci0000:00/$2" "sys/class/$1/device"
    mkdir -p "sys/devices/pci0000:00/$2"
    ln -sfn "../../../bus/pci/drivers/$3" "sys/devices/pci0000:00/$2/driver"
}
device drm/card1 0000:62:00.0 amdgpu
device drm/renderD128 0000:62:00.0 amdgpu
device drm/card0 0000:01:00.0 amdgpu
device drm/renderD129 0000:01:00.0 amdgpu
device accel/accel0 0000:63:00.1 amdxdna
put class/drm/card1-DP-1/status connected
put class/drm/version "drm 1.1.0 20060810"
G=devices/pci0000:00/0000:62:00.0
put $G/vendor 0x1002
put $G/device 0x150e
put $G/power/runtime_status active
put $G/gpu_busy_percent 14
put $G/mem_info_vram_used 1073741824
put $G/mem_info_vram_total 4294967296
put $G/mem_info_gtt_used 268435456
put $G/mem_info_gtt_total 8589934592
put $G/hwmon/hwmon4/name amdgpu
put $G/hwmon/hwmon4/temp1_input 43000
put $G/hwmon/hwmon4/power1_input 7500000
put $G/hwmon/hwmon4/freq1_input 1240000000
ln -s ../.. sys/$G/hwmon/hwmon4/device
ln -s ../../$G/hwmon/hwmon4 sys/class/hwmon/hwmon4
# gpu_metrics, format 3.0: 264 bytes, all zero but the header, two of the
# eight NPU columns (40% and 42%), the NPU's power (1250 mW) and its clock
# (1500 MHz).
{
    printf '\010\001\003\000'; head -c 42 /dev/zero
    printf '\050\000\052\000'; head -c 12 /dev/zero; head -c 54 /dev/zero
    printf '\342\004'; head -c 62 /dev/zero
    printf '\334\005'; head -c 82 /dev/zero
} > sys/$G/gpu_metrics
G=devices/pci0000:00/0000:01:00.0
put $G/vendor 0x1002
put $G/device 0xffff
put $G/power/runtime_status suspended
put $G/gpu_busy_percent 99
put $G/hwmon/hwmon7/name amdgpu
put $G/hwmon/hwmon7/temp1_input 99000
ln -s ../.. sys/$G/hwmon/hwmon7/device
ln -s ../../$G/hwmon/hwmon7 sys/class/hwmon/hwmon7
N=devices/pci0000:00/0000:63:00.1
put $N/power/runtime_status suspended
put $N/vbnv "NPU Made Up"

cat > pci.ids <<'IDS'
# A made-up extract in the format of hwdata's pci.ids.
1002  Made Up Devices, Inc. [MUD]
	150d  Something Else
	150e  Strix [Radeon Made Up 880M]
		1002 0001  A subsystem line
1003  Next Vendor
	150e  Wrong Vendor's Device
IDS
