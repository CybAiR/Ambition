# Drive limits audit: AK80-9 motors and MD80 drivers (#104)

Written on 2026-11-29 for issue #104 (T2). It covers things the issue asks for:
- which repository, branch and documentation the drive work is based on,
- whether anything limits motor current or torque,
- a first container for the drive stack (`software/drive/`),
- changing the limits to the nominal values from the datasheet.

None of this was checked on the rover; there was no access to the hardware. Every value comes from the code, config files or MAB's documentation, and section 7 lists what still has to be measured. Sections 1-7 answer the issue, and section 8 is extra background.

## 1. Answers to the issue tasks

| Task | Answer                                                                                                                                                                                                                                                                                                                                                                                                                         |
| :--- |:-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| Identify the target repository, branch and controller documentation | `CybAiR/Ambition`, branch `devel`: `ROS/src/ambition_control` (node), `ROS/src/ambition_commons` (launch and config), submodule `ROS/src/candle_ros2` at v2.1.2 (`08835c6`) with CANdle-SDK v1.3.1 (`a4fb4e1`). Documentation is listed in section 2.                                                                                                                                                                          |
| Are max current / max torque set or clamped in ROS 2 code, config or controller parameters? | **Not in ROS 2 on `devel`.** The code clamps only wheel velocity (±10 rad/s). Current and torque limits exist only in the MD80 non-volatile configuration, and the values on the rover's drives are unknown (section 7). With the vendor's default velocity-PID gains, a stalled wheel gets about 4.3-5 Nm, well below the 15 Nm torque limit, so the PID gains, not the limits, are the likely bottleneck when turning in place (section 5.2). As the PM asked, this PR sets the datasheet's nominal values: 9 Nm from the node at every start, and 9 Nm plus 10.3 A in the drives' flash through a script that still has to be run on the rover (section 3.1). |
| Initial containerization / interface alignment (T2) | `software/drive/`: Dockerfile, compose file, hardware-free smoke test, candletool. Details and the comparison with PR #103 are in `software/drive/README.md`.                                                                                                                                                                                                                                                                  |

## 2. Sources

| What | Where |
| :--- | :--- |
| Motor datasheet values | issue #104 (taken from a datasheet screenshot) |
| Earlier in-place turning tests | issue #88, comments from 2026-05-18 and 2026-05-20 |
| Drive node | `ROS/src/ambition_control/src/motor_control_node.cpp` (devel) |
| Drive parameters | `ROS/src/ambition_commons/config/motor_control.yaml` |
| Teleop parameters | `ROS/src/ambition_commons/launch/teleop_vel.launch.py` |
| MD80 ROS driver | `ROS/src/candle_ros2/src/md_node.cpp`, `srv/`, `msg/` (v2.1.2) |
| MD80 register map | `ROS/src/candle_ros2/CANdle-SDK/commons/shared_data/md_types.hpp` |
| MAB config for AK80-9 | `mabrobotics/motor_configs`: `CubeMars/AK/AK80-9.cfg` at `47cb29a` (before the 2026-10-02 cleanup) and `CubeMars/AK80-9.cfg` at `8a8ad3c` (current) |
| Motion controllers and the PID code | MAB docs, *MD / Motion* (`MD/motion.html`) |
| Safety limits, watchdog, current formula | MAB docs, *MD / Safety* (`MD/safety.html`) |
| candletool commands | `ROS/src/candle_ros2/CANdle-SDK/candletool/src/md_cli.cpp`, MAB docs *CANdleTool* |

MAB docs: https://mabrobotics.github.io/MD80-x-CANdle-Documentation/

## 3. Where a limit can be set

