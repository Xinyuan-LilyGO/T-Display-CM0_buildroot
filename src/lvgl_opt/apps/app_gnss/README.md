# GNSS

An LVGL GNSS dashboard for a modem connected over UART. It keeps the reference
implementation's `/dev/ttyACM0` transport, 115200 baud configuration, Nordic
GNSS AT command sequence, and `#XGPS` parsing while moving serial work off the
UI thread.

The app fills the Wayland client area and defaults to a maximized window, not
exclusive fullscreen mode, so the compositor's system status bar remains
visible. The layout switches between a single-column portrait view and a
two-column landscape view, including when the display size changes at runtime.

## Build

Load the Buildroot SDK environment, then run from this directory:

```sh
cmake -B build -GNinja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/../../lv_port_linux/cmake/buildroot_cross_compile_setup.cmake" \
  -S .
cmake --build build
```

## Run

```sh
./build/app_gnss -b WAYLAND
```

Override the UART path when needed:

```sh
GNSS_UART_DEVICE=/dev/ttyUSB0 ./build/app_gnss -b WAYLAND -m
```

For a hardware-free UI preview, set `GNSS_DEMO=1`. Fixed-size portrait and
landscape test windows can be launched with `-W 568 -H 1232` and
`-W 1232 -H 568` respectively.
