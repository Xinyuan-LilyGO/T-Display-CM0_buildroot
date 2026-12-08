# Camera

A fullscreen LVGL application using libcamera, designed for both fixed-focus
IMX219 modules and IMX219 modules with a supported autofocus lens driver. The
interface automatically switches between portrait and landscape layouts.

## Features

- 1920x1080 live RGB preview with aspect-fit scaling and 270-degree clockwise
  portrait rotation
- Automatic IMX219 selection when multiple cameras are present
- Continuous autofocus and focus trigger when libcamera exposes AF controls
- Manual focus slider using libcamera LensPosition when the VCM exposes it
- Fixed-focus operation when AF controls are not present
- Camera selection through `LIBCAMERA_CAMERA_ID` when needed
- 1920x1080 BMP photos saved under `$HOME/Pictures/Camera`
- Fullscreen Wayland launcher entry
- Portrait and landscape layouts driven by the current display dimensions

Set `LIBCAMERA_CAMERA_ID` to a full camera ID or a unique part of one to prefer
a specific camera. Otherwise the app prefers a camera whose model contains
`imx219`, then falls back to the first camera reported by libcamera.

The Buildroot image must provide the `libcamera` development package and a
pipeline handler/tuning file for the target board. The AF module must expose
the standard libcamera `AfMode` control; the app detects this at runtime, so
the fixed-focus IMX219 does not need a separate build.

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
./build/app_camera -b WAYLAND -f
```

For a resizable development window, omit `-f` and pass a size:

```sh
./build/app_camera -b WAYLAND -W 568 -H 1232
```
