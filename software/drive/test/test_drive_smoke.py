#!/usr/bin/env python3
"""Hardware-free smoke test of the drive container (issue #104, T2).

A mock replaces candle_ros2: it serves the /md/* services and records
/md/motion_command. The real motor_control_node is started with the
motor_control.yaml installed by ambition_commons, with kv changed, so the test
also proves that the file reaches the node. Checks:
  1. the installed config file exists,
  2. init sequence: add_mds -> enable -> set_mode(VELOCITY_PID),
  3. /cmd_vel that arrives during start-up moves nothing,
  4. the torque limit and velocity PID gains from the YAML go out on /md/velocity_command,
  5. /cmd_vel is mapped to [v_left, -v_right, v_left, -v_right] with the YAML values,
  6. the 500 ms watchdog sends zero velocity after /cmd_vel stops,
  7. SIGINT while driving: the node sends zero velocity at once, no motion after
     that, disables the drives and exits with 0,
  8. start-up failures exit with an error code: bad parameters before any drive
     is touched, a failed set_mode after the drives were enabled (those get disabled).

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
from rclpy.callback_groups import ReentrantCallbackGroup
from rclpy.executors import MultiThreadedExecutor
from rclpy.node import Node

NODE_NAME = "motor_control_node"
TEST_KV = 2.0
WATCHDOG_S = 0.5
WATCHDOG_TIMER_S = 0.1
PEAK_TORQUE = 18.0
SET_MODE_DELAY_S = 0.5


class MockCandle(Node):
    """Stands in for candle_ros2 md_node: accepts every request and records traffic."""

    def __init__(self):
        super().__init__("candle_md_node")
        self.calls = []
        self.commands = []
        self.first_seen = {}
        self.set_mode_ok = True
        self.lock = threading.Lock()
        group = ReentrantCallbackGroup()
        self.create_service(AddDevices, "/md/add_mds", self._add, callback_group=group)
        self.create_service(Generic, "/md/enable", self._generic("enable"), callback_group=group)
        self.create_service(Generic, "/md/disable", self._generic("disable"), callback_group=group)
        self.create_service(SetMode, "/md/set_mode", self._set_mode, callback_group=group)
        self.create_subscription(
            MotionCmd, "/md/motion_command", self._motion, 10, callback_group=group)
        self.create_subscription(
            VelocityPidCmd, "/md/velocity_command", self._velocity_pid, 10, callback_group=group)
        self.cmd_vel = self.create_publisher(Twist, "/cmd_vel", 10)

    def _record(self, name, payload):
        with self.lock:
            self.calls.append((name, payload))
            self.first_seen.setdefault(name, time.monotonic())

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
        time.sleep(SET_MODE_DELAY_S)
        self._record("set_mode", list(req.mode))
        rsp.success = [self.set_mode_ok] * len(req.device_ids)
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

    def commands_before(self, t1):
        with self.lock:
            return [c for c in self.commands if c[0] < t1]


class Driver:
    """Publishes /cmd_vel at 20 Hz in the background, like an operator holding the stick."""

    def __init__(self, mock, v):
        self._mock = mock
        self._v = v
        self._on = threading.Event()
        self._on.set()
        self._thread = threading.Thread(target=self._run, daemon=True)
        self._thread.start()

    def _run(self):
        msg = Twist()
        msg.linear.x = self._v
        while self._on.is_set():
            self._mock.cmd_vel.publish(msg)
            time.sleep(0.05)

    def stop(self):
        self._on.clear()
        self._thread.join()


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


def start_node(params_file, extra_args=()):
    return subprocess.Popen(
        ["ros2", "run", "ambition_control", NODE_NAME, "--ros-args", "--params-file", params_file,
         *extra_args],
        start_new_session=True,
    )


def wait_exit(proc, timeout_s=10):
    try:
        proc.wait(timeout=timeout_s)
        return True
    except subprocess.TimeoutExpired:
        return False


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
    executor = MultiThreadedExecutor(num_threads=4)
    executor.add_node(mock)
    spinner = threading.Thread(target=executor.spin, daemon=True)
    spinner.start()

    procs = []
    early = Driver(mock, 0.105)
    proc = start_node(params_file)
    procs.append(proc)
    try:
        inited = wait_until(lambda: "velocity_command" in mock.call_names(), timeout_s=15.0)
        early.stop()
        names = mock.call_names()
        check("init sequence", inited and names[:3] == ["add_mds", "enable", "set_mode"], f"{names}")
        modes = [p for n, p in mock.calls if n == "set_mode"]
        check("mode is VELOCITY_PID", bool(modes) and set(modes[0]) == {"VELOCITY_PID"}, f"{modes}")
        ids = [p for n, p in mock.calls if n == "add_mds"]
        check("device ids from config", bool(ids) and ids[0] == list(params["device_ids"]), f"{ids}")

        t_ready = mock.first_seen.get("velocity_command", float("inf"))
        early_moves = [c for c in mock.commands_before(t_ready) if any(x != 0.0 for x in c[1])]
        check("no motion before start-up is done", inited and not early_moves,
              f"{len(early_moves)} non-zero commands before the torque limit was sent")

        sent = [p for n, p in mock.calls if n == "velocity_command"]
        want_pid = (params["vel_pid_kp"], params["vel_pid_ki"], params["vel_pid_kd"],
                    params["vel_pid_windup"], params["max_torque"])
        check("torque limit and PID gains sent once",
              len(sent) == 1
              and sent[0]["ids"] == list(params["device_ids"])
              and all(close(p, want_pid) for p in sent[0]["pids"]),
              f"sent={sent} want max_torque={params['max_torque']} gains={want_pid[:4]}")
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

        driver = Driver(mock, 0.105)
        time.sleep(0.3)
        t_sig = time.monotonic()
        os.killpg(proc.pid, signal.SIGINT)
        exited = wait_exit(proc)
        driver.stop()
        check("node exits with 0 on SIGINT", exited and proc.returncode == 0,
              f"returncode={proc.returncode}")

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

        failures = [
            # name, params file, extra ros args, set_mode succeeds, expected calls, forbidden calls
            ("max_torque above peak", bad_params_file, [], True,
             set(), {"add_mds", "enable", "velocity_command", "disable"}),
            ("max_torque nan", params_file, ["-p", "max_torque:=nan"], True,
             set(), {"add_mds", "enable", "velocity_command", "disable"}),
            ("vel_pid_kp negative", params_file, ["-p", "vel_pid_kp:=-1.0"], True,
             set(), {"add_mds", "enable", "velocity_command", "disable"}),
            ("vel_pid_windup nan", params_file, ["-p", "vel_pid_windup:=nan"], True,
             set(), {"add_mds", "enable", "velocity_command", "disable"}),
            ("set_mode fails after enable", params_file, [], False,
             {"enable", "disable"}, {"velocity_command"}),
        ]
        for name, pfile, extra, set_mode_ok, expected, forbidden in failures:
            mock.set_mode_ok = set_mode_ok
            before = len(mock.call_names())
            bad = start_node(pfile, extra)
            procs.append(bad)
            bad_exited = wait_exit(bad)
            new_calls = mock.call_names()[before:]
            check(f"{name}: exits with an error, drives handled",
                  bad_exited and bad.returncode != 0
                  and expected <= set(new_calls) and not forbidden & set(new_calls),
                  f"exited={bad_exited} returncode={bad.returncode} calls={new_calls}")
        mock.set_mode_ok = True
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
