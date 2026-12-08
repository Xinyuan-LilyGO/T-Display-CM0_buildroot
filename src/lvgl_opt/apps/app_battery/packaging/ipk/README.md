# Battery IPK package directory

The app-battery directory is ready for opkg-build. After cross-compiling on
Ubuntu, copy the ARM executable into the package tree:

    install -m 0755 ../../build/app_battery app-battery/usr/bin/app_battery
    chmod 0755 app-battery/CONTROL/postinst app-battery/CONTROL/postrm

Set Architecture in app-battery/CONTROL/control to an architecture accepted by
opkg print-architecture on the target. It defaults to arm.

Build the package with your installed opkg-build:

    mkdir -p dist
    fakeroot opkg-build app-battery dist

The package installs the executable, maximized launcher entry, and 256x256 PNG
icon under /usr.
