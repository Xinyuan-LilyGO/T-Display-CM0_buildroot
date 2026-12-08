# Keyboard

A full-screen LVGL text area driven by the external `tca8418` keyboard.
The text area receives focus automatically when the application starts.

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
./build/app_keyboard -b WAYLAND
```

Full-screen mode and 270-degree landscape rotation are enabled by default. Use
`-w -W 568 -H 1232` for a regular development window, and pass `-R 0` to test
the portrait orientation.
