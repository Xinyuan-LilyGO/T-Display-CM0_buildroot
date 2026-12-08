# App Template

A small LVGL application with a counter, reset action, status feedback, and a
live-updates switch. It uses the same Buildroot SDK and Wayland backend as the
launcher.

## Build

Load the Buildroot SDK environment first, then run from this directory:

```sh
cmake -B build -GNinja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/../../lv_port_linux/cmake/buildroot_cross_compile_setup.cmake" \
  -S .
cmake --build build
```

## Run

```sh
./build/app_template -b WAYLAND
```

The app requests its maximized state before the first Wayland surface configure,
so it opens in the compositor work area while keeping the system status bar
visible. It automatically uses a stacked layout in portrait and a split layout
in landscape, including after the window is resized or rotated.

Use `-w` for a normal resizable window or `-f` for exclusive fullscreen. The
exclusive fullscreen option can cover compositor panels and is not the default.

For fixed-size previews:

```sh
./build/app_template -b WAYLAND -w -W 568 -H 1232
./build/app_template -b WAYLAND -w -W 1232 -H 568
```

Install `app_template` in `PATH` and `app-template.desktop` under
`/usr/share/applications` to make it appear in the launcher.

## IPK package

The package tree follows the other launcher apps. See
[`packaging/ipk/README.md`](packaging/ipk/README.md) for the copy and
`opkg-build` commands.
