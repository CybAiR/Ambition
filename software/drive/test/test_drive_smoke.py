#!/usr/bin/env python3
"""Hardware-free smoke test of the drive container (issue #104, T2).

A mock replaces candle_ros2: it serves the /md/* services and records
/md/motion_command. The real motor_control_node is started with the
motor_control.yaml installed by ambition_commons, with kv changed, so the test
also proves that the file reaches the node. Checks:
  1. the installed config file exists,
  2. init sequence: add_mds -> enable -> set_mode(VELOCITY_PID),
  3. the torque limit and velocity PID gains from the YAML go out on /md/velocity_command,
  4. /cmd_vel is mapped to [v_left, -v_right, v_left, -v_right] with the YAML values,
  5. the 500 ms watchdog sends zero velocity after /cmd_vel stops,
  6. SIGINT while driving: the node sends zero velocity at once, no motion after
     that, disables the drives and exits,
  7. a max_torque above the motor's peak stops the node before any drive is enabled.

Run inside the image: python3 /ws/test/test_drive_smoke.py
"""

import os
import signal
import subprocess
import sys
import tempfile
import threading
import time

import rclpy
import yaml
from ament_index_python.packages import get_package_share_directory
from candle_ros2.msg import MotionCmd, VelocityPidCmd
from candle_ros2.srv import AddDevices, Generic, SetMode
from geometry_msgs.msg import Twist
from rclpy.executors import MultiThreadedExecutor
from rclpy.node import Node

NODE_NAME = "motor_control_node"
TEST_KV = 2.0
WATCHDOG_S = 0.5
WATCHDOG_TIMER_S = 0.1
PEAK_TORQUE = 18.0


class MockCandle(Node):
    """Stands in for candle_ros2 md_node: accepts every request and records traffic."""

    def __init__(self):
        super().__init__("candle_md_node")
        self.calls = []
        self.commands = []
        self.lock = threading.Lock()
        self.create_service(AddDevices, "/md/add_mds", self._add)
        self.create_service(Generic, "/md/enable", self._generic("enable"))
        self.create_service(Generic, "/md/disable", self._generic("disable"))
        self.create_service(SetMode, "/md/set_mode", self._set_mode)
        self.create_subscription(MotionCmd, "/md/motion_command", self._motion, 10)
        self.create_subscription(VelocityPidCmd, "/md/velocity_command", self._velocity_pid, 10)
        self.cmd_vel = self.create_publisher(Twist, "/cmd_vel", 10)

    def _record(self, name, payload):
        with self.lock:
            self.calls.append((name, payload))

    def _add(self, req, rsp):
        self._record("add_mds", list(req.device_ids))
        rsp.success = [True] * len(req.device_ids)
        rsp.total_devices = len(req.device_ids)
        return rsp

    def _generic(self, name):
        def handler(req, rsp):
            self._record(name, list(req.device_ids))
            rsp.success = [True] * len(req.device_ids)
            return rsp

        return handler

    def _set_mode(self, req, rsp):
        self._record("set_mode", list(req.mode))
        rsp.success = [True] * len(req.device_ids)
        return rsp

    def _motion(self, msg):
        with self.lock:
            self.commands.append((time.monotonic(), list(msg.target_velocity)))

    def _velocity_pid(self, msg):
        pids = [(p.kp, p.ki, p.kd, p.i_windup, p.max_output) for p in msg.velocity_pid]
        self._record("velocity_command", {"ids": list(msg.device_ids), "pids": pids})

    def call_names(self):
        with self.lock:
            return [name for name, _ in self.calls]

    def commands_since(self, t0):
        with self.lock:
            return [c for c in self.commands if c[0] >= t0]


def wait_until(predicate, timeout_s):
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        if predicate():
            return True
        time.sleep(0.02)
    return predicate()


def expected_wheels(params, v, w):
    """Same formula as motor_control_node::cmdVelCallback."""
    lin = params["kv"] * v
    ang = params["kw"] * w
    half = params["wheel_base"] / 2.0
    v_max = params["v_max"]
    left = max(-v_max, min(v_max, (lin - half * ang) / params["wheel_radius"]))
    right = max(-v_max, min(v_max, (lin + half * ang) / params["wheel_radius"]))
    return [left, -right, left, -right]


def publish_for(mock, v, w, duration_s, rate_hz=20.0):
    msg = Twist()
    msg.linear.x = v
    msg.angular.z = w
    end = time.monotonic() + duration_s
    last = time.monotonic()
    while time.monotonic() < end:
        mock.cmd_vel.publish(msg)
        last = time.monotonic()
        time.sleep(1.0 / rate_hz)
    return last


def write_params(data):
    with tempfile.NamedTemporaryFile("w", suffix=".yaml", delete=False) as tmp:
        yaml.safe_dump(data, tmp)
        return tmp.name


def start_node(params_file):
    return subprocess.Popen(
        ["ros2", "run", "ambition_control", NODE_NAME, "--ros-args", "--params-file", params_file],
        start_new_session=True,
    )


def close(a, b, tol=1e-3):
    return len(a) == len(b) and all(abs(x - y) <= tol for x, y in zip(a, b))


