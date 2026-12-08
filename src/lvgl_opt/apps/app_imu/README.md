# IMU Monitor

An LVGL dashboard for Linux IIO accelerometer and gyroscope data. It reads the
same sysfs attributes as the supplied reference implementation:

- `in_accel_{x,y,z}_raw`
- `in_anglvel_{x,y,z}_raw`
- per-axis or shared `scale` and `offset` attributes

When the IIO device is unavailable, the app enters a clearly marked demo mode
so the interface can still be previewed. Use the refresh button to reconnect.

## Build

Load the Buildroot SDK environment, then run from this directory:

```sh
cmake -B build -GNinja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/../../lv_port_linux/cmake/buildroot_cross_compile_setup.cmake" \
  -S .
cmake --build build
```

## Run

Portrait:

```sh
./build/app_imu -b WAYLAND -W 568 -H 1232
```

Landscape:

```sh
./build/app_imu -b WAYLAND -W 1232 -H 568
```

The UI selects a single-column portrait layout or a compact two-column
landscape layout from the screen size after rotation is applied. The
implementation stays with LVGL's standard objects, labels, buttons, bars,
charts, and flex layout APIs to keep future LVGL upgrades localized.

The default device is `/sys/bus/iio/devices/iio:device0`. Override it when the
IMU is registered under another index:

```sh
IMU_IIO_DEVICE=/sys/bus/iio/devices/iio:device1 \
  ./build/app_imu -b WAYLAND -W 568 -H 1232
```

Install `app_imu` in `PATH` and `app-imu.desktop` under
`/usr/share/applications` to show it in the launcher.
