# Keyboard IPK package directory

The app-keyboard directory is ready for opkg-build. After cross-compiling
on Ubuntu, copy the ARM executable into the package tree:

    install -m 0755 ../../build/app_keyboard app-keyboard/usr/bin/app_keyboard
    chmod 0755 app-keyboard/CONTROL/postinst app-keyboard/CONTROL/postrm

Set Architecture in app-keyboard/CONTROL/control to an architecture accepted
by opkg print-architecture on the target. It defaults to arm.

Build the package with your installed opkg-build:

    mkdir -p dist
    fakeroot opkg-build app-keyboard dist

The package installs the executable, launcher desktop entry, and 256x256 PNG
icon under /usr. The target must expose the external keyboard through Linux
input events and permit the application to read its /dev/input/event* device.
