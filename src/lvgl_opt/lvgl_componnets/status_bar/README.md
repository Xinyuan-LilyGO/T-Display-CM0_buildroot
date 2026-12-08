# LVGL Weston status bar

This program is both an LVGL application and the privileged helper client for
Weston's `desktop-shell`. It creates a real panel surface, so maximized desktop
applications use the area below the bar.

## Build

Configure and build `lv_port_linux` first so that its generated LVGL
configuration and Wayland protocol files are available. Then build the status
bar with the same Buildroot SDK:

```sh
cmake -S . -B build -GNinja \
  -DCMAKE_TOOLCHAIN_FILE=../../lv_port_linux/cmake/buildroot_cross_compile_setup.cmake
cmake --build build -- -j"$(nproc)"
```

Install `build/lvgl_status_bar` as `/usr/bin/lvgl_status_bar`. Merge
`weston.ini.fragment` into `/etc/xdg/weston/weston.ini`. The `client=` entry is
required: Weston only grants the private desktop-shell protocol to the helper
client that it starts.

Do not launch the binary manually from a terminal while Weston is already
running. Weston will reject a normal client that tries to bind this privileged
protocol.

Do not run the normal `weston-desktop-shell` helper at the same time. This
program replaces it. Start the launcher separately after Weston is ready.

The defaults are 568 pixels wide and 40 pixels high. Weston supplies the real
output width during startup. Optional environment variables:

```text
STATUS_BAR_WIFI_IFACE=wlan0
STATUS_BAR_BATTERY=BAT0
```

`STATUS_BAR_BATTERY` is a directory name below `/sys/class/power_supply`.
Without it, the first power supply whose type is `Battery` is used.

Applications should request maximized windows rather than fullscreen windows.
A true fullscreen surface is allowed to cover the desktop panel.
