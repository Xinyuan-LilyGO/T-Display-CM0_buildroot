# network

`app_network` is an LVGL diagnostic app for checking a Linux wired network
port. It discovers physical Ethernet interfaces and refreshes their status
every two seconds.

The app shows link state, MAC, IPv4, subnet mask, default gateway, speed,
duplex and RX/TX byte counters, refreshed every two seconds.

The board's **systemd-networkd owns all addresses, DHCP, routes and DNS**.
The app never starts `udhcpc`, flushes addresses/routes, or stops networkd.
Wi-Fi remains managed by its existing `20-wlan.network` configuration.

On launch, cable reconnection, or **Test again**:

1. Wait up to 10 seconds for a system DHCP lease on `enu1u1`. Confirm the
   networkd runtime lease address exists on that interface. Show **DHCP OK**
   for an active lease, including a pre-existing lease; this is not proof of a
   fresh DHCP exchange or Internet access.
2. If no lease is observed, check that networkd has provided the PC-test
   fallback address `192.168.4.10/24`, then ping `192.168.4.101` through `enu1u1`.
3. Show **PC PASS** only for an actual reply; otherwise report the failure.
   Having a static address alone never produces a pass.

Install the supplied networkd drop-in alongside your existing configuration:

```sh
mkdir -p /etc/systemd/network/10-enu1u1.network.d
install -m 0644 config/90-app-network-pc.conf \
    /etc/systemd/network/10-enu1u1.network.d/90-app-network-pc.conf
networkctl reload
networkctl reconfigure enu1u1
```

The IPK includes this drop-in and reloads/reconfigures the wired interface on
installation. CMake installation also installs it (reload networkd manually).
It adds only an `[Address]` section. Keep the original `DHCP=yes` and
`RouteMetric=100` in `10-enu1u1.network`; keep Wi-Fi's metric 600 as-is.
If your base `.network` filename differs, use its name for the `.network.d`
directory. The app does not silently install or edit system configuration.

The fallback is a secondary address maintained by networkd, including while
DHCP is active or the app is closed. On a router connection, both the DHCP
address and `192.168.4.10` can exist; the UI prefers the DHCP address. No default
gateway or DNS is added by the fallback. Reserve `192.168.4.10` to avoid a
conflict if the router also uses the 192.168.4.0/24 subnet.

On the PC set wired IPv4 to `192.168.4.101/24` and allow ICMP echo requests.
No gateway or DNS is needed for the direct link. DHCP absence alone cannot
identify a PC cable; the ping tests that hypothesis. DHCP continues running
in networkd even during the PC test, and a later active lease updates the UI.

Optional overrides:

```sh
APP_NETWORK_INTERFACE=enu1u1 \
APP_NETWORK_STATIC_ADDRESS=192.168.4.10/24 \
APP_NETWORK_PC_ADDRESS=192.168.4.101 \
./build/app_network -b WAYLAND
```

The static-address setting is now the expected fallback address, not an
instruction to modify the interface; change the networkd drop-in too if you
change it. `APP_NETWORK_USE_DHCP` and `APP_NETWORK_STATIC_GATEWAY` are unused.
The app needs `systemctl`, access to `/run/systemd/netif/leases`, and `ping`
supporting `-I`, `-c`, `-W`, `-w`. Lease-file format compatibility must be
verified on the target systemd version. Missing service, lease visibility or
fallback configuration must not be interpreted as proof of a faulty cable.

Tests run in a background process and are cancelled on cable removal or normal
app exit. The overall deadline is 60 seconds. Completed ping results describe
that test, not continuous reachability monitoring. Normal exit does not remove
the networkd-managed fallback or interrupt system DHCP renewal.

The UI switches between a vertically scrolling portrait layout and a split
landscape layout. The same interface data and test action are available in
both orientations.
Window resizing uses `LV_EVENT_SIZE_CHANGED` to rebuild the layout immediately
with the existing snapshot. The two-second timer only refreshes network status;
rotation does not start another network test.

## Build

From this directory, with the Buildroot SDK environment loaded:

```sh
cmake -B build -GNinja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/../../lv_port_linux/cmake/buildroot_cross_compile_setup.cmake" \
  -S .
cmake --build build
```

## Run

```sh
./build/app_network -b WAYLAND
```

The app starts maximized. Use `-w -W 568 -H 1232` for a portrait preview or
`-w -W 1232 -H 568` for a landscape preview.

## IPK package

The package layout under `packaging/ipk` follows the other phone apps. After
cross-compiling, place the executable at
`packaging/ipk/app-network/usr/bin/app_network`, then follow the packaging
instructions in `packaging/ipk/README.md`.

## PC throughput test

Enable `BR2_PACKAGE_IPERF3=y` in Buildroot. On the PC (`192.168.4.101/24`),
run `iperf3 -s` and allow TCP port 5201 through its firewall. After the port
check reports **PC PASS**, upload/download testing starts automatically once.
Press **Speed test** to retry manually. **Test again** runs the port check anew
and automatically starts speed testing if it passes. Cancellation, failure or
completion does not trigger an automatic repeat. DHCP OK disables speed testing;
other port states also disable it. If PC PASS is lost during a speed test, the
test stops. Upload means board -> PC; download means
PC -> board. Each direction runs for 5 seconds, using the final TCP receiver
throughput in decimal Mbps. A completed upload is retained if download fails.
These measurements are separate from DHCP OK / PC PASS; they do not set a
manufacturing pass threshold or measure Internet speed.

The test uses `APP_NETWORK_INTERFACE` (default `enu1u1`) and
`APP_NETWORK_PC_ADDRESS` (default `192.168.4.101`). It binds both the source
address and device, and prefers an address on the PC subnet when the DHCP and
static addresses coexist. The board's iperf3 must support `--bind-dev` and
`--connect-timeout`; device binding may require root/CAP_NET_RAW. No additional
JSON library package is needed: compilation uses the repository's RapidJSON
headers. The app does not configure or restart the interface for speed tests.

Use **Cancel speed test** to stop; disconnection, application exit, or a
25-second per-direction deadline also stops the child process. Missing iperf3,
server errors and invalid output are reported in the speed panel. The PC
server must remain running for both directions (do not use `iperf3 -s -1`).

## Backend regression tests

Check iperf3 JSON parsing without a network or root access:

```sh
c++ -std=c++17 -I../../lv_port_linux/build/lvgl -I../../lv_port_linux/lvgl/src/libs/thorvg tests/test_speed_json.cpp -o /tmp/test_speed_json
/tmp/test_speed_json
```

On Linux with `cc`, `iproute2`, and `ping`:

```sh
sudo python3 tests/test_network.py
```

The suite uses disposable network namespaces and simulated networkd runtime
lease files. It tests lease validation, preserved addresses/routes, successful
and failed PC pings, missing fallback configuration, inactive networkd and
self-ping rejection. It does not start a real systemd daemon; verify the drop-in
and DHCP operation on the board after installing the updated app.
