# App Template IPK package directory

The `app-template` directory follows the same package layout as
`app_gnss/packaging/ipk`. After cross-compiling on Ubuntu, copy the ARM
executable into the package tree:

    install -m 0755 ../../build/app_template app-template/usr/bin/app_template
    chmod 0755 app-template/CONTROL/postinst app-template/CONTROL/postrm

Set `Architecture` in `app-template/CONTROL/control` to an architecture accepted
by `opkg print-architecture` on the target. It defaults to `arm`.

Build the package with your installed `opkg-build`:

    mkdir -p dist
    fakeroot opkg-build app-template dist

The package installs the executable, maximized launcher entry, and 256x256 PNG
icon under `/usr`. The launcher starts maximized in the compositor work area,
keeping the system status bar visible. Use `-f` only when exclusive fullscreen
is required.
