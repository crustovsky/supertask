# supertask

Task manager for Linux with the workflow of the Windows one: apps with their
processes nested under them, performance graphs, services. Opens instantly.
Sibling of superfar (github.com/crustovsky/superfar): same stack, same habits.

## Target machine

Arch, Hyprland managed by uwsm, 20 CPUs.

- GPU: AMD Radeon 880M/890M (Strix Point), integrated, driver `amdgpu`,
  `card1`. No Nvidia: the NVML path cannot be tested here
- NPU: AMD XDNA, PCI `1022:17f0`, driver `amdxdna`, `/dev/accel/accel0`.
  `lspci` lists it as a signal processing controller, not an accelerator

## Philosophy

Simplicity and readability over cleverness. Less is more. Every feature must
justify its complexity cost. When two goals conflict, this order decides:

1. Startup speed
2. Correct numbers
3. Low overhead: a task manager must not be the thing using the CPU
4. Features

## Stack

- C++23, CMake + Ninja, warnings as errors with `-DSUPERTASK_WERROR=ON` (dev, CI)
- Qt 6.10 Widgets: Core, Gui, Widgets, DBus, Test. A library linked is a library
  loaded before the first frame; DBus is free because the Wayland platform
  plugin loads it anyway
- Local sockets (Hyprland, single instance) are plain `AF_UNIX`, not QtNetwork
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
7. Single instance: a second launch raises the open window. A Wayland client
   cannot raise itself, so the second launch asks Hyprland to focus the first.

## Window

Pages (Processes, Performance, Services) are chosen from a narrow rail on the
left: icons only, the name in a tooltip, as in the Windows task manager. The
icons are drawn in code in the text colour, so they follow the theme and need
no icon theme. "Tab" below means such a page.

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
2. **systemd units.** A process with no such ancestor, in the same `app.slice`
   unit as an app, belongs to that app: children reparented to systemd. A unit
   decides membership, not what is an app: `uwsm app` also starts daemons
   (sunsetr, D-Bus services) in `app-*` units, and they have no window.
3. **Everything else** is Background (yours) or System (other users), nested
   by parent PID except under a systemd manager.

Desktop files only supply name and icon. Without Hyprland there is no window
list, and XDG app units (`app-*.scope`, `app-*.service`) are the apps.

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
- Signals: open a pidfd, then check the start time, then signal through the
  pidfd. In that order, so a reused PID is never hit
- Priority needs root to raise, so it arrives with admin mode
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
- A process's GPU figure is its busiest engine. The device's is its busiest
  engine too, or the driver's own figure when that is higher: amdgpu's
  `gpu_busy_percent` is the 3D engine alone and misses video work
- Nvidia: NVML gives overall, encode and decode, not 3D apart from compute
- **Never wake a sleeping GPU.** Check `power/runtime_status` before NVML,
  hwmon or the fdinfo of its clients. If suspended, show "Sleeping" and read
  nothing else
- NPU: amdxdna reports memory per client and no working time, so the NPU
  column and graph show memory. Its fdinfo is read while it sleeps: measured,
  that does not wake it

## Services tab

systemd over D-Bus, system and user units: name, description, state, enabled,
main PID, memory. Start, stop, restart, enable, disable. "Go to process" and
"Go to service" link this tab and the tree. System units use polkit: systemd
asks it itself when the call allows a prompt, so unit actions never go through
the helper. The list is read only while the tab shows.

## Admin mode

A button, off at every start. The GUI never runs as root.

- It starts `/usr/lib/supertask/supertask-helper` through `pkexec`: one password
  prompt, from the system's polkit agent
- The password is asked each time the mode is turned on (`auth_admin`, not
  `auth_admin_keep`): off at every start means nothing is remembered
- The helper runs the same collector as root and talks over stdin and stdout.
  It exits when the pipe closes
- It takes a fixed list of requests: sample, signal, set priority.
  It validates every field and never runs a command or opens a path it is sent.
  Anything else makes it exit; it does not guess
- `SUPERTASK_HELPER=<path>` runs a helper as the user, without `pkexec`: for
  tests only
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
- Comments in the ini start with `;`. QSettings reads a `#` line as a key

A theme is a small table of named colours applied as a QPalette plus graph
colours. No colour literals outside that table.

## Architecture

```
src/core/      QtCore only: collectors, snapshot, app grouping, history
src/app/       Widgets: window, process tree, graphs, services
src/helper/    root helper: core plus the request loop
tests/         QtTest, with fixtures/ holding made-up /proc and /sys trees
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
- Every parser has a fixture test, including malformed and truncated input.
  Fixtures are made up (`tools/mkfixtures.sh`), never saved from a real
  machine: a real `/proc` carries its owner's command lines
- Check numbers against a known tool (`top`, `free`, `ss`, `nvidia-smi`) and
  note the comparison in the commit
- What was not tested on real hardware is said so in the commit
- Commit messages carry the rationale. This file holds rules, not history; keep
  it under 350 lines
- No em dashes in code, comments, docs or commits

## CI and releases

As in superfar. CI builds on Arch with warnings as errors and runs the
tests and `tools/smoke.sh`, the same again under ASan and UBSan,
`tools/tidy.sh` (a finding is fixed, or marked NOLINT with its reason), and
the package. A release goes through `tools/release.sh`: version bump by pull
request, tag on main, then the tarball's checksum into the PKGBUILD.
`tools/mkpkg.sh` builds the pacman package from the checkout.
