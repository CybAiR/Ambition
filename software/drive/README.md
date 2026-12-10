# Drive stack container

This folder holds the container for the rover's wheel drive: issue #104, T2 in the roadmap from #103, `ctr_drive` in the architecture doc.

One image runs MAB's `candle_ros2` driver and `motor_control_node` from `ambition_control`. Nothing has to be installed on the host. The image also contains a smoke test that runs without hardware and `candletool` for reading the motor limits from the drives.

The current and torque limits are covered separately in [`docs/drive/LIMITS_AUDIT.md`](../../docs/drive/LIMITS_AUDIT.md).

## What's in here

| Path | Purpose |
| :--- | :--- |
| `Dockerfile` | builds the drive workspace from `ROS/src`, plus `candletool` |
| `Dockerfile.dockerignore` | keeps the build context down to `ROS/src` and `software/drive` (no `.git`, no build output) |
| `compose.yaml` | runs the container with host networking and access to the CANdle USB adapter |
| `entrypoint.sh` | sources ROS 2 and the workspace, then runs the given command |
| `test/test_drive_smoke.py` | smoke test without hardware, against a fake `candle_ros2` |
| `test/test_set_md_limits.sh` | tests `set_md_limits.sh` against a fake `candletool` |
| `tools/read_md_limits.sh` | reads the limit registers of drives 509-512 with `candletool` |
| `tools/set_md_limits.sh` | writes the nominal limits (10.3 A, 9 Nm) into the flash of drives 509-512 |

What ends up in the image:

| Component | Version | Source |
| :--- | :--- | :--- |
| ROS 2 | Jazzy, `ros:jazzy-ros-base` pinned by digest (amd64 and arm64) | official Docker Hub image |
| `candle_ros2` | v2.1.2, `08835c6` | submodule `ROS/src/candle_ros2` |
| CANdle-SDK, including `candletool` | v1.3.1, `a4fb4e1` | submodule inside `candle_ros2` |
| `ambition_control` (`motor_control_node`), `ambition_commons` (launch files, config) | this branch | `ROS/src` |
| `ambition_simulation`, `ambition_remote`, `ambition_communication` | this branch | built only because `ambition_commons` lists them |

## Quick start

Run everything from the repository root, after `git submodule update --init --recursive`.

```bash
docker build -f software/drive/Dockerfile -t ambition/drive:dev .
```

```bash
docker run --rm ambition/drive:dev python3 /ws/test/test_drive_smoke.py
```

```bash
docker run --rm ambition/drive:dev bash /ws/test/test_set_md_limits.sh
```

```bash
docker compose -f software/drive/compose.yaml up --build
```

On the rover, the last command needs the CANdle plugged in over USB and the four MD80 drives powered.

A clean build takes about 3.5-4 minutes on an Apple silicon laptop. The image is 1.43 GB on Jazzy and 1.2 GB on Humble.

## How it works

### Building the image

