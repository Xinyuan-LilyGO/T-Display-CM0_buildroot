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
if [[ -z "${CC:-}" || -z "${CXX:-}" ]]; then
    echo "Buildroot SDK did not define CC and CXX after sourcing environment-setup." >&2
    exit 1
fi
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(readlink -f "${SCRIPT_DIR}/../..")"
LV_PORT_DIR="${REPO_DIR}/lv_port_linux"
LV_PORT_BUILD="${LV_PORT_LINUX_BUILD_DIR:-${LV_PORT_DIR}/build}"
APP_BUILD="${APP_LORA_RADIO_BUILD_DIR:-${SCRIPT_DIR}/build}"
PACKAGE_ROOT="${SCRIPT_DIR}/packaging/ipk/app-lora-radio"
TOOLCHAIN="${LV_PORT_DIR}/cmake/buildroot_cross_compile_setup.cmake"

for tool in cmake ninja python3 pkg-config wayland-scanner "${CC:-}" "${CXX:-}"; do
    command -v "${tool}" >/dev/null 2>&1 || { echo "Required build tool not found: ${tool}" >&2; exit 1; }
done

if ! pkg-config --exists wayland-client wayland-cursor xkbcommon; then
    echo "The Buildroot sysroot is missing a Wayland dependency." >&2
    exit 1
fi

if [[ "${FORCE_REBUILD_LV_PORT:-0}" == "1" ]]; then
    cmake -E remove_directory "${LV_PORT_BUILD}"
fi

if [[ ! -f "${LV_PORT_BUILD}/lvgl/lv_conf_expanded.h" ||
      ! -f "${LV_PORT_BUILD}/lvgl/wayland-protocols/wayland_xdg_shell.c" ]]; then
    cmake -S "${LV_PORT_DIR}" -B "${LV_PORT_BUILD}" -GNinja \
        -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN}"
    cmake --build "${LV_PORT_BUILD}" --parallel "$(nproc)"
fi

cmake -S "${SCRIPT_DIR}" -B "${APP_BUILD}" -GNinja \
    -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN}" -DLV_PORT_LINUX_BUILD_DIR="${LV_PORT_BUILD}"
cmake --build "${APP_BUILD}" --target app_lora_radio --parallel "$(nproc)"
DESTDIR="${PACKAGE_ROOT}" cmake --install "${APP_BUILD}" --prefix /usr --component lora_radio_app
chmod 0755 "${PACKAGE_ROOT}/CONTROL/postinst" "${PACKAGE_ROOT}/CONTROL/postrm"

echo "Built: ${APP_BUILD}/app_lora_radio"
echo "IPK staging: ${PACKAGE_ROOT}"
