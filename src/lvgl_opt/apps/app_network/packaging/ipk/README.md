# network IPK package directory

The `app-network` directory is ready for `opkg-build`. After cross-compiling
on Ubuntu, copy the ARM executable into the package tree:

    install -D -m 0755 ../../build/app_network app-network/usr/bin/app_network
    install -D -m 0644 ../../config/90-app-network-pc.conf app-network/etc/systemd/network/10-enu1u1.network.d/90-app-network-pc.conf
    chmod 0755 app-network/CONTROL/postinst app-network/CONTROL/postrm

Set `Architecture` in `app-network/CONTROL/control` to an architecture
accepted by `opkg print-architecture` on the target. It defaults to `arm`.

Build the package with your installed `opkg-build`:

    mkdir -p dist
    fakeroot opkg-build app-network dist

The package installs the executable, maximized launcher entry, and 256x256
Ethernet test icon under `/usr`.

The target uses systemd-networkd and must provide `systemctl`, `networkctl`,
and `ping`. No `udhcpc` is started by this app. The package includes
`/etc/systemd/network/10-enu1u1.network.d/90-app-network-pc.conf`, which adds
192.168.4.10/24 alongside DHCP. Keep the board's existing DHCP configuration.
The post-install script reloads networkd and reconfigures only enu1u1.
See the application README for PC setup and manual installation.

Version 1.2.0 adds optional iperf3 upload/download testing. Include iperf3 in
the Buildroot image (`BR2_PACKAGE_IPERF3=y`); it is not bundled in this IPK.
The board version must support `--bind-dev` and `--connect-timeout`.
Run `iperf3 -s` on the PC and allow TCP 5201. Existing port checks remain
available without iperf3. Rebuild with the updated CMakeLists.txt and all
`src/network_speed*` files before copying the executable above.

When copying from Windows, CONTROL files must use Unix LF line endings.
If opkg-build reports illegal package-name characters or a missing conffile
with garbled text, normalize line endings before rebuilding:

```sh
sed -i 's/\r$//' app-network/CONTROL/*
chmod 0755 app-network/CONTROL/postinst app-network/CONTROL/postrm
```