1. **Base image.** `ros:jazzy-ros-base`, pinned to the multi-arch digest pulled on 2026-11-29, so a rebuild gets the same ROS packages on both amd64 and arm64.
   - The architecture doc (#103) left Jazzy vs Humble open until `candle_ros2` was built at the pinned commit. Both build and pass the smoke test.
   - Jazzy won because its support runs until May 2029, while Humble's ends in May 2027.
   - Going back to Humble is one flag: `--build-arg BASE_IMAGE=ros:humble-ros-base`.
2. **System packages.** `libusb-1.0-0-dev`, since CANdle-SDK talks to the adapter through libusb, and `git`, which the SDK's CMake calls to stamp a version. Without a `.git` it falls back to a placeholder.
3. **Sources.** Only `ROS/src` goes into the image. `Dockerfile.dockerignore` (BuildKit picks it up next to the Dockerfile) keeps everything else out of the build context, including `.git` and any local `build/`, `install/` or `log/`.
4. **Dependencies.** `rosdep install` reads the `package.xml` files and installs whatever the base image is missing.
5. **Build.** `colcon build --packages-up-to ambition_commons` builds `ambition_commons` and everything it depends on. That now includes `candle_ros2`, since `ambition_control/package.xml` lists it. The old routine of building `candle_ros2` first, sourcing it and then building the rest was only needed because that dependency was missing.
6. **candletool.** It gets its own CMake build from the same CANdle-SDK sources. The binary lands in `/usr/local/bin` and its configs in `/etc/candletool`.
7. **Start-up command.** `entrypoint.sh` sources `/opt/ros/$ROS_DISTRO` and `/ws/install`. The default command, `ros2 launch ambition_commons motor_control.launch.py`, starts:
   - the `candle_ros2` node (USB bus, 1 Mbps),
   - `motor_control_node` with `config/motor_control.yaml`.

### Running it

- **Networking.** With `network_mode: host`, DDS discovery works between this container, the other rover containers and the operator station without mapping ports, as #103 asks. `ROS_DOMAIN_ID` comes from the environment and defaults to 0.
- **CANdle access.** The CANdle is a USB device driven through libusb, not a SocketCAN interface, so the `can0` setup from the architecture doc doesn't apply to the drive bus.
  - Compose mounts the host's `/dev/bus/usb` and allows USB character devices with the cgroup rule `c 189:* rmw`.
  - That works without `--privileged`, and a re-plugged CANdle (new device node) is still reachable without restarting the container.
  - The container runs as root, so the host doesn't need a udev rule.
- **Start-up.** `motor_control_node` waits for the `/md/*` services, adds drives 509-512, enables them and switches them to `VELOCITY_PID`.
  - It then sends `max_torque` (9 Nm, the rated torque) and the velocity PID gains from the YAML to every drive on `/md/velocity_command`.
  - Only after that does it act on `/cmd_vel`. Anything that arrives earlier is ignored.
  - From then on every `/cmd_vel` turns into a `/md/motion_command`. If `/cmd_vel` goes quiet for 500 ms, the node sends zero velocity.
- **Start-up failures.** The node exits with a non-zero code in two cases:
  - If `max_torque` isn't between 0 and 18 Nm, or a PID gain is negative or not a number. It checks this before touching any drive.
  - If start-up fails after the drives were enabled (a failed `set_mode`, for example). It disables them again first.
- **Stopping.** `docker stop` sends SIGTERM to `ros2 launch`, which passes SIGINT on to both nodes. Since this PR `motor_control_node` handles the signal itself:
  1. it stops taking `/cmd_vel`,
  2. it sends zero velocity,
  3. it calls `/md/disable`,
  4. then it shuts ROS down.

  Before, rclcpp's own handler closed the ROS context first. The disable call always failed ("Disable service not available"), and the drives kept their last target.
- **If `candle_ros2` exits first.** When it exits before the disable call goes through, the drives should stop on their own CAN watchdog once the polling stops (200 ms by default, per MAB's docs). That part hasn't been checked on hardware.
- **After disabling.** A disabled drive free-wheels, with no holding torque, so on a slope the rover can roll. The original code disables the drives on shutdown. Holding zero velocity instead is an option worth discussing with the team.

## Smoke test without hardware

`test/test_drive_smoke.py` swaps `candle_ros2` for a small fake. The fake answers `/md/add_mds`, `/md/enable`, `/md/disable` and `/md/set_mode`, records `/md/motion_command` and `/md/velocity_command`, and publishes `/cmd_vel`.

The real `motor_control_node` runs against it with the installed `motor_control.yaml`, except that `kv` is changed from 1.0 to 2.0. If the file doesn't reach the node, the wheel speeds come out wrong and the test fails.

| Check | What it shows |
| :--- | :--- |
| installed config exists | `ambition_commons` installs `config/` |
| config has one top-level node key | the YAML is keyed by a node name |
| init sequence, mode, device ids | `add_mds → enable → set_mode(VELOCITY_PID)` for the IDs from the YAML |
| no motion before start-up is done | `/cmd_vel` is already flowing while the fake holds `set_mode` for 0.5 s, and no non-zero command goes out before the torque limit |
| torque limit and PID gains sent once, after `set_mode` | one `/md/velocity_command` with `max_torque` and the gains from the YAML for every drive |
| `cmd_vel → wheels` (3 cases) | the `[v_left, −v_right, v_left, −v_right]` mapping, worked out from the YAML values, including the saturation caused by `wheel_base: 10.0` |
| watchdog zeroes velocity | a zero command 0.5-0.6 s after the last `/cmd_vel` |
| SIGINT while driving | zero velocity right away (well before the watchdog would fire), no motion after that, `/md/disable` called, exit code 0 |
| start-up failures (5 runs) | `max_torque` 19 or NaN, `vel_pid_kp` -1, `vel_pid_windup` NaN: non-zero exit and no drive touched; a failing `set_mode`: non-zero exit and the drives disabled again |

`test/test_set_md_limits.sh` runs `set_md_limits.sh` against a fake `candletool` that logs every call and can crash (exit code 139) or report an error. It covers 12 cases:
- the full write, save and read-back on four drives and on one,
- a declined confirmation and missing input,
- values out of range or not numbers,
- a crash and an error on the first call,
- `--yes`.

Results from the runs done for this PR, all on the arm64 image (Docker on Apple silicon):

| Variant | Result |
| :--- | :--- |
| this branch, Jazzy, two runs | smoke test 21/21 both times, script test 12/12. No motion before start-up; watchdog zero 0.57-0.62 s after the last `/cmd_vel`; zero 2-9 ms after SIGINT; every start-up failure exits with 1 |
| this branch, Humble (`--build-arg BASE_IMAGE=ros:humble-ros-base`), two runs | smoke test 21/21 both times, script test 12/12. Watchdog 0.52-0.60 s, zero 5-84 ms after SIGINT |
| node and script before the review fixes | smoke test 15/21: 10 non-zero commands before the torque limit, NaN and a negative gain accepted, exit code 0 after a rejected config. Script test 4/12: no confirmation, no bounds, exit code 139 ignored |
| installed YAML with the old `/motor_control` key | the wheel check fails with `[1.0, …]` instead of `[2.0, …]`, so the file was ignored |
| config not installed (old `CMakeLists.txt`) | fails at "installed config exists" |
| `motor_control_node.cpp` from `devel`, with the earlier 13-check version of the test | 11/13: no zero velocity and no `/md/disable` after SIGINT |
| node before the torque limit was added, with the earlier 16-check version | 13/16: the three torque checks fail |
| `devel` before this PR | the image doesn't build: `ambition_control` can't find `candle_ros2` |

## Reading and setting the drive limits (needs the rover)

Read the current values first and keep the output:

```bash
docker compose -f software/drive/compose.yaml run --rm drive /ws/tools/read_md_limits.sh | tee md_limits.txt
```

```bash
docker compose -f software/drive/compose.yaml run --rm -v "$PWD/md_configs:/out" drive candletool md --id 509 config download /out/md509.cfg
```

Then write the nominal limits (`motorIMax` 10.3 A, `maxTorque` 9 Nm) into flash.
- The script shows what it is about to write and waits for `yes`; `--yes` skips the question.
- It refuses currents outside (0, 22.3] A, torques outside (0, 18] Nm (the datasheet peaks) and drive IDs that aren't numbers.
- It stops at the first `candletool` failure. That covers both a non-zero exit code (without a CANdle, `candletool` crashes with 139) and an error message, since `candletool` sometimes reports a failure with exit code 0.
- It reads the values back at the end.
- `MD_IDS`, `MAX_CURRENT` and `MAX_TORQUE` override the defaults.

```bash
docker compose -f software/drive/compose.yaml run --rm drive /ws/tools/set_md_limits.sh
```

Section 3.1 of the audit explains the values, and section 7 lists the registers and how to make sense of the results.

## How this lines up with #103

| Item | Now | Target in #103 | Status |
| :--- | :--- | :--- | :--- |
| Velocity input | `/cmd_vel` (`geometry_msgs/Twist`), straight from teleop | output of `twist_mux`: `/estop_lock` > `/cmd_vel_teleop` (dead-man) > `/cmd_vel_nav` | missing, next T2 step |
| Wheel state output | `/md/joint_states` (`sensor_msgs/JointState`, names `Joint 509`…`Joint 512`, `effort` is torque in Nm) | input for the odometry in `ctr_drive` | available; odometry isn't in this image yet (T3) |
| Driver interface (internal) | `/md/motion_command`, `/md/add_mds`, `/md/enable`, `/md/disable`, `/md/set_mode`; `/md/velocity_command` unused | stays inside the container | ok |
| Parameters | `ambition_commons/config/motor_control.yaml` (`kv`, `kw`, `v_max`, `wheel_base`, `wheel_radius`, `device_ids`, `max_torque`, `vel_pid_*`) | one geometry YAML shared by drive and odometry | missing (T3); `wheel_base: 10.0` m needs a measured value |
| Stopping | 500 ms watchdog; zero velocity and disable on SIGINT/SIGTERM | dead-man and E-Stop zero the commands in under 200 ms | partly done |
| Container | one container, host network, no `--privileged`, ROS version pinned | same | done (Jazzy) |
| Tests without hardware | smoke test against a fake driver | required by rule 4 | done |

## What's not covered

- Nothing has run against real hardware yet: the CANdle over USB, `candletool` and `set_md_limits.sh` against the drives, the torque limit sent by the node, stopping the real rover.
- Only the arm64 image was built and tested. The base image is multi-arch, but the amd64 build hasn't been run.
- Two known problems in `motor_control_node` are left for the next T2 step:
  - a wrong number of `device_ids` makes the constructor return early, after which `init()` dereferences null clients,
  - `init()` still waits for the `/md/*` services without an overall timeout; a signal does interrupt it now.
- Odometry (`joint_state_odometry`) and teleop (`joy`, `teleop_twist_joy`) aren't part of this image.
