# supertask

Task manager for Linux with the workflow of the Windows one: apps with their
processes nested under them, performance graphs, services. Opens instantly.
Sibling of superfar (github.com/crustovsky/superfar): same stack, same habits.

## First task, before any code

Ask the user to run this and paste the output. The GPU and NPU work depends on
it. Record the hardware under "Target machine", then start milestone 1.

```bash
lspci -k | grep -EA3 'VGA|3D|Display|accelerators'; ls /dev/accel 2>/dev/null
```

### Target machine

Arch, Hyprland managed by uwsm. GPU and NPU: not known yet.

## Philosophy

Simplicity and readability over cleverness. Less is more. Every feature must
justify its complexity cost. When two goals conflict, this order decides:

1. Startup speed
2. Correct numbers
3. Low overhead: a task manager must not be the thing using the CPU
4. Features

## Stack

- C++23, CMake + Ninja, warnings as errors with `-DSUPERTASK_WERROR=ON` (dev, CI)
- Qt 6 Widgets: Core, Gui, Widgets, DBus, Network (local socket only), Test
- Kernel data straight from `/proc`, `/sys` and netlink
- NVML through `dlopen`, only on Nvidia and only when GPU data is first needed

Why Widgets and not Qt Quick: a prototype with the same 440-row tree, Qt 6.4
under Xvfb with software GL. Compare the ratio, not the
absolute numbers.

| to first frame            | time   | anonymous memory |
|---------------------------|--------|------------------|
| Widgets                   | 61 ms  | 4 MB             |
| Qt Quick, software render | 80 ms  | 11 MB            |
| Qt Quick, OpenGL          | 188 ms | 54 to 65 MB      |

Widgets also paint on the CPU, so opening the window needs no GPU context and
cannot wake a sleeping dGPU.

Never: QML, KDE Frameworks, Qt Charts, GTK, WebEngine, Boost, telemetry.
Anything new needs a one-line justification in the commit that adds it.

## Startup rules

1. Show the window first. Nothing that can block runs before the first paint.
2. The UI thread never reads `/proc`, `/sys`, D-Bus or NVML. A worker thread
   samples and hands over a finished snapshot.
3. No external commands (`lscpu`, `udevadm`, `ps`). Read the source directly.
4. Only the Processes tab is built at start. Others are built when opened.
5. App names and icons arrive after the process rows.
6. The first sample has no rates. Show rows at once with blank CPU cells and
   take the second sample about 250 ms later.
7. Single instance: a second launch raises the open window.

## Processes tab

Columns: Name, PID, CPU, Memory, Disk, Network, GPU. Optional: User, Status,
NPU, Priority, Command line.

### What counts as an app

Matching process names to `.desktop` files misses apps, which is why other
Linux tools list too few. As on Windows, an app is something with a window:

1. **Windows.** Hyprland's IPC socket (`j/clients`) gives a PID and class for
   each window. A process that owns a window is an app. A process belongs to
   its nearest ancestor that is one, so a GUI app started from a terminal is
   its own app, not part of the terminal.
2. **systemd units.** Processes left over in an `app-*.scope` or `app-*.service`
   unit belong to that unit's app. `uwsm app` makes one per launch. This also
   covers tray apps and children reparented to systemd.
3. **Everything else** is Background (yours) or System (other users).

Desktop files only supply name and icon. Without Hyprland, step 1 is skipped.

### Tree

- Groups: Apps, Background, System. Under an app, processes nest by parent PID
- Collapsed rows show the total of their children, expanded rows their own
- Sorting uses the total. Children sort only within their parent
- A filter keeps the ancestors of each match visible
- Kernel threads are hidden, with a toggle
- Holding Ctrl pauses updates
- **Refresh in place.** Diff each snapshot against the model by (PID, start
  time) and emit row changes, never a reset. Selection, scroll position and
  expanded rows survive every refresh and re-sort

### Numbers

- **CPU:** 100% is the whole machine, all cores busy. Never above 100%
- **Memory:** private resident memory (resident minus shared from
  `/proc/<pid>/statm`), so app totals do not count shared pages twice. The
  machine total is MemTotal minus MemAvailable
- **Disk:** `read_bytes` and `write_bytes` from `/proc/<pid>/io`
- **Network:** TCP bytes per socket from `INET_DIAG` (`tcp_info`), mapped to
  processes through socket inodes. UDP, so QUIC and HTTP/3, is not counted, and
  very short connections can be missed. The column header tooltip says so.
  eBPF would fix both but needs root: later, in admin mode only
- **GPU:** see the GPU section
- A value that cannot be read is blank, never 0

### Actions

Split button, also on the right-click menu:

- **End task** (default): SIGTERM. On an app, every process in it
- Dropdown: **Force kill** (SIGKILL), **End process tree**, **Suspend**,
  **Resume**, **Priority**
