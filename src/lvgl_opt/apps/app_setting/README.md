# Settings

A maximized LVGL settings application for Linux devices. The interface uses
a single-column portrait layout and a two-column landscape layout.
Shut down is the last row, below About in the System group in both orientations. Both
landscape home-page columns support vertical scrolling when their content exceeds
the window height.
Landscape uses a compact horizontal device card sized to its text, a 60-pixel
header, and 64-pixel home-page rows to reduce empty space on short displays.
The startup completion notice is hidden. Successful operation notices disappear
after three seconds and release their layout space; progress and errors remain
visible. Dismissing a notice does not rebuild controls or close a password dialog.

Features:

- Wi-Fi power, scanning, security-aware connections, and fresh DHCP assignment
- Bluetooth power, live discovery/name updates, pairing, trust, and connection
- About page with model, hostname, architecture, OS, kernel, LVGL, and wired MAC
- Touchscreen and external keyboard password input
- One-tap system shutdown from the System group
- Screen brightness slider backed by `/sys/class/backlight/rm69a10-backlight`

The Screen brightness row reads `brightness` and `max_brightness` when the page
is rendered. Dragging its slider writes the selected value immediately, with the
range clamped to the kernel reported maximum. If the backlight device is missing,
the row shows `Unavailable` and the slider is disabled.

The Power off button requests shutdown immediately without a confirmation dialog.
On systemd devices it runs `systemctl --no-ask-password --no-block poweroff`;
other init systems use `poweroff` without force options. The application must have
permission to shut down the device (the target Buildroot image runs as root).
Repeated taps are ignored while shutdown is pending. An active Bluetooth scan is
cancelled first; other backend operations finish before the queued shutdown runs.
A rejected request displays an error and allows retrying.

About shows the Ethernet interface name and its current MAC address, refreshed
whenever the page is opened. Detection supports names such as `eth0`, `enx...`,
and `enu1u1` without requiring a cable or an assigned IP address. Wi-Fi and
virtual interfaces are excluded. If multiple physical Ethernet interfaces exist,
the first by interface name is displayed; missing hardware shows `Not detected`.

Wi-Fi uses the Buildroot `wpa_supplicant` and `wpa_cli` tools when available.
The application controls the wireless interface through `ip link`, with
`ifconfig` as a fallback. On desktop systems without `wpa_cli`, it falls back
to `nmcli`. An existing wpa_supplicant scan is reused when `wpa_cli scan`
reports `FAIL-BUSY`, and results are collected until the network list
stabilizes. A network is shown as connected only when wpa_supplicant reports
`wpa_state=COMPLETED`. Before DHCP, any old IPv4 address is cleared so a
stale lease cannot be mistaken for a successful connection. Open, OWE, WEP,
WPA-PSK, WPA3-SAE, and WPA2/WPA3 transition networks are supported.
Enterprise EAP networks are identified but require external configuration.
Bluetooth uses the BlueZ `bluetoothctl` command and reads the
`org.bluez.Adapter1.Powered` D-Bus property through `busctl` when available.
Bluetooth power changes use a direct D-Bus update and are verified through that
property. A failed D-Bus write can fall back to `bluetoothctl`. An existing
adapter is used immediately; only a missing adapter triggers a service start.
Power changes never restart the Bluetooth service or automatically start a scan.
Opening the Bluetooth page does not start a scan either; use its Scan button.
Discovery prefers BlueZ `Name` events, rejects address-like aliases,
and lists named devices before anonymous advertisements. The application
keeps one `bluetoothctl` session open during discovery and records both
addresses and names from its events, including later Name/Alias updates.
Startup cache announcements before "Discovery started" are excluded. Only devices
seen during the current scan are listed, with currently connected devices kept
visible even when they produce no new scan event.
Bluetooth discovery runs for four seconds after confirmation and returns at most
eight devices. Results and delayed names appear during discovery, without waiting
for completion. Only the list is refreshed, so incoming events do not recreate
the power, Stop, or Back controls. There are no fixed startup/shutdown sleeps or
per-device shell queries. A single `devices Connected` command in the same session
keeps connected devices visible. Cached names may label a current observation,
but a cached address alone never adds a nearby device. Devices that do not report
a name can still appear as unnamed. BlueZ 5.86 supports this interactive command
stream without requiring a terminal or a new library dependency.
The complete scan has an eight-second deadline; missing discovery confirmation
fails within about 2.5 seconds of starting the session. Bluetooth power operations
have a six-second deadline. Process cleanup can add a short delay. Stop scan
cancels the session and retains devices already found; returning to the main
settings page also cancels an active Bluetooth scan.
Navigation and the shutdown button remain available during Bluetooth scans.
Changing a Wi-Fi or Bluetooth power switch cancels the scan, then applies the
requested power state after scan cleanup. Opening Wi-Fi or About also cancels
the Bluetooth scan; an empty Wi-Fi page scans after cancellation completes.
Bluetooth and Wi-Fi list rows accept taps across the icon, text, and empty
parts of the row.
The optional `rfkill` tool can unblock an inactive Bluetooth adapter.

The target must start wpa_supplicant, D-Bus, and Bluetooth services and allow
the current user to manage network and Bluetooth devices. Set `WIFI_INTERFACE`
when the wireless interface is not `wlan0`. Wi-Fi connections use `udhcpc`
when an IPv4 address is not supplied by another network service.

## Build

Backend parser, live-session, timeout, and cancellation checks can run on Ubuntu
without Bluetooth hardware. Session tests use a local shell mock, not the real
Bluetooth service:

~~~sh
cc -std=gnu99 -Wall -Wextra -pthread tests/backend_control_test.c -o /tmp/app-setting-backend-test
/tmp/app-setting-backend-test
~~~

Shutdown command selection and failure reporting can be checked with isolated
mock commands. This test does not invoke the machine's real shutdown tools:

~~~sh
cc -std=gnu99 -Wall -Wextra -pthread tests/shutdown_test.c -o /tmp/app-setting-shutdown-test
/tmp/app-setting-shutdown-test
~~~

The recommended Ubuntu build command is:

```sh
bash build-ubuntu.sh /absolute/path/to/arm-buildroot-linux-gnueabihf_sdk-buildroot
```

The script rebuilds `lv_port_linux` and this application with the Buildroot
SDK, then copies the fresh ARM executable into the IPK package directory.

## Run

Maximized mode is enabled by default and keeps the Wayland status bar visible:

```sh
./build/app_setting -b WAYLAND
```

For desktop testing, add `-w -W 568 -H 1232`. Use `-R 90` to verify the
landscape layout after rotation. Use `-f` only for true fullscreen mode.
When the Wi-Fi password dialog is open, an external keyboard can type directly
into the focused field. Enter submits the password and Escape closes the dialog.

## IPK package

See `packaging/ipk/README.md` for package assembly instructions.

## Window modes

The application starts maximized by default. On Wayland this fills the usable
screen area while keeping the system status bar visible. Use `-f` only when
true fullscreen output is required, or `-w` for a regular window.
