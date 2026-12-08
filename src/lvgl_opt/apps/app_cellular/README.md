# Cellular

An LVGL SIM card reader for the phone shell. The app reads the modem over a
serial AT-command interface without blocking the UI and presents SIM, modem,
network, and signal information.

## Hardware

The default serial device is `/dev/ttyACM0` at 115200 baud. Set
`CELLULAR_UART_DEVICE` to use a different device.

The reader uses these commands:

- `AT+CPIN?` for SIM readiness
- `AT%XICCID` with an `AT+CCID` fallback for ICCID
- `AT+CIMI` for IMSI
- `AT+CGSN` for IMEI
- `AT+CGMR` for modem firmware
- `AT+COPS?` for the operator
- `AT+CEREG?` for network registration
- `AT+CSQ` for signal strength

## Build

Load the Buildroot SDK environment, then run from this directory:

```sh
cmake -B build -GNinja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/../../lv_port_linux/cmake/buildroot_cross_compile_setup.cmake" \
  -S .
cmake --build build
```

Or use the same one-command flow as the music app:

```sh
bash build-ubuntu.sh /absolute/path/to/arm-buildroot-linux-gnueabihf_sdk-buildroot
```

## Run

The app starts maximized so the compositor keeps the system status bar visible.
It automatically switches between a single-column portrait layout and a
two-column landscape layout.

```sh
./build/app_cellular -b WAYLAND
```

Use `-w` for a normal window or `-f` for exclusive fullscreen. The exclusive
fullscreen option can cover compositor panels and is not the default.
