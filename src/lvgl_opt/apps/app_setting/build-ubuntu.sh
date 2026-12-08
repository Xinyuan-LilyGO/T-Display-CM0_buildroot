#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ne 1 ]]; then
    echo "Usage: bash build-ubuntu.sh /absolute/path/to/arm-buildroot-linux-gnueabihf_sdk-buildroot" >&2
    exit 2
fi

SDK_DIR="$(readlink -f "$1")"
if [[ ! -f "${SDK_DIR}/environment-setup" ]]; then
    echo "Buildroot SDK environment-setup not found under: ${SDK_DIR}" >&2
    exit 2
fi

source "${SDK_DIR}/environment-setup"

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(readlink -f "${SCRIPT_DIR}/../..")"
LV_PORT_DIR="${REPO_DIR}/lv_port_linux"
LV_PORT_BUILD="${LV_PORT_DIR}/build"
APP_BUILD="${SCRIPT_DIR}/build"
PACKAGE_ROOT="${SCRIPT_DIR}/packaging/ipk/app-setting"
TOOLCHAIN="${LV_PORT_DIR}/cmake/buildroot_cross_compile_setup.cmake"

for tool in cmake ninja python3 pkg-config wayland-scanner "${CC}" "${CXX}"; do
    if ! command -v "${tool}" >/dev/null 2>&1; then
        echo "Required build tool not found: ${tool}" >&2
        exit 1
    fi
done

XDG_SHELL_XML="${STAGING_DIR}/usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml"
if [[ ! -f "${XDG_SHELL_XML}" ]]; then
    echo "The Buildroot sysroot is missing: ${XDG_SHELL_XML}" >&2
    exit 1
fi
if ! pkg-config --exists wayland-client wayland-cursor xkbcommon; then
    echo "The Buildroot sysroot is missing a Wayland dependency." >&2
    exit 1
fi

cmake -E remove_directory "${LV_PORT_BUILD}"
cmake -E remove_directory "${APP_BUILD}"
cmake -S "${LV_PORT_DIR}" -B "${LV_PORT_BUILD}" -GNinja \
    -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN}"
cmake --build "${LV_PORT_BUILD}" --parallel "$(nproc)"
cmake -S "${SCRIPT_DIR}" -B "${APP_BUILD}" -GNinja \
    -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN}"
cmake --build "${APP_BUILD}" --parallel "$(nproc)"

install -D -m 0755 "${APP_BUILD}/app_setting" \
    "${PACKAGE_ROOT}/usr/bin/app_setting"
chmod 0755 "${PACKAGE_ROOT}/CONTROL/postinst" "${PACKAGE_ROOT}/CONTROL/postrm"

echo "Built: ${APP_BUILD}/app_setting"
echo "Packaged executable: ${PACKAGE_ROOT}/usr/bin/app_setting"
if command -v file >/dev/null 2>&1; then
    file "${APP_BUILD}/app_setting"
fi
