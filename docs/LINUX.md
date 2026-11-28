# Nico VC2 on Linux

The Linux build is not tested by the project's author. It was checked on a clean Ubuntu 24.04 (x86_64): it
builds, opens the menu and starts a stage. It builds on Ubuntu 22.04 too, with a newer CMake (below).

## Build

You need a GPU with a Vulkan 1.3 driver, Python 3.10 or later, a C++20 compiler (g++ 11 or later, or clang), CMake 3.27 or
later, Ninja, and the development files SDL3 needs for the window, the sound and the gamepads. On Debian or Ubuntu
(24.04 or later):

```sh
sudo apt install g++ cmake ninja-build python3 pkg-config \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxfixes-dev libxtst-dev \
    libxkbcommon-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev \
    libpulse-dev libpipewire-0.3-dev libasound2-dev libudev-dev libdbus-1-dev libvulkan1
```

Ubuntu 22.04's CMake (3.22) is too old: the same packages, then `pip install cmake` (or CMake from cmake.org).

On Arch: `sudo pacman -S --needed gcc cmake ninja python pkgconf libx11 libxext libxrandr libxcursor libxi libxss
libxkbcommon wayland wayland-protocols libdecor libpulse pipewire alsa-lib systemd-libs dbus vulkan-icd-loader`.

Without the X11 or Wayland files the build stops while configuring SDL3 (`SDL could not find X11 or Wayland
development libraries`).

1. Put `vcop2.zip` in the folder and extract it: `python3 tools/romtool.py vcop2.zip data`.
2. Build: `bash tools/build.sh`. The first time it downloads SDL3 (built into the program) and takes a few minutes.
3. Play: `./build/cmake/VirtuaCop2`, from the folder.

The settings are kept in `build/cmake/settings.ini` (next to the program) and the records in `vcop2.nv` (next to
`data/`).
