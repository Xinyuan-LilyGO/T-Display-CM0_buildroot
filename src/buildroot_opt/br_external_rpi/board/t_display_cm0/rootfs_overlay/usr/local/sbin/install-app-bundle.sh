#!/bin/sh
set -eu

CONFIG=/etc/app-bundle.conf

if [ -r "$CONFIG" ]; then
    . "$CONFIG"
fi

BUNDLE_DIR="${1:-${APP_BUNDLE_DIR:-/opt/app-bundle}}"
VERSION="${APP_BUNDLE_VERSION:-default}"
STATE_DIR="${APP_BUNDLE_STATE_DIR:-/var/lib/app-bundle}"
MARKER="$STATE_DIR/$VERSION.installed"
LOG=/var/log/app-bundle-install.log

case "$BUNDLE_DIR" in
    /*) ;;
    *)
        echo "IPK path must be absolute: $BUNDLE_DIR"
        exit 2
        ;;
esac

mkdir -p "$STATE_DIR"
exec >>"$LOG" 2>&1

if [ -f "$MARKER" ]; then
    echo "Application bundle $VERSION already installed"
    exit 0
fi

if [ ! -d "$BUNDLE_DIR" ]; then
    echo "IPK directory not found: $BUNDLE_DIR"
    exit 1
fi

set -- "$BUNDLE_DIR"/*.ipk

if [ ! -f "$1" ]; then
    echo "No IPK package found in: $BUNDLE_DIR"
    exit 1
fi

echo "Installing packages from: $BUNDLE_DIR"
opkg install "$@"

touch "$MARKER"
sync

echo "Application bundle installed successfully"
