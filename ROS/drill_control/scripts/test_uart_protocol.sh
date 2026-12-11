#!/usr/bin/env bash
set -euo pipefail

VIRT_PORT="/tmp/ttyACM_test_$$"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

python3 "${SCRIPT_DIR}/stm32_virtual_emulator.py" --symlink "${VIRT_PORT}" &
EMU_PID=$!
trap 'kill ${EMU_PID} 2>/dev/null || true; rm -f "${VIRT_PORT}"' EXIT

for _ in $(seq 1 30); do
  [[ -e "${VIRT_PORT}" ]] && break
  sleep 0.1
done

python3 - "${VIRT_PORT}" <<'PY'
import sys
import serial

port = sys.argv[1]
ser = serial.Serial(port, 115200, timeout=1.0)

commands = [
    ("PING", "PONG"),
    ("TEST", "OK TEST"),
    ("HELP", "OK HELP"),
    ("WATCH ON", "OK WATCH ON"),
    ("RESET", "OK RESET"),
    ("BTS START", "OK BTS START"),
    ("BTS FORWARD", "OK BTS FORWARD"),
    ("BTS REVERSE", "OK BTS REVERSE"),
    ("BTS STOP", "OK BTS STOP"),
    ("AXIS1 UP", "OK AXIS1 UP"),
    ("AXIS1 DOWN", "OK AXIS1 DOWN"),
    ("AXIS1 STOP", "OK AXIS1 STOP"),
    ("AXIS2 UP", "OK AXIS2 UP"),
    ("AXIS2 DOWN", "OK AXIS2 DOWN"),
    ("AXIS2 STOP", "OK AXIS2 STOP"),
    ("STATUS", "STATUS "),
    ("LIMITS", "LIMITS "),
    ("STOP", "OK STOP"),
    ("ESTOP", "OK ESTOP"),
    ("RESET", "OK RESET"),
    ("WATCH OFF", "OK WATCH OFF"),
]

for cmd, expected_prefix in commands:
    ser.write((cmd + "\n").encode("ascii"))
    ser.flush()
    resp = ser.readline().decode("ascii").strip()
    assert resp.startswith(expected_prefix), f"Failed {cmd}: got '{resp}', expected '{expected_prefix}...'"
    print(f"[PASS] {cmd:12s} -> {resp}")

print("\nAll 20 ICD_DRILL v1.0 ASCII UART commands verified successfully!")
PY
