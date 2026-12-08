#!/usr/bin/env bash
set -euo pipefail
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
APP_DIR="$(readlink -f "${SCRIPT_DIR}/../..")"
PACKAGE_DIR="${SCRIPT_DIR}/app-lora-radio"
APP_BUILD="${APP_LORA_RADIO_BUILD_DIR:-${APP_DIR}/build}"
APP_BINARY="${1:-${APP_BUILD}/app_lora_radio}"
if [[ ! -f "${APP_BINARY}" ]]; then
    echo "Build app_lora_radio first, or pass its executable path." >&2
    exit 1
fi
command -v opkg-build >/dev/null || { echo "opkg-build is required." >&2; exit 1; }
install -Dm0755 "${APP_BINARY}" "${PACKAGE_DIR}/usr/bin/app_lora_radio"
install -Dm0644 "${APP_DIR}/app-lora-radio.desktop" "${PACKAGE_DIR}/usr/share/applications/app-lora-radio.desktop"
install -Dm0644 "${APP_DIR}/assets/app-lora-radio-256.png" "${PACKAGE_DIR}/usr/share/icons/hicolor/256x256/apps/app-lora-radio.png"
install -Dm0644 "${APP_DIR}/third_party/RadioLib/license.txt" "${PACKAGE_DIR}/usr/share/licenses/app-lora-radio/RadioLib.txt"
chmod 0755 "${PACKAGE_DIR}/CONTROL/postinst" "${PACKAGE_DIR}/CONTROL/postrm"
mkdir -p "${SCRIPT_DIR}/dist"
opkg-build -o root -g root "${PACKAGE_DIR}" "${SCRIPT_DIR}/dist"
