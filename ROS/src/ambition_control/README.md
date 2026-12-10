# Motor Control Node

## Overview
`motor_control` is a node that converts requested velocity into individual motor velocities and sends them to motor drivers via `candle_ros2`.

## Features
- Motor initialization
- Conversion from linear & angluar velocity to wheel velocities
- Publishing motor velocities
- Torque limit and velocity PID gains sent to every drive at start-up
- Watchdog: zero velocity when no `/cmd_vel` arrives for 500 ms
- On SIGINT/SIGTERM: zero velocity, then `/md/disable`, then shutdown


## Node info
- Subscribes to `/cmd_vel` (`geometry_msgs/msg/Twist`)
- Publishes to `/md/motion_command` (`candle_ros2/msg/MotionCmd`)
- Publishes to `/md/velocity_command` (`candle_ros2/msg/VelocityPidCmd`), once at start-up
- Services:
    - `/md/add_mds`
    - `/md/enable`
    - `/md/set_mode`
    - `/md/disable`


## Parameters
- `kv` (double, default: `1.0`)  
  Linear velocity scaling factor.

- `kw` (double, default: `1.0`)  
  Angular velocity scaling factor.

- `v_max` (double, default: `10.0`)  
  Maximum wheel velocity (rad/s).

- `wheel_base` (double, default: `10.0`)  
  Distance between left and right wheels.

- `device_ids` (int64 array, default: `[509, 510, 511, 512]`)  
  Motor device IDs (must contain exactly 4 values).

- `max_torque` (double, default: `9.0`)  
  Torque limit per wheel (Nm), written to each drive's `maxTorque` at start-up. 9 Nm is the AK80-9 rated torque. The node exits with an error for a value outside (0, 18] or NaN.

- `vel_pid_kp`, `vel_pid_ki`, `vel_pid_kd`, `vel_pid_windup` (double, defaults: `0.35`, `0.5`, `0.0`, `1.5`)  
  Velocity PID gains. candle_ros2 writes them in the same message as `max_torque`. The defaults are MAB's values for the AK80-9. They must be finite and >= 0.

`/cmd_vel` is ignored until start-up has finished. If start-up fails, the node exits with a non-zero code, after disabling the drives if it had already enabled them.