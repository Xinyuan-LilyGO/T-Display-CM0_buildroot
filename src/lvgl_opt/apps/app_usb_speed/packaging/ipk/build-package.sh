#!/bin/sh
set -eu
SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
APP_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/../.." && pwd)
PACKAGE_DIR="$SCRIPT_DIR/app-usb-speed"
APP_BINARY=${1:-"$APP_DIR/build/app_usb_speed"}
test -f "$APP_BINARY" || { echo "Build app_usb_speed first: $APP_BINARY" >&2; exit 1; }
command -v opkg-build >/dev/null || { echo "opkg-build is required." >&2; exit 1; }
mkdir -p "$PACKAGE_DIR/usr/bin" "$PACKAGE_DIR/usr/share/applications" \
    "$PACKAGE_DIR/usr/share/icons/hicolor/256x256/apps"
install -m 0755 "$APP_BINARY" "$PACKAGE_DIR/usr/bin/app_usb_speed"
install -m 0644 "$APP_DIR/app-usb-speed.desktop" "$PACKAGE_DIR/usr/share/applications/app-usb-speed.desktop"
install -m 0644 "$APP_DIR/assets/app-usb-speed-256.png" "$PACKAGE_DIR/usr/share/icons/hicolor/256x256/apps/app-usb-speed.png"
chmod 0755 "$PACKAGE_DIR/CONTROL/postinst" "$PACKAGE_DIR/CONTROL/postrm"
mkdir -p "$SCRIPT_DIR/dist"
opkg-build -o root -g root "$PACKAGE_DIR" "$SCRIPT_DIR/dist"
