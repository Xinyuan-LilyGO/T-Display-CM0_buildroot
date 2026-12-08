# GNSS IPK package directory

The app-gnss directory is ready for opkg-build. After cross-compiling on
Ubuntu, copy the ARM executable into the package tree:

    install -m 0755 ../../build/app_gnss app-gnss/usr/bin/app_gnss
    chmod 0755 app-gnss/CONTROL/postinst app-gnss/CONTROL/postrm

Set Architecture in app-gnss/CONTROL/control to an architecture accepted by
opkg print-architecture on the target. It defaults to arm.

Build the package with your installed opkg-build:

    mkdir -p dist
    fakeroot opkg-build app-gnss dist

The package installs the executable, launcher desktop entry, and 256x256 PNG
icon under /usr.
