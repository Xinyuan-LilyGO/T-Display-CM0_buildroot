#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ne 1 ]]; then
    echo "Usage: bash build-ubuntu.sh /absolute/path/to/arm-buildroot-linux-gnueabihf_sdk-buildroot" >&2
    exit 2
fi
SDK_DIR="$(readlink -f "$1")"
if [[ ! -f "${SDK_DIR}/environment-setup" ]]; then
    echo "Buildroot SDK environment-setup not found: ${SDK_DIR}" >&2
    exit 2
fi
source "${SDK_DIR}/environment-setup"

APP_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PORT_DIR="$(readlink -f "${APP_DIR}/../../lv_port_linux")"
PORT_BUILD="${LV_PORT_LINUX_BUILD_DIR:-${PORT_DIR}/build}"
APP_BUILD="${APP_MESHTASTIC_BUILD_DIR:-${APP_DIR}/build}"
PACKAGE_ROOT="${APP_DIR}/packaging/ipk/app-meshtastic"
TOOLCHAIN="${PORT_DIR}/cmake/buildroot_cross_compile_setup.cmake"

# Use target libraries exclusively; host pkg-config results cannot be linked into ARM binaries.
SYSROOT="$("${CC}" -print-sysroot)"
export PKG_CONFIG_SYSROOT_DIR="${SYSROOT}"
export PKG_CONFIG_LIBDIR="${SYSROOT}/usr/lib/pkgconfig:${SYSROOT}/usr/share/pkgconfig"
export PKG_CONFIG_PATH=""
for tool in cmake ninja python3 pkg-config wayland-scanner "${CC}" "${CXX}"; do
    command -v "${tool}" >/dev/null || { echo "Missing tool: ${tool}" >&2; exit 1; }
done
if ! pkg-config --exists wayland-client wayland-cursor xkbcommon; then
    echo "SDK needs wayland-client, wayland-cursor and xkbcommon development libraries." >&2
    exit 1
fi

if [[ ! -f "${PORT_BUILD}/lvgl/lv_conf_expanded.h" ||
      ! -f "${PORT_BUILD}/lvgl/wayland-protocols/wayland_xdg_shell.c" ||
      "${FORCE_REBUILD_LV_PORT:-0}" == 1 ]]; then
    cmake -S "${PORT_DIR}" -B "${PORT_BUILD}" -GNinja -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN}"
    cmake --build "${PORT_BUILD}" --parallel "$(nproc)"
fi
cmake -S "${APP_DIR}" -B "${APP_BUILD}" -GNinja \
    -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN}" -DLV_PORT_LINUX_BUILD_DIR="${PORT_BUILD}"
cmake --build "${APP_BUILD}" --target app_meshtastic --parallel "$(nproc)"
DESTDIR="${PACKAGE_ROOT}" cmake --install "${APP_BUILD}" --prefix /usr --component meshtastic_app
chmod 0755 "${PACKAGE_ROOT}/CONTROL/postinst" "${PACKAGE_ROOT}/CONTROL/postrm"
echo "Built: ${APP_BUILD}/app_meshtastic"
echo "IPK staging: ${PACKAGE_ROOT}"
