# Recorder IPK package directory

After cross-compiling on Ubuntu, copy the ARM executable into the package tree:

    install -D -m 0755 ../../build/app_record app-record/usr/bin/app_record
    chmod 0755 app-record/CONTROL/postinst app-record/CONTROL/postrm

Set `Architecture` in `app-record/CONTROL/control` to an architecture
accepted by `opkg print-architecture` on the target. It defaults to `arm`.

Build the package:

    mkdir -p dist
    fakeroot opkg-build app-record dist

The package installs its PNG icon as
`/usr/share/icons/hicolor/256x256/apps/app-record.png`, matching the Music
application layout. The launcher starts Recorder maximized with `-m`, leaving
the system status bar visible. ALSA is provided by the target Buildroot root
filesystem.

The recommended build path is `../../build-ubuntu.sh <sdk-directory>`. It
builds the application and copies the fresh executable into `usr/bin` before
you run `opkg-build`, so an older binary cannot remain in the package by
accident.
