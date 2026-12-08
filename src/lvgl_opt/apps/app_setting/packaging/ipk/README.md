# Settings IPK package directory

After cross-compiling on Ubuntu, copy the ARM executable into the package tree:

```sh
install -D -m 0755 ../../build/app_setting app-setting/usr/bin/app_setting
chmod 0755 app-setting/CONTROL/postinst app-setting/CONTROL/postrm
```

Set `Architecture` in `app-setting/CONTROL/control` to an architecture accepted
by `opkg print-architecture` on the target. It defaults to `arm`.

Build the package with an installed `opkg-build`:

```sh
mkdir -p dist
fakeroot opkg-build app-setting dist
```

The package installs the executable, maximized launcher entry, and 256x256 PNG
icon under `/usr`. Wi-Fi and Bluetooth tools are supplied by the target Buildroot
root filesystem, so no opkg dependencies are declared. The image must include:

- `wpa_supplicant` and `wpa_cli`
- `ip` or `ifconfig`
- `udhcpc` or another DHCP service managing the Wi-Fi interface
- D-Bus, `busctl`, `bluetoothd`, and `bluetoothctl`

`rfkill` is recommended so the application can recover a blocked Bluetooth
adapter.

If the wireless interface is not `wlan0`, set `WIFI_INTERFACE` in the launcher
environment before starting the application.

The recommended build path is
`../../build-ubuntu.sh <sdk-directory>`. It rebuilds the application and
copies the fresh executable into `usr/bin` before `opkg-build`, so an older
binary cannot remain in the package by accident.
