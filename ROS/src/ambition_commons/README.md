# ambition_commons

## Launch files

- `description` - robot description for simulation.
- `motor_control` - launches `md_node_launch` and runs `motor_control`.
- `teleop_vel` - starts joystick input, teleoperation and gamepad safety nodes.

## Config

- `motor_control` - parameter file loaded by `motor_control.launch.py`.

## Gamepad teleoperation

### Supported controller

- Controller: **8BitDo Ultimate 2.4G Wireless Controller**.
- Controller mode: **X-mode**.
- Supported connections:
  - USB connection.
  - 2.4 GHz wireless receiver.

### Controller mapping

| Input | Function |
|---|---|
| Left stick vertical (axis 1) | Linear velocity |
| Right stick horizontal (axis 3) | Angular velocity |
| Button 5 (ROS Joy index) | Safety / enable button |

The safety button must be held to enable movement.

### Launching

Start teleoperation with:

```bash
ros2 launch ambition_commons teleop_vel.launch.py
```
### Testing

Monitor velocity commands in another terminal:

```bash
ros2 topic echo /cmd_vel
```

Check the following:

1. Without pressing the safety button, velocity commands should remain zero.
2. Hold button 5 and move the sticks. Velocity commands should be published.
3. Release button 5. Velocity commands should return to zero.
4. Disconnect the controller while moving. The watchdog should publish zero velocity.
5. Reconnect the controller. Control should remain disabled until button 5 is released and pressed again.

### Testing status

Tested locally on Linux with the 8BitDo Ultimate 2.4G Wireless Controller:

- USB connection.
- 2.4 GHz wireless connection.
- Safety button behavior.
- Zero velocity after USB disconnection.
- Zero velocity after turning off the controller while the wireless receiver remained connected.
- Reconnection and recovery after releasing and pressing the safety button again.

**Not tested:** integration with the physical rover and motor response on the rover.
