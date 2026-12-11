#!/usr/bin/env bash
set -euo pipefail

VIRT_PORT="${1:-/tmp/ttyACM_virt}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

echo "[setup_virtual_uart] Starting STM32L432KCUx virtual emulator on ${VIRT_PORT}..."
python3 "${SCRIPT_DIR}/stm32_virtual_emulator.py" --symlink "${VIRT_PORT}"