def main():
    results = []

    def check(name, ok, detail=""):
        results.append(ok)
        print(f"[{'PASS' if ok else 'FAIL'}] {name}" + (f": {detail}" if detail else ""), flush=True)
        return ok

    config = os.path.join(
        get_package_share_directory("ambition_commons"), "config", "motor_control.yaml"
    )
    if not check("installed config exists", os.path.isfile(config), config):
        return 1

    with open(config) as f:
        data = yaml.safe_load(f)
    keys = list(data)
    check("config has one top-level node key", len(keys) == 1, f"keys={keys}")
    params = dict(data[keys[0]]["ros__parameters"])
    params["kv"] = TEST_KV
    data[keys[0]]["ros__parameters"]["kv"] = TEST_KV
    params_file = write_params(data)

    data[keys[0]]["ros__parameters"]["max_torque"] = PEAK_TORQUE + 1.0
    bad_params_file = write_params(data)

    rclpy.init()
    mock = MockCandle()
    executor = MultiThreadedExecutor()
    executor.add_node(mock)
    spinner = threading.Thread(target=executor.spin, daemon=True)
    spinner.start()

    procs = []
    proc = start_node(params_file)
    procs.append(proc)
    try:
        inited = wait_until(lambda: "set_mode" in mock.call_names(), timeout_s=15.0)
        names = mock.call_names()
        check("init sequence", inited and names[:3] == ["add_mds", "enable", "set_mode"], f"{names}")
        modes = [p for n, p in mock.calls if n == "set_mode"]
        check("mode is VELOCITY_PID", bool(modes) and set(modes[0]) == {"VELOCITY_PID"}, f"{modes}")
        ids = [p for n, p in mock.calls if n == "add_mds"]
        check("device ids from config", bool(ids) and ids[0] == list(params["device_ids"]), f"{ids}")

        wait_until(lambda: "velocity_command" in mock.call_names(), timeout_s=3.0)
        sent = [p for n, p in mock.calls if n == "velocity_command"]
        want_pid = (params["vel_pid_kp"], params["vel_pid_ki"], params["vel_pid_kd"],
                    params["vel_pid_windup"], params["max_torque"])
        check("torque limit and PID gains sent once",
              len(sent) == 1
              and sent[0]["ids"] == list(params["device_ids"])
              and all(close(p, want_pid) for p in sent[0]["pids"]),
              f"sent={sent} want max_torque={params['max_torque']} gains={want_pid[:4]}")
        names = mock.call_names()
        check("torque limit sent after set_mode",
              "velocity_command" in names
              and names.index("set_mode") < names.index("velocity_command"), f"{names}")

        for v, w in [(0.105, 0.0), (0.0, 0.01), (0.0, 1.0)]:
            t0 = time.monotonic()
            t_stop = publish_for(mock, v, w, duration_s=0.6)
            got = mock.commands_since(t0)
            want = expected_wheels(params, v, w)
            last = got[-1][1] if got else None
            check(f"cmd_vel v={v} w={w} -> wheels", last is not None and close(last, want),
                  f"got={last} want={[round(x, 3) for x in want]}")

        stopped = wait_until(
            lambda: any(all(x == 0.0 for x in c[1]) for c in mock.commands_since(t_stop)),
            timeout_s=2.0,
        )
        zeros = [c[0] for c in mock.commands_since(t_stop) if all(x == 0.0 for x in c[1])]
        delay = (zeros[0] - t_stop) if zeros else float("nan")
        check("watchdog zeroes velocity",
              stopped and WATCHDOG_S <= delay <= WATCHDOG_S + WATCHDOG_TIMER_S + 0.1,
              f"{delay:.3f}s after the last /cmd_vel "
              f"(expected {WATCHDOG_S}-{WATCHDOG_S + WATCHDOG_TIMER_S}s + delivery)")

        driving = threading.Event()
        driving.set()

        def keep_driving():
            msg = Twist()
            msg.linear.x = 0.105
            while driving.is_set():
                mock.cmd_vel.publish(msg)
                time.sleep(0.05)

        driver = threading.Thread(target=keep_driving, daemon=True)
        driver.start()
        time.sleep(0.3)
        t_sig = time.monotonic()
        os.killpg(proc.pid, signal.SIGINT)
        try:
            proc.wait(timeout=10)
            exited = True
        except subprocess.TimeoutExpired:
            exited = False
        driving.clear()
        driver.join()
        check("node exits on SIGINT", exited, f"returncode={proc.returncode}")

        after = mock.commands_since(t_sig)
        first_zero = next((i for i, c in enumerate(after) if all(x == 0.0 for x in c[1])), None)
        zero_delay = after[first_zero][0] - t_sig if first_zero is not None else float("nan")
        check("zero velocity sent on SIGINT", first_zero is not None and zero_delay < WATCHDOG_S,
              f"after {zero_delay:.3f}s (watchdog alone would take >= {WATCHDOG_S}s)")
        moving_after = [c[1] for c in after[first_zero:]] if first_zero is not None else []
        check("no motion after stop", all(all(x == 0.0 for x in v) for v in moving_after),
              f"{len(moving_after)} commands after the first zero")
        disabled = wait_until(lambda: "disable" in mock.call_names(), timeout_s=2.0)
        check("drives disabled on SIGINT", disabled, f"calls={mock.call_names()}")

        before = len(mock.call_names())
        bad = start_node(bad_params_file)
        procs.append(bad)
        try:
            bad.wait(timeout=10)
            bad_exited = True
        except subprocess.TimeoutExpired:
            bad_exited = False
        new_calls = mock.call_names()[before:]
        check("max_torque above peak is rejected",
              bad_exited and not {"add_mds", "enable", "velocity_command"} & set(new_calls),
              f"exited={bad_exited} calls={new_calls}")
    finally:
        for p in procs:
            if p.poll() is None:
                os.killpg(p.pid, signal.SIGKILL)
        executor.shutdown()
        mock.destroy_node()
        rclpy.shutdown()
        os.unlink(params_file)
        os.unlink(bad_params_file)

    print(f"{sum(results)}/{len(results)} checks passed", flush=True)
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
