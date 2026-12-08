# Cellular IPK package directory

After cross-compiling on Ubuntu, copy the ARM executable into the package tree:

    mkdir -p app-cellular/usr/bin
    install -m 0755 ../../build/app_cellular app-cellular/usr/bin/app_cellular
    chmod 0755 app-cellular/CONTROL/postinst app-cellular/CONTROL/postrm

Set Architecture in app-cellular/CONTROL/control to an architecture accepted by
`opkg print-architecture` on the target. It defaults to arm.

Build the package with your installed opkg-build:

    mkdir -p dist
    fakeroot opkg-build app-cellular dist

The package installs the executable, maximized launcher entry, and 256x256 PNG
icon under `/usr`.
