#!/usr/bin/env python3
"""
Virtual STM32L432KCUx (Nucleo-L432KC) Firmware Emulator
Implements ICD_DRILL v1.0 ASCII UART over USB protocol (115200 bps, 8N1, \n terminated).
Supports all 20 commands (including RESET), kinematic axis limits, ESTOP latch, and hardware watchdog.
"""

import argparse
import os
import pty
import select
import threading
import time


ALL_COMMANDS = [
    "BTS START",
    "BTS FORWARD",
    "BTS REVERSE",
    "BTS STOP",
    "AXIS1 UP",
    "AXIS1 DOWN",
    "AXIS1 STOP",
    "AXIS2 UP",
    "AXIS2 DOWN",
    "AXIS2 STOP",
    "STOP",
    "ESTOP",
    "PING",
    "STATUS",
    "LIMITS",
    "WATCH ON",
    "WATCH OFF",
    "TEST",
    "HELP",
    "RESET",
]


class STM32DrillEmulator:
    def __init__(self, watchdog_timeout_sec: float = 1.0):
        self.lock = threading.Lock()
        self.bts_enabled = False
        self.drill_state = "STOPPED"
        self.axis1_state = "STOPPED"
        self.axis2_state = "STOPPED"

        self.axis1_pos = 50.0
        self.axis2_pos = 50.0
        self.axis1_limit_top = False
        self.axis1_limit_bottom = False
        self.axis2_limit_top = False
        self.axis2_limit_bottom = False

        self.estop_active = False
        self.watchdog_enabled = False
        self.watchdog_timeout_sec = watchdog_timeout_sec
        self.last_rx_time = time.monotonic()

    def _stop_all_locked(self):
        self.bts_enabled = False
        self.drill_state = "STOPPED"
        self.axis1_state = "STOPPED"
        self.axis2_state = "STOPPED"

    def step_physics(self, dt: float):
        with self.lock:
            now = time.monotonic()
            if (
                self.watchdog_enabled
                and not self.estop_active
                and (now - self.last_rx_time) > self.watchdog_timeout_sec
            ):
                if (
                    self.drill_state != "STOPPED"
                    or self.axis1_state != "STOPPED"
                    or self.axis2_state != "STOPPED"
                ):
                    self._stop_all_locked()
                    print("[STM32-EMU] WATCHDOG TIMEOUT -> all actuators stopped", flush=True)

            if self.estop_active:
                self._stop_all_locked()
                return

            speed_mm_s = 15.0
            if self.axis1_state == "UP":
                self.axis1_pos = min(100.0, self.axis1_pos + speed_mm_s * dt)
            elif self.axis1_state == "DOWN":
                self.axis1_pos = max(0.0, self.axis1_pos - speed_mm_s * dt)

            self.axis1_limit_top = self.axis1_pos >= 100.0
            self.axis1_limit_bottom = self.axis1_pos <= 0.0
            if (self.axis1_limit_top and self.axis1_state == "UP") or (
                self.axis1_limit_bottom and self.axis1_state == "DOWN"
            ):
                self.axis1_state = "STOPPED"

            if self.axis2_state == "UP":
                self.axis2_pos = min(100.0, self.axis2_pos + speed_mm_s * dt)
            elif self.axis2_state == "DOWN":
                self.axis2_pos = max(0.0, self.axis2_pos - speed_mm_s * dt)

            self.axis2_limit_top = self.axis2_pos >= 100.0
            self.axis2_limit_bottom = self.axis2_pos <= 0.0
            if (self.axis2_limit_top and self.axis2_state == "UP") or (
                self.axis2_limit_bottom and self.axis2_state == "DOWN"
            ):
                self.axis2_state = "STOPPED"

    def handle_command(self, raw_line: str) -> str:
        cmd = raw_line.strip().upper()
        with self.lock:
            self.last_rx_time = time.monotonic()

            if cmd == "PING":
                return "PONG"

            if cmd == "ESTOP":
                self.estop_active = True
                self._stop_all_locked()
                return "OK ESTOP"

            if cmd == "RESET":
                self.estop_active = False
                self._stop_all_locked()
                return "OK RESET"

            if cmd == "STOP":
                if self.estop_active:
                    return "ERR LOCKED - send RESET"
                self._stop_all_locked()
                return "OK STOP"

            if cmd == "STATUS":
                return (
                    f"STATUS DRILL={self.drill_state} "
                    f"AXIS1={self.axis1_state} "
                    f"AXIS2={self.axis2_state} "
                    f"ESTOP={int(self.estop_active)} "
                    f"WATCH={int(self.watchdog_enabled)}"
                )

            if cmd == "LIMITS":
                return (
                    f"LIMITS A1_TOP={int(self.axis1_limit_top)} "
                    f"A1_BOT={int(self.axis1_limit_bottom)} "
                    f"A2_TOP={int(self.axis2_limit_top)} "
                    f"A2_BOT={int(self.axis2_limit_bottom)}"
                )

            if cmd == "WATCH ON":
                self.watchdog_enabled = True
                return "OK WATCH ON"

            if cmd == "WATCH OFF":
                self.watchdog_enabled = False
                return "OK WATCH OFF"

            if cmd == "TEST":
                return "OK TEST MCU=STM32L432KCUx BTS7960=READY UART=115200_8N1"

            if cmd == "HELP":
                return "OK HELP " + ",".join(ALL_COMMANDS)

            if cmd == "BTS START":
                self.estop_active = False
                self.bts_enabled = True
                return "OK BTS START"

            if self.estop_active:
                return "ERR LOCKED - send RESET"

            if cmd == "BTS FORWARD":
                self.bts_enabled = True
                self.drill_state = "FORWARD"
                return "OK BTS FORWARD"

            if cmd == "BTS REVERSE":
                self.bts_enabled = True
                self.drill_state = "REVERSE"
                return "OK BTS REVERSE"

            if cmd == "BTS STOP":
                self.bts_enabled = False
                self.drill_state = "STOPPED"
                return "OK BTS STOP"

            if cmd == "AXIS1 UP":
                if self.axis1_limit_top:
                    return "ERR AXIS1_LIMIT_TOP"
                self.axis1_state = "UP"
                return "OK AXIS1 UP"

            if cmd == "AXIS1 DOWN":
                if self.axis1_limit_bottom:
                    return "ERR AXIS1_LIMIT_BOTTOM"
                self.axis1_state = "DOWN"
                return "OK AXIS1 DOWN"

            if cmd == "AXIS1 STOP":
                self.axis1_state = "STOPPED"
                return "OK AXIS1 STOP"

            if cmd == "AXIS2 UP":
                if self.axis2_limit_top:
                    return "ERR AXIS2_LIMIT_TOP"
                self.axis2_state = "UP"
                return "OK AXIS2 UP"

            if cmd == "AXIS2 DOWN":
                if self.axis2_limit_bottom:
                    return "ERR AXIS2_LIMIT_BOTTOM"
                self.axis2_state = "DOWN"
                return "OK AXIS2 DOWN"

            if cmd == "AXIS2 STOP":
                self.axis2_state = "STOPPED"
                return "OK AXIS2 STOP"

            return f"ERR UNKNOWN_CMD:{cmd}"