| Layer | Velocity | Torque | Current | Set in Ambition today |
| :--- | :--- | :--- | :--- | :--- |
| teleop launch | 1.5 m/s, 1.0 rad/s (stick scale) | - | - | yes |
| `motor_control_node` / `motor_control.yaml` | `v_max` = 10 rad/s per wheel | `max_torque` = 9 Nm (this PR) | - | velocity on `devel`; torque since this PR |
| candle_ros2 `SetLimits.srv` | defined | defined | - | no: the type exists, but `md_node.cpp` (v2.1.2) never registers a service for it |
| candle_ros2 `/md/velocity_command` (`VelocityPidCmd`) | - | `max_output` goes into the `maxTorque` register (`md_node.cpp:205`) | - | not on `devel`; since this PR the node sends it once after `set_mode` |
| MD80 registers (flash, via candletool) | `maxVelocity` (0x113) | `maxTorque` (0x112), velocity PID `motorVelPidKp/Ki/Kd/Windup` (0x040-0x044) | `motorIMax` (0x016) | unknown; `set_md_limits.sh` (this PR) writes 9 Nm and 10.3 A, not run yet |

Until this PR the drive config wasn't loaded at all:
- the YAML key was `/motor_control`, while the node is called `motor_control_node`,
- `ambition_commons` didn't install `config/`.

The values in the file match the defaults in the code, so the rover behaved the same either way. Any change made to that file, though, would have been silently ignored.

### 3.1 Nominal limits

This PR sets the nominal values (9 Nm rated torque and 10.3 A rated current) from the datasheet in two places.

**From ROS, at every start.** `motor_control_node` sends `max_torque` from `motor_control.yaml` (9.0 Nm) to every drive through `/md/velocity_command`, once, right after `set_mode`.
- candle_ros2 writes the velocity PID gains from that same message. So the YAML now carries the gains too: MAB's defaults for the AK80-9 (kp 0.35, ki 0.5, kd 0, windup 1.5).
- If the drives had other gains saved in flash, the node overrides them.
- The node refuses to start, with a non-zero exit code, if `max_torque` isn't between 0 and 18 Nm (the peak torque) or a gain is negative or not a number.
- `/cmd_vel` is ignored until the limit has gone out, so the drives never move on the old limit.
- A value written this way isn't saved to flash, which is why it goes out at every start.

**Into the drives' flash.** `software/drive/tools/set_md_limits.sh` writes `motorIMax` = 10.3 A and `maxTorque` = 9 Nm into each drive and saves them.
- It's the only way to set the current limit, because candle_ros2 has no path for it.
- It asks for confirmation before writing, and refuses values above the datasheet peaks (22.3 A, 18 Nm).
- It stops at the first failing `candletool` call.
- It needs the rover and hasn't been run yet.

What this changes in practice:
- With Kt 0.091-0.095, 10.3 A is 8.4-8.8 Nm at the output, so the current limit cuts in a little before the 9 Nm torque limit.
- The cap drops from 15 Nm to about 8.4-9 Nm. With the vendor gains a stalled wheel only gets 4.25-5 Nm anyway (5.2), so turning in place won't get worse until the PID is tuned. After tuning, the nominal limits leave half of the 18 Nm peak unused.

## 4. Reference values

