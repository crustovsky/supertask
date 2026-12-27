# supertask

A task manager for Linux in the Windows Task Manager mould, at the weight
of `top`: apps with their processes nested under them, performance
graphs, services. It opens before you have let go of the key.

> I don't know which process you are. I don't know what you want. If
> you are looking for memory, I can tell you I don't have any left. But
> what I do have is a very particular set of signals.
>
> If you exit now, that will be the end of it. If you don't, I will look
> for you, I will find you, and I will `SIGKILL` you.

![Performance, with a graph per core](docs/screenshots/performance.png)

[Install](#install) · [What it shows](#what-it-shows) ·
[Admin mode](#admin-mode) · [Config](#config) ·
[Building](#building-from-source) · [Status](#status-and-limits)

## Why

Linux task managers list processes, or they list "applications" by
matching process names against desktop files and miss half of them.
supertask does what Windows does: an app is something with a window, and
everything it started sits under it. One row, one total, one End task.

It is a sibling of [superfar](https://github.com/crustovsky/superfar):
the same stack (C++ and Qt Widgets, nothing else), the same habits.

## Install

On Arch, from a clone:

```sh
tools/mkpkg.sh
sudo pacman -U packaging/aur/supertask-*.pkg.tar.zst
```

Anywhere else, [build it from source](#building-from-source). It needs
Qt 6.10 or newer and a kernel with `/proc`; nothing else is required.

| Optional | Used for |
|---|---|
| Hyprland | knowing which processes own a window. Without it, apps are the XDG app units systemd knows |
| systemd | grouping, and the Services page |
| polkit and an agent (`hyprpolkitagent`) | admin mode, and actions on system services |
| hwdata | the model name of the GPU |

## What it shows

**Processes.** Apps, Background and System. Under an app, its processes
nest by parent. A collapsed row shows the total of what is under it.
Columns: CPU, memory, disk, network and GPU, with user, status, NPU,
priority and command line a right-click on the header away. Type to
filter. Hold Ctrl to pause. End task on an app ends every process in it;
Force kill, End process tree, Suspend, Resume and Priority are in the
menu beside it.

![Apps with their processes, and what each one uses](docs/screenshots/processes.png)

**Performance.** CPU (whole or per core), memory, each drive, each
network interface, each GPU with one graph per engine, the NPU, and the
temperature of every sensor over the last minute.

**Services.** systemd's services, the system's and yours: start, stop,
restart, enable, disable. "Go to process" and "Go to service" jump
between this page and the tree.

What the numbers mean:

- **CPU:** 100% is the whole machine, every core busy
- **Memory:** private memory, so an app's total does not count shared
  pages twice
- **Network:** TCP only. QUIC and HTTP/3 travel over UDP and are not
  counted
- **GPU:** the busiest engine of the process. AMD and Intel
- A value that cannot be read is blank, never 0

## Admin mode

Without it you see everything and can act on what is yours. The shield
at the bottom of the rail asks for your password and starts a small
helper as root, which adds disk, network and GPU figures for other
users' processes and lets you end them. The window itself never runs as
root, and the mode is off again at every start.

## Config

`~/.config/supertask/supertask.ini` is written with its defaults on the
first run and is yours from then on:

```ini
[general]
refresh=1000

[theme]
; catppuccin-mocha, or system for your platform theme
name=catppuccin-mocha

[font]
; the font of the whole window; without them, your platform's
;family="Iosevka"
;size=10

[colors]
; any single colour of the theme, by name
;highlight="#f5c2e7"
```

Window size, columns, sorting and the last page are remembered in
`~/.local/state/supertask/state.ini`.

## Building from source

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build
sudo cmake --install build --prefix /usr
```

Admin mode needs the `/usr` prefix: polkit starts the helper by the one
path its policy names. Under any other prefix everything else works.

`tools/bench.sh` measures startup and overhead, `tools/smoke.sh` runs
the built app headless through every page.

## Status and limits

Young: version 0.1, written on and for one machine (Arch, Hyprland, an
AMD laptop with an integrated GPU and an NPU).

- Nvidia GPUs are listed by name and nothing more
- An Intel GPU should work and has not been tried
- Without Hyprland the app list is shorter: only what was started as an
  XDG app unit counts as an app
- Distros without systemd are untested
- UDP traffic is not counted per process

MIT licence.
