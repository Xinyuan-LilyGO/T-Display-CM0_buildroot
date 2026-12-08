# Battery

A maximized LVGL battery monitor for Linux devices. It reads the board's
`bq25890-charger-0` charger and `bq27220-0` fuel gauge every two seconds.

The interface uses two simple tabs:

- `Charge` shows VBUS, VSYS, VBAT, charge current, charge status, and charge limits.
- `Coulometer` shows capacities, voltage, current, temperature, state of charge,
  state of health, and battery state.

Unavailable properties are shown as `--`. The layout updates its tab bar, row
height, and table width in place when the display orientation changes.

## Build

Load the Buildroot SDK environment, then run from this directory:

```sh
cmake -B build -GNinja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/../../lv_port_linux/cmake/buildroot_cross_compile_setup.cmake" \
  -S .
cmake --build build
```

## Run

The application starts maximized by default, filling the usable area while
keeping the system status bar visible:

```sh
./build/app_battery -b WAYLAND
```

Use `-f` only for true fullscreen testing, or `-w -W 568 -H 1232` for a regular
development window. Use `-R 90` to verify the landscape layout.

## IPK package

See `packaging/ipk/README.md` for package assembly instructions.
