# Music IPK package directory

The app-music directory is ready for opkg-build. After cross-compiling on
Ubuntu, copy the ARM executable into the package tree:

    install -m 0755 ../../build/app_music app-music/usr/bin/app_music
    chmod 0755 app-music/CONTROL/postinst app-music/CONTROL/postrm

Set Architecture in app-music/CONTROL/control to an architecture accepted by
opkg print-architecture on the target. It defaults to arm.

Build the package with your installed opkg-build:

    mkdir -p dist
    fakeroot opkg-build app-music dist

The package installs the executable, maximized launcher entry, 256x256 PNG
icon, and 48 kHz/16-bit "Sunny Steps" WAV sample under /usr. ALSA is supplied by the target
Buildroot root filesystem. No opkg dependency is declared because the image
does not publish its built-in `alsa-lib` as an installable feed package.
The bundled song is original and dedicated to the public domain under CC0 1.0;
its notice is installed under `/usr/share/licenses/app-music`.