| Parameter | Datasheet (#104) | #88 (2026-05-18) | MAB cfg `47cb29a` (before 2026-10-02) | MAB cfg `8a8ad3c` (now) |
| :--- | :--- | :--- | :--- | :--- |
| Rated voltage | 48 V | - | - | - |
| Rated current | 10.3 A | - | - | 12.0 A |
| Peak current / `max current` | 22.3 A | 20 A | 20 A | 20 A |
| Rated torque | 9 Nm | 9 Nm | - | 9.0 Nm |
| Peak torque | 18 Nm | 18 Nm | - | - |
| Torque constant Kt (motor side) | - | 0.105 Nm/A | 0.091 Nm/A | 0.095 Nm/A |
| Gear ratio | 9:1 | 9:1 | 0.11111 | 0.11111 |
| `max torque` | - | 15 Nm | 15 Nm | 15 Nm |
| `max velocity` | - | 500 rad/s | 500 rad/s | 500 rad/s |
| Shutdown temperature | - | 80 °C | 80 °C | - |
| Velocity PID kp / ki / kd | - | - | 0.35 / 0.5 / 0.0 | 0.35 / 0.5 / - |
| Velocity PID windup | - | 1.5 | 1.5 | 1.5 |
| Velocity PID max out | - | 10.0 | 10.0 | - |
| Motor temperature sensor | none | - | - | - |

Working Kt back from the datasheet gives:
- 9 / (9 × 10.3) = 0.097 Nm/A at rated load,
- 18 / (9 × 22.3) = 0.090 Nm/A at peak.

That fits the 0.091-0.095 in the config files. 0.105 would overstate the torque by 10-15 %.

## 5. Are the limits ever reached?

### 5.1 Current and torque

MAB gives the current limit as `I = τ · (1/Gr) / Kt`, with Gr = 9 for a 9:1 gearbox. Turned around, that is `τ_out = 9 · Kt · I`.

| Kt [Nm/A] | Torque at `motorIMax` = 20 A | Current at `maxTorque` = 15 Nm | Current at rated 9 Nm | Current at peak 18 Nm |
| :--- | :--- | :--- | :--- | :--- |
| 0.091 | 16.38 Nm | 18.32 A | 10.99 A | 21.98 A |
| 0.095 | 17.10 Nm | 17.54 A | 10.53 A | 21.05 A |
| 0.105 (#88) | 18.90 Nm | 15.87 A | 9.52 A | 19.05 A |

For example, with Kt = 0.091: 9 × 0.091 × 20 = 16.38 Nm, and 15 / (9 × 0.091) = 18.32 A.

The torque limit (15 Nm, roughly 17.5-18.3 A) kicks in before the 20 A current limit does. With the vendor config a wheel can get at most 15 Nm, about 83 % of the 18 Nm peak. The current limit only matters if someone raises `maxTorque`.

With the nominal limits from 3.1 it's the other way round: 10.3 A gives 9 × 0.091 × 10.3 = 8.44 Nm to 9 × 0.095 × 10.3 = 8.81 Nm, just under the 9 Nm torque limit.

### 5.2 What the velocity PID gives a stalled wheel

MAB publishes the controller code. Every cycle it does:

```text
e          = ω_target − ω
integrator = clamp(integrator + e·dt, −windup, +windup)
τ_cmd      = clamp(kp·e + ki·integrator + kd·de/dt, −max_out, +max_out)
```

Take a wheel that gets stuck during an in-place turn, so ω = 0. The node asks for 10 rad/s, because almost every rotation command ends up at the clamp (see 8.2). With the vendor gains (kp 0.35, ki 0.5, kd 0, windup 1.5):

1. P term: 0.35 × 10 = 3.50 Nm.
2. The integrator hits the windup clamp of 1.5 after 1.5 / 10 = 0.15 s, so the I term tops out at 0.5 × 1.5 = 0.75 Nm.
3. There is no D term.
4. Total: 3.50 + 0.75 = 4.25 Nm. That is under the PID's own max out (10 Nm) and under `maxTorque` (15 Nm), so no limit is involved at all.

The text on the same page describes windup as the maximum output of the integral part. If that is what the firmware actually does, the I term is 1.5 Nm and the total is 5.0 Nm. Both readings are in the table:

| ω_target [rad/s] | P [Nm] | τ, code reading [Nm] | τ, text reading [Nm] | time to windup [s] |
| :--- | :--- | :--- | :--- | :--- |
| 2 | 0.70 | 1.45 | 2.20 | 0.75 |
| 5 | 1.75 | 2.50 | 3.25 | 0.30 |
| 10 | 3.50 | 4.25 | 5.00 | 0.15 |

Either way it comes to 4.25-5 Nm. That is about a quarter of the 18 Nm peak, a third of the 15 Nm limit and half of the rated 9 Nm, and the current is only around 5-6 A.

If the drives really run on these gains, a stalled wheel never gets more than 4-5 Nm, and raising the limits wouldn't help. That lines up with the comment in #88 that the PID might need tuning. It stays a hypothesis until someone measures it.

To give a sense of scale (not a suggested value): getting 15 Nm out of a 10 rad/s error would take kp ≈ (15 − 0.75) / 10 = 1.43. Real gains should come from MAB's tuning procedure: kp first with ki and kd at zero, then ki with windup around 1. MAB also says the default gains come back at every power-up, so the gains active on the rover need to be read from the drives, not assumed.

## 6. Findings

1. On `devel`, nothing in the Ambition ROS 2 code or config limits current or torque. Only wheel speed is clamped (±10 rad/s).
2. The current and torque limits live only in the MD80 flash. Their values on the rover are unknown; MAB's default is 15 Nm and 20 A.
3. With the vendor PID gains a stalled wheel probably gets only 4-5 Nm, so the gains are the bottleneck, not the limits (5.2, 8.3).
4. candle_ros2 v2.1.2 has no service for limits. The only way to cap torque from ROS is `max_output` in `/md/velocity_command`, and that overwrites the global `maxTorque` register.
5. The drive config was never loaded (wrong YAML key, `config/` not installed). This PR fixes that, along with the missing `candle_ros2` dependency in `ambition_control/package.xml` that broke a one-step build.
6. This PR sets the nominal limits the PM asked for: 9 Nm from the node at every start, and 10.3 A plus 9 Nm in flash once `set_md_limits.sh` has been run on the rover (3.1).

## 7. To measure on the rover

None of this has been done yet. The image built from `software/drive/` already contains `candletool`, so nothing has to be installed on the host.

1. Build the image and plug the CANdle in over USB (see `software/drive/README.md`).
2. Read the limit registers of all four drives and keep the output:
   `docker compose -f software/drive/compose.yaml run --rm drive /ws/tools/read_md_limits.sh | tee md_limits.txt`
3. Download the full config of each drive:
   `docker compose -f software/drive/compose.yaml run --rm -v "$PWD/md_configs:/out" drive candletool md --id 509 config download /out/md509.cfg` (then 510-512).
4. Write the nominal limits (3.1). The script asks for `yes` before writing and reads the values back at the end:
   `docker compose -f software/drive/compose.yaml run --rm drive /ws/tools/set_md_limits.sh`
5. Run a turning test while recording `ros2 bag record /cmd_vel /md/motion_command /md/joint_states`, and look at where `effort` (torque) levels off on a stalled wheel:
   - around 4-5 Nm points at the PID (5.2),
   - around 8.4-9 Nm points at the nominal limits,
   - around 15 Nm means the old `maxTorque` is still active, so step 4 or the node's start-up message didn't take,
   - anything else means the real gains from step 2 are needed to work it out.

   Measure the battery current at the same time with a clamp meter (Electro).
6. Measure the wheel radius, track W, wheelbase L and the rover's mass, and redo 8.2 and 8.3 with the real numbers.

Results to fill in:

| Register | 509 | 510 | 511 | 512 |
| :--- | :--- | :--- | :--- | :--- |
| motorKt | | | | |
| motorGearRatio | | | | |
| motorIMax | | | | |
| maxTorque | | | | |
| maxVelocity | | | | |
| motorVelPidKp / Ki / Kd / Windup | | | | |
| motorTorqueBandwidth | | | | |
| canWatchdog | | | | |
| motorThermistorType / motorShutdownTemp | | | | |

## 8. Background (not part of the issue)

Things that came up along the way. They aren't needed to close #104, but they matter for the next T2 and T3 steps.

### 8.1 Drive chain

- `gamepad → joy_node → teleop_twist_joy → /cmd_vel → motor_control_node → /md/motion_command → candle_ros2 → CANdle (USB) → MD80 ×4 → AK80-9 ×4`
- Teleop scales the stick to 1.5 m/s and 1.0 rad/s. `require_enable_button` is off, so there is no dead-man button.
- `motor_control_node`:
  - computes `v_l,r = (kv·v ∓ (B/2)·kw·w) / r`,
  - clamps each side to ±`v_max`,
  - sends `[v_l, −v_r, v_l, −v_r]` to 509-512 (509 and 511 are the left wheels),
  - on `devel` never sends limits or PID gains; since this PR it sends `max_torque` and the gains once at start-up.
- candle_ros2 polls every drive at 200 Hz and publishes `/md/joint_states` (`effort` is torque in Nm).
- The MD80 applies its limits in this order, lowest priority first: `maxVelocity`, velocity PID, `maxTorque`, `motorIMax`, then the driver's own hardware limit. Torque and velocity are measured after the 9:1 gearbox.

### 8.2 Kinematics and geometry

- With `wheel_base: 10.0` m and r = 0.105 m, rotation saturates at |w| ≥ 0.21 rad/s. Only the first 21 % of the stick's turning range does anything; full stick asks for 47.6 rad/s per wheel.
- With a 0.9 m track (the odometry config, not verified) that point would move to 2.33 rad/s.
- The speed cap is 10 rad/s × 0.105 m = 1.05 m/s. The top 30 % of the stick (up to 1.5 m/s) does nothing.
- Clamping each side on its own bends combined commands. At v = 1 m/s and w = 0.1 rad/s the wheel-speed ratio should be 3.0 but comes out as 2.1 after the clamp, so the rover turns wider than asked.
- The geometry differs from file to file:
  - drive: radius 0.105 m, track 10.0 m, left wheels 509/511,
  - odometry YAML: 0.2 m, 0.9 m, left wheels 509/510,
  - odometry code defaults: 0.105 m, 2.0 m.

### 8.3 Torque needed to turn in place

- Rough model: flat ground, the same load on every wheel, simple Coulomb friction, no rolling resistance. Real soil only adds to this, so treat it as a lower bound. The rover's mass, wheelbase L and track W aren't in the repo.
- While turning steadily, each wheel's friction force points along its radius, and the wheel has to supply the part along its own axis: `τ_req = (μ·m·g·r/4) · L / sqrt(L² + W²)`.
- With μ = 0.6 and L = W (both guesses), that is 0.109 Nm per kg at r = 0.105 m and 0.208 Nm per kg at r = 0.2 m. A 50 kg rover needs 5.5 or 10.4 Nm per wheel.
- Heaviest rover that can still turn:

  | Torque per wheel | r = 0.105 m | r = 0.2 m |
  | :--- | :--- | :--- |
  | 4.25-5 Nm (PID-limited) | 39-46 kg | 20-24 kg |
  | 8.4-9 Nm (nominal limits, 3.1) | 77-82 kg | 41-43 kg |
  | 15 Nm (MAB default `maxTorque`) | 137 kg | 72 kg |

### 8.4 Stopping and protection

- The watchdog sends zero velocity 0.5-0.6 s after the last `/cmd_vel` (the smoke test measures it). PR #103 wants the dead-man under 200 ms, so that isn't met yet.
- On SIGINT or SIGTERM the node used to leave the drives enabled with their last target, because the disable call always failed. This PR fixes it: the node now stops taking `/cmd_vel`, sends zero velocity and disables the drives.
- If `motor_control_node` crashes or hangs, the drives keep their last target. candle_ros2 keeps polling at 200 Hz, so the MD80's own 200 ms CAN watchdog never trips. This comes from reading the code, not from the hardware.
- The motor has no thermistor, so nothing protects the windings. Holding 15 Nm takes 17.5-18.3 A, about 1.7× the rated current. With the nominal limits from 3.1 the current stays at or below the rated 10.3 A.

### 8.5 Suggested next steps

- Tune the velocity PID with MAB's procedure, on a stand first. The gains now live in `motor_control.yaml`.
- If turning in place still fails after tuning, revisit the nominal limits with Electro/Power (no thermistor, connector ratings).
- Measure the geometry, keep it in one YAML shared with the odometry and fix the wheel-side mapping (T3).
- Add a stop path that doesn't depend on `motor_control_node`: E-Stop plus a dead-man under 200 ms (next T2 step).
- Check whether a newer candle_ros2 has the `SetLimits` service (not checked).