- If End task has not worked after 5 s, an in-window bar offers Force kill
- Signals go through a pidfd after checking the start time, so a reused PID is
  never hit
- PID 1, the compositor and the user's systemd need an extra confirmation

## Performance tab

A list on the left with small graphs, the selected device large on the right.

- **CPU:** total or a grid of cores, frequency, load, uptime, temperature
- **Memory:** used, cached, available, swap, zram
- **Disk:** per drive: active time, read, write, temperature
- **Network:** per interface: send, receive, link speed
- **GPU:** one graph per engine, VRAM, power, temperature
- **NPU:** usage and memory where the driver has them; hidden without an NPU

Temperatures come from hwmon (NVML for Nvidia).

### GPU

- AMD and Intel: per-engine time from `drm-*` keys in `/proc/<pid>/fdinfo`,
  counted once per `drm-client-id`. Without admin mode only the user's own
  processes are readable
- Nvidia: NVML gives overall, encode and decode, not 3D apart from compute
- **Never wake a sleeping GPU.** Check `power/runtime_status` before NVML or
  hwmon. If suspended, show "Sleeping" and read nothing else

## Services tab

systemd over D-Bus, system and user units: name, description, state, enabled,
main PID, memory. Start, stop, restart, enable, disable. "Go to process" and
"Go to service" link this tab and the tree. System units use polkit.

## Admin mode

A button, off at every start. The GUI never runs as root.

- It starts `/usr/lib/supertask/supertask-helper` through `pkexec`: one password
  prompt, from the system's polkit agent
- The helper runs the same collector as root and talks over stdin and stdout.
  It exits when the pipe closes
- It takes a fixed list of requests: sample, signal, set priority, unit action.
  It validates every field and never runs a command or opens a path it is sent
- It adds disk, network, GPU and path details for all processes, and actions on
  them
- Turning it on keeps the tab, selection and scroll position. The window shows
  clearly that it is on
- No polkit agent: say so in the window and name `hyprpolkitagent`

## Config

`~/.config/supertask/supertask.ini` is the user's: written with defaults on
first run, then never rewritten. `~/.local/state/supertask/state.ini` holds what
the app saves itself: window size, columns, sort, last tab, toggles.

- `[general]` `refresh=1000` (ms)
- `[theme]` `name=catppuccin-mocha` (default) or `system` (platform theme)
- `[colors]` overrides single colours of the theme

A theme is a small table of named colours applied as a QPalette plus graph
colours. No colour literals outside that table.

## Architecture

```
src/core/      QtCore only: collectors, snapshot, app grouping, history
src/app/       Widgets: window, process tree, graphs, services
src/helper/    root helper: core plus the request loop
tests/         QtTest, with fixtures/ holding saved /proc and /sys trees
```

- Collectors turn text or bytes into plain structs and take their root path as
  an argument, so tests run them against fixtures
- A snapshot is immutable: the worker builds it, the UI reads it
- No QObject or QStandardItem per row
- Only what is visible is collected: per-process network, GPU and disk are read
  only while their column is shown or a graph needs them
- When the window is hidden or suspended, sampling stops
- One toplevel window. Confirmations and errors are in-window bars
- Files stay under about 600 lines

## Performance budget

Release build, warm cache, about 400 processes, on the target machine:

| measure                             | gate         |
|-------------------------------------|--------------|
| first frame                         | < 80 ms      |
| process rows visible                | < 120 ms     |
| one process sample                  | < 20 ms      |
| own CPU at 1 s refresh              | < 1% of total|
| own CPU while hidden                | 0            |
| anonymous memory after 10 minutes   | < 25 MB      |

These are targets, not measurements. `tools/bench.sh` measures them. A
milestone is not done while it misses a gate.

## Milestones

1. **Processes:** window, tree, app grouping, filter, sorting, CPU, memory and
   disk columns, End task button, theme, config, bench
2. **Performance:** CPU, memory, disk, network graphs, temperatures
3. **Admin mode:** helper, polkit policy, PKGBUILD that installs both
4. **Services**
5. **Per-process network**
6. **GPU and NPU:** for the hardware recorded above

## Non-goals

Startup apps (Services covers them), usage history, plugins, Windows or macOS.
Distros without systemd: later, untested for now. Keep systemd code in its own
files so that stays possible.

## Conventions

- Errors are returned, not thrown. A process that vanishes mid-read is normal,
  not an error
- Every parser has a fixture test, including malformed and truncated input
- Check numbers against a known tool (`top`, `free`, `ss`, `nvidia-smi`) and
  note the comparison in the commit
- What was not tested on real hardware is said so in the commit
- Commit messages carry the rationale. This file holds rules, not history; keep
  it under 350 lines
- No em dashes in code, comments, docs or commits
