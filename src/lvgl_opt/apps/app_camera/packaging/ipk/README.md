# Camera IPK package directory

The app-camera directory is ready for opkg-build. After cross-compiling on
Ubuntu, copy the ARM executable into the package tree:

    install -m 0755 ../../build/app_camera app-camera/usr/bin/app_camera
    chmod 0755 app-camera/CONTROL/postinst app-camera/CONTROL/postrm

Set Architecture in app-camera/CONTROL/control to an architecture accepted by
opkg print-architecture on the target. It defaults to arm.

Build the package with your installed opkg-build:

    mkdir -p dist
    fakeroot opkg-build app-camera dist

The package installs the executable, launcher desktop entry, and 256x256 PNG
icon under /usr.