def run_pty_server(symlink_path: str, watchdog_timeout: float):
    master_fd, slave_fd = pty.openpty()
    slave_name = os.ttyname(slave_fd)

    if symlink_path:
        if os.path.islink(symlink_path) or os.path.exists(symlink_path):
            os.unlink(symlink_path)
        os.symlink(slave_name, symlink_path)

    emu = STM32DrillEmulator(watchdog_timeout_sec=watchdog_timeout)
    print(f"[STM32-EMU] Virtual Nucleo-L432KC started on PTY {slave_name}", flush=True)
    if symlink_path:
        print(f"[STM32-EMU] Symlinked ROS 2 serial port -> {symlink_path}", flush=True)

    rx_buf = bytearray()
    last_step = time.monotonic()

    try:
        while True:
            rlist, _, _ = select.select([master_fd], [], [], 0.05)
            now = time.monotonic()
            emu.step_physics(now - last_step)
            last_step = now

            if master_fd in rlist:
                try:
                    data = os.read(master_fd, 256)
                except OSError:
                    break
                if not data:
                    time.sleep(0.02)
                    continue
                rx_buf.extend(data)
                while b"\n" in rx_buf:
                    line_bytes, _, rest = rx_buf.partition(b"\n")
                    rx_buf = bytearray(rest)
                    line = line_bytes.decode("ascii", errors="replace").strip()
                    if not line:
                        continue
                    reply = emu.handle_command(line)
                    os.write(master_fd, (reply + "\n").encode("ascii"))
    except KeyboardInterrupt:
        print("\n[STM32-EMU] Shutting down.", flush=True)
    finally:
        if symlink_path and os.path.islink(symlink_path):
            os.unlink(symlink_path)
        os.close(slave_fd)
        os.close(master_fd)


def main():
    parser = argparse.ArgumentParser(description="Virtual STM32L432KCUx ASCII UART Emulator")
    parser.add_argument("--symlink", default="/tmp/ttyACM_virt")
    parser.add_argument("--watchdog-timeout", type=float, default=1.0)
    args = parser.parse_args()
    run_pty_server(args.symlink, args.watchdog_timeout)


if __name__ == "__main__":
    main()
