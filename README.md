# Drill System Module — STM32L432KC Firmware + ROS 2 Humble Package

[![ROS 2](https://img.shields.io/badge/ROS_2-Humble-22314E?logo=ros&logoColor=white)](https://docs.ros.org/en/humble/)
[![MCU](https://img.shields.io/badge/MCU-STM32L432KCUx_(Nucleo--L432KC)-03234B?logo=stmicroelectronics&logoColor=white)](https://www.st.com/)
[![Transport](https://img.shields.io/badge/Current_Transport-ASCII_UART_(115200_8N1)-007ACC)]()
[![Target Bus](https://img.shields.io/badge/Target_Bus-CAN_500_kbps_(CANable)-orange)]()

This repository contains the software for the soil sampling (drill) subsystem designed for a planetary rover:
1. **`Software/Control/`** — microcontroller firmware for **STM32L432KCUx (NUCLEO-L432KC)** developed in **STM32CubeIDE** (C, HAL), controlling the spindle and feed motors, limit switches, and the communication protocol.
2. **`ROS/drill_control/`** — **ROS 2 Humble** package (C++ / Python) integrating the microcontroller driver with the onboard computer (PC), providing gamepad teleoperation, system state monitoring, and automated drilling sequences.

> **Note:** The current version of this repository is an intermediate stage. The final target architecture will use **CAN bus** communication between the onboard PC and the microcontroller via a **CANable** USB-to-CAN adapter.

---

## Table of Contents
1. [Hardware and Communication Architecture](#1-hardware-and-communication-architecture)
2. [Repository Structure](#2-repository-structure)
3. [Part 1: STM32 Firmware (`Software/Control/`) — Hardware, Pinout, and Build](#3-part-1-stm32-firmware-softwarecontrol--hardware-pinout-and-build)
4. [UART Communication Protocol (`ICD_DRILL v1.0`)](#4-uart-communication-protocol-icd_drill-v10)
5. [Part 2: ROS 2 Package (`ROS/drill_control/`) — Installation and Usage](#5-part-2-ros-2-package-rosdrill_control--installation-and-usage)
6. [ROS 2 Interfaces (Topics, Services, Actions)](#6-ros-2-interfaces-topics-services-actions)
7. [Gamepad Button Mapping (Teleoperation & Safety)](#7-gamepad-button-mapping-teleoperation--safety)
8. [Target CAN Bus Integration (`CANable` / `SocketCAN`)](#8-target-can-bus-integration-canable--socketcan)

---

## 1. Hardware and Communication Architecture

The drilling subsystem consists of **3 actuators** and **4 limit switches** operating in an open-loop configuration (without motor encoders):
* **Spindle (Drill) Drive:** DC motor driven by a **BTS7960** H-bridge motor driver (`RPWM`, `LPWM`, `R_EN`, `L_EN` — reverse rotation `REVERSE` is disabled by default for mechanical safety).
* **Axis 1 (`AXIS1` — vertical feed of the entire drill module):** stepper motor controlled via `STEP / DIR / EN` signals + 2 limit switches (`AXIS1_UP`, `AXIS1_DOWN`).
* **Axis 2 (`AXIS2` — independent vertical feed of the drill bit):** stepper motor controlled via `STEP / DIR / EN` signals + 2 limit switches (`AXIS2_UP`, `AXIS2_DOWN`).

### Current and Target Communication Pipeline
```text
[Gamepad] ──(USB)──> [joy_node] ──> [joy_teleop_node] ──> [drill_driver_node (ROS 2)]
                                                                   │
                 ┌─────────────────────────────────────────────────┴──────────────────────────────────────────┐
                 ▼ (CURRENT STAGE — implemented in code)                                                      ▼ (TARGET STAGE — defined in CAN ICD)
      ASCII UART over USB (/dev/ttyACM0, 115200 8N1)                                             USB-CAN Adapter (CANable / CandleLight -> can0, 500 kbps)
                 │                                                                                            │
                 ▼                                                                                            ▼
    [ST-Link VCP -> USART2 (PA2/PA15)]                                                       [CAN Transceiver -> CAN1 (PA11/PA12)]
                 │                                                                                            │
                 └──────────────────────────> [STM32L432KCUx (NUCLEO-L432KC)] <───────────────────────────────┘
                                                           │
                              ┌────────────────────────────┼────────────────────────────┐
                              ▼                            ▼                            ▼
                    [BTS7960 H-Bridge]          [Stepper Driver 1]           [Stepper Driver 2]
                     (Drill DC Motor)            (Axis 1: up/down)            (Axis 2: up/down)
```

---

## 2. Repository Structure

```text
.
├── Software/
│   └── Control/                              # STM32CubeIDE Project (STM32L432KCUx)
│       ├── Control.ioc                       # STM32CubeMX peripheral configuration
│       └── Core/
│           ├── Inc/
│           │   ├── drill_config.h            # Pin definitions, step rates, and REVERSE lock flag
│           │   ├── drill_system.h            # Drill system state machine and ESTOP handling
│           │   ├── motors.h                  # BTS7960 and stepper motor control interface
│           │   ├── limits.h                  # 4 limit switches handling
│           │   ├── uart_protocol.h           # ASCII UART command parser
│           │   └── can_protocol.h            # CAN protocol skeleton (in preparation)
│           └── Src/
│               ├── main.c                    # HAL initialization (CAN1, TIM1/2/15/16, USART2) & main loop
│               ├── drill_system.c            # Axis motion logic, limit switch checks, WATCH telemetry
│               ├── motors.c                  # PWM generation for BTS7960 and STEP pulses
│               ├── limits.c                  # Limit switch reading and debouncing
│               └── uart_protocol.c           # Implementation of all 19 ICD_DRILL v1.0 commands
│
└── ROS/
    └── drill_control/                        # ROS 2 Humble Package (ament_cmake)
        ├── action/
        │   └── DrillCycle.action             # Automated drilling cycle action definition
        ├── config/
        │   ├── drill_params.yaml             # Serial port parameters (/dev/ttyACM0, 115200)
        │   └── joy_teleop.yaml               # Gamepad button and axis mapping configuration
        ├── docs/
        │   └── ICD_DRILL_v1.0.md             # UART Interface Control Document (ICD)
        ├── launch/
        │   ├── drill_bringup.launch.py       # Production launch (physical STM32 + gamepad)
        │   └── drill_sim.launch.py           # Simulation launch (PTY virtual emulator + driver)
        ├── msg/
        │   └── DrillStatus.msg               # Telemetry message for drill state and limit switches
        ├── scripts/
        │   ├── setup_virtual_uart.sh         # Standalone virtual STM32 port launcher
        │   ├── stm32_virtual_emulator.py     # Nucleo-L432KC emulator (19 commands + axis kinematics)
        │   └── test_uart_protocol.sh         # Automated integration test for all 19 commands
        ├── srv/
        │   └── SendRawCommand.srv            # Service for sending raw ASCII commands
        ├── src/
        │   ├── drill_driver_node.cpp         # Multi-threaded UART driver (POSIX termios) + Action Server
        │   └── joy_teleop_node.cpp           # Teleoperation node with Deadman Switch (LB) safety
        ├── CMakeLists.txt
        └── package.xml
```

---

## 3. Part 1: STM32 Firmware (`Software/Control/`) — Hardware, Pinout, and Build

### Microcontroller and Peripherals
* **Development Board:** STMicroelectronics **NUCLEO-L432KC**
* **Microcontroller:** **STM32L432KCUx** (ARM Cortex-M4, 80 MHz, 256 KB Flash, 64 KB SRAM)
* **Peripherals configured in `Control.ioc`:**
  * `USART2` (`PA2` TX, `PA15` RX) — connected to the onboard ST-Link V2-1 programmer (exposed on Linux as `/dev/ttyACM0`), baud rate **115200 bps**, 8N1.
  * `CAN1` (`PA11` RX, `PA12` TX) — **500 kbps** CAN bus interface (for external CAN transceiver / CANable module).
  * `TIM1` / `TIM2` / `TIM15` / `TIM16` — PWM generation for the BTS7960 driver and `STEP` pulse generation for the stepper motors.

### Pin Mapping (STM32L432KCUx Pinout)

| Module / Function | Signal | STM32 Pin | Nucleo Label | Description |
| :--- | :--- | :---: | :---: | :--- |
| **UART Communication** | `USART2_TX` | `PA2` | `A7` (ST-Link) | ASCII frame transmission to PC |
| **UART Communication** | `USART2_RX` | `PA15` | (ST-Link VCP) | ASCII command reception from PC |
| **CAN Bus** | `CAN1_RX` / `TX` | `PA11` / `PA12` | `D10` / `D2` | 500 kbps CAN interface (target stage) |
| **Drill (BTS7960)** | `BTS_RPWM` | `PA8` (`TIM1_CH1`) | `D9` | Forward rotation PWM (`FORWARD`) |
| **Drill (BTS7960)** | `BTS_LPWM` | `PA9` (`TIM1_CH2`) | `D1` | Reverse rotation PWM (`REVERSE`) |
| **Drill (BTS7960)** | `BTS_R_EN` | `PA10` | `D0` | Right half-bridge enable |
| **Drill (BTS7960)** | `BTS_L_EN` | `PB0` | `D3` | Left half-bridge enable |
| **Axis 1 (Module Feed)** | `AX1_STEP` | `PA0` (`TIM2_CH1`) | `A0` | Stepper motor 1 step pulses |
| **Axis 1 (Module Feed)** | `AX1_DIR` | `PA1` | `A1` | Axis 1 direction (`UP`/`DOWN`) |
| **Axis 1 (Module Feed)** | `AX1_EN` | `PA3` | `A2` | Axis 1 driver enable |
| **Axis 2 (Drill Feed)** | `AX2_STEP` | `PA6` (`TIM16_CH1`) | `A5` | Stepper motor 2 step pulses |
| **Axis 2 (Drill Feed)** | `AX2_DIR` | `PA7` | `A6` | Axis 2 direction (`UP`/`DOWN`) |
| **Axis 2 (Drill Feed)** | `AX2_EN` | `PB1` | `D6` | Axis 2 driver enable |
| **Axis 1 Limit Switches** | `LIM1_UP` / `DOWN` | `PB4` / `PB5` | `D12` / `D11` | Upper and lower limit switches for Axis 1 |
| **Axis 2 Limit Switches** | `LIM2_UP` / `DOWN` | `PB6` / `PB7` | `D5` / `D4` | Upper and lower limit switches for Axis 2 |

*(Note: Motor power supply operates at **24 V**, while microcontroller and driver logic operate at **5 V / 3.3 V**).*

### Building and Flashing Firmware (STM32CubeIDE)
1. Launch **STM32CubeIDE** and select `File -> Open Projects from File System...`.
2. Browse to the `Software/Control/` directory in this repository and import the project.
3. To optionally enable reverse spindle rotation, edit `Software/Control/Core/Inc/drill_config.h`:
   ```c
   #define BTS_ALLOW_REVERSE 1   // 0 = disabled (default), 1 = enabled
   ```
4. Build the project using `Ctrl + B` (`Project -> Build All`).
5. Connect the **NUCLEO-L432KC** board via USB and flash the firmware using `F11` (`Run -> Debug`) or `Ctrl + F11` (`Run`).

---

## 4. UART Communication Protocol (`ICD_DRILL v1.0`)

Communication is ASCII-based over serial at **`115200 bps`, `8N1`**. Every command sent to the STM32 must be terminated with a newline character `\n` (`0x0A`). Commands are case-insensitive (the parser converts incoming strings to uppercase), though uppercase is recommended.

### Complete Table of 19 UART Commands

| UART Command | Category | Description | Example STM32 Response |
| :--- | :--- | :--- | :--- |
| `BTS START` | Spindle | Arm/enable the BTS7960 motor driver | `OK BTS_STARTED` |
| `BTS FORWARD` | Spindle | Start forward drill rotation (drilling) | `OK BTS_FORWARD` |
| `BTS REVERSE` | Spindle | Reverse drill rotation — **disabled by default** | `ERR REVERSE_DISABLED` or `OK BTS_REVERSE` |
| `BTS STOP` | Spindle | Stop the drill spindle motor | `OK BTS_STOPPED` |
| `AXIS1 UP` | Axis 1 | Move Axis 1 up (stops automatically at `LIM1_UP`) | `OK AXIS1_UP` |
| `AXIS1 DOWN` | Axis 1 | Move Axis 1 down (stops automatically at `LIM1_DOWN`) | `OK AXIS1_DOWN` |
| `AXIS1 STOP` | Axis 1 | Stop Axis 1 movement | `OK AXIS1_STOPPED` |
| `AXIS2 UP` | Axis 2 | Move Axis 2 up (stops automatically at `LIM2_UP`) | `OK AXIS2_UP` |
| `AXIS2 DOWN` | Axis 2 | Move Axis 2 down (stops automatically at `LIM2_DOWN`) | `OK AXIS2_DOWN` |
| `AXIS2 STOP` | Axis 2 | Stop Axis 2 movement | `OK AXIS2_STOPPED` |
| `STOP` | Safety | Immediately stop all actuators (spindle + both axes) | `OK ALL_STOPPED` |
| `ESTOP` | Safety | **Emergency Stop** — latches fault state and requires a physical MCU reset | `OK ESTOP_ACTIVE` |
| `PING` | Diagnostics | Verify communication link with the microcontroller | `PONG` |
| `STATUS` | Telemetry | Query current drive states and `ESTOP` flag | `STATUS: BTS=STOP AX1=STOP AX2=STOP ESTOP=0` |
| `LIMITS` | Telemetry | Query state of all 4 limit switches (`1` = triggered) | `LIMITS: AX1_UP=0 AX1_DN=0 AX2_UP=0 AX2_DN=0` |
| `WATCH ON` | Telemetry | Enable periodic status streaming every **500 ms** | `OK WATCH_ON` (followed by `WATCH: ...` every 500 ms) |
| `WATCH OFF` | Telemetry | Disable periodic status streaming | `OK WATCH_OFF` |
| `TEST` | Diagnostics | Hardware and firmware configuration diagnostic report | `OK TEST MCU=STM32L432KCUx ...` |
| `HELP` | Diagnostics | Print the list of supported commands | `COMMANDS: BTS START, BTS FORWARD, ...` |

---

## 5. Part 2: ROS 2 Package (`ROS/drill_control/`) — Installation and Usage

### Prerequisites
* **Ubuntu 22.04 LTS** with **ROS 2 Humble** installed
* System packages for gamepad support and Python serial communication (used by the virtual emulator):
  ```bash
  sudo apt update
  sudo apt install -y ros-humble-joy python3-serial
  ```

### Building the Package in a Workspace (`colcon`)
```bash
mkdir -p ~/ros2_ws/src
cd ~/ros2_ws/src
# Copy or symlink ROS/drill_control into ~/ros2_ws/src/drill_control

cd ~/ros2_ws
source /opt/ros/humble/setup.bash
colcon build --packages-select drill_control --symlink-install
source install/setup.bash
```

### Mode A: Testing Without Physical Hardware (Virtual PTY Emulator)
The package includes `stm32_virtual_emulator.py`, which creates a Linux pseudo-terminal (`/tmp/ttyACM_virt`) and accurately simulates the Nucleo-L432KC board (all 19 commands, axis kinematics, limit switches, and `ESTOP` latching).

1. **Run the automated verification test for all 19 commands:**
   ```bash
   source ~/ros2_ws/install/setup.bash
   ros2 run drill_control test_uart_protocol.sh
   ```

2. **Launch full ROS 2 simulation:**
   ```bash
   # Terminal 1 — start the virtual STM32 emulator and drill_driver_node
   source ~/ros2_ws/install/setup.bash
   ros2 launch drill_control drill_sim.launch.py
   ```
   ```bash
   # Terminal 2 — inspect telemetry and trigger an automated drilling cycle
   source ~/ros2_ws/install/setup.bash
   ros2 topic echo /drill/status
   ros2 action send_goal /drill/execute_cycle drill_control/action/DrillCycle \
     "{feed_duration_sec: 2.0, retract_duration_sec: 2.0, use_axis2: false}" --feedback
   ```

### Mode B: Running on Physical Hardware (`NUCLEO-L432KC`)

1. **Grant serial port permissions (one-time setup):**
   ```bash
   sudo usermod -aG dialout $USER
   # Log out and log back into Ubuntu for group changes to take effect!
   ```
2. **Check the assigned serial port of the connected Nucleo board:**
   ```bash
   ls -l /dev/ttyACM*
   ```
3. **Launch the full system (UART driver + gamepad teleoperation):**
   ```bash
   source ~/ros2_ws/install/setup.bash
   ros2 launch drill_control drill_bringup.launch.py serial_port:=/dev/ttyACM0
   ```
4. **Launch only the STM32 driver (without a gamepad):**
   ```bash
   source ~/ros2_ws/install/setup.bash
   ros2 run drill_control drill_driver_node --ros-args -p serial_port:=/dev/ttyACM0
   ```

### Useful ROS 2 CLI Diagnostic Commands
```bash
# Send a single UART command (e.g., PING, TEST, STATUS, LIMITS)
ros2 service call /drill/send_raw_command drill_control/srv/SendRawCommand "{command: 'TEST'}"

# Monitor raw ASCII lines received from the STM32
ros2 topic echo /drill/raw_rx

# Send an ASCII command via topic
ros2 topic pub --once /drill/cmd_ascii std_msgs/msg/String "{data: 'STATUS'}"

# Safely stop all actuators (STOP)
ros2 service call /drill/stop_all std_srvs/srv/Trigger "{}"

# Trigger Emergency Stop (ESTOP)
ros2 service call /drill/estop std_srvs/srv/Trigger "{}"
```

---

## 6. ROS 2 Interfaces (Topics, Services, Actions)

| Type | Interface Name | Message / Service Type | Description |
| :--- | :--- | :--- | :--- |
| **Publisher** | `/drill/status` | `drill_control/msg/DrillStatus` | Parsed connection state, `ESTOP`, spindle state, Axis 1/2 states, and 4 limit switches (`5 Hz`) |
| **Publisher** | `/drill/raw_rx` | `std_msgs/msg/String` | Raw ASCII lines received from the STM32 serial port |
| **Subscriber** | `/drill/cmd_ascii` | `std_msgs/msg/String` | Queue of raw ASCII commands to be transmitted to the microcontroller |
| **Service** | `/drill/send_raw_command` | `drill_control/srv/SendRawCommand` | Synchronously send a single UART command and return the MCU response |
| **Service** | `/drill/stop_all` | `std_srvs/srv/Trigger` | Immediately stop all motors (`STOP`) |
| **Service** | `/drill/estop` | `std_srvs/srv/Trigger` | Trigger Emergency Stop (`ESTOP`) |
| **Action** | `/drill/execute_cycle` | `drill_control/action/DrillCycle` | Automated sequence: `BTS START` $\rightarrow$ `BTS FORWARD` $\rightarrow$ feed down $\rightarrow$ retract up $\rightarrow$ `STOP` |

---

## 7. Gamepad Button Mapping (Teleoperation & Safety)

The `joy_teleop_node` (configured in `config/joy_teleop.yaml` for standard **Xbox / Logitech XInput** controllers) implements a **Deadman Switch** and edge-triggered command dispatch (commands are only sent on button/axis state transitions to prevent flooding the serial bus).

> **Safety Rule:** All axis movements and spindle operations require **continuously holding the Left Bumper (`LB`)**. Releasing `LB` at any moment automatically sends a `STOP` command. The `B` (`ESTOP`) and `X` (`STOP`) buttons are always active, even without holding `LB`.

| Gamepad Button / Axis | Parameter in `joy_teleop.yaml` | System Action | Sent UART Command | Requires Holding `LB`? |
| :--- | :---: | :--- | :--- | :---: |
| **`B`** *(red)* | `button_estop: 1` | **Emergency Stop** (requires physical MCU reset) | `ESTOP` | **NO** *(always active)* |
| **`X`** *(blue)* | `button_stop_all: 2` | **Stop all actuators** (spindle + both axes) | `STOP` | **NO** *(always active)* |
| **`LB`** *(left bumper)* | `button_deadman: 4` | **Deadman Switch** (releasing triggers immediate `STOP`) | `STOP` *(on release)* | — |
| **`Start`** *(Menu)* | `button_bts_start: 7` | Arm the drill H-bridge driver (BTS7960) | `BTS START` | **YES** |
| **`Back / Select`** | `button_bts_stop: 6` | Stop the drill spindle motor | `BTS STOP` | **YES** |
| **`A`** *(green)* | `button_bts_forward: 0` | Start forward drill rotation | `BTS FORWARD` | **YES** |
| **`Y`** *(yellow)* | `button_bts_reverse: 3` | Start reverse drill rotation *(if enabled in MCU)* | `BTS REVERSE` | **YES** |
| **`RB`** *(right bumper)* | `button_auto_cycle: 5` | Start automated drilling cycle (`DrillCycle`) | ROS 2 Action sequence | **YES** |
| **Left Stick (up / down)** | `axis_1_joy: 1` | Move **Axis 1** (up / down / stop at neutral) | `AXIS1 UP` / `DOWN` / `STOP` | **YES** |
| **Right Stick (up / down)** | `axis_2_joy: 4` | Move **Axis 2** (up / down / stop at neutral) | `AXIS2 UP` / `DOWN` / `STOP` | **YES** |

*(Note: Depending on your controller's hardware mode switch—e.g., `XInput` vs. `DirectInput` on Logitech F710/F310—button and axis indices may vary. You can remap them without recompiling in `ROS/drill_control/config/joy_teleop.yaml`.)*

---

## 8. Target CAN Bus Integration (`CANable` / `SocketCAN`)

According to the system interface specification (`ICD_DRILL_sygnaly_CAN_ROS2-v4.xlsx`), the next development milestone after validating the logic over UART is migrating the link between the onboard PC and the STM32L432KCUx to a **CAN bus (`500 kbps`)** using a USB-to-CAN adapter (**CANable / CandleLight**) and a CAN transceiver connected to the microcontroller:

* **Configuring the `can0` interface on Linux (SocketCAN):**
  ```bash
  sudo ip link set can0 type can bitrate 500000
  sudo ip link set up can0
  candump can0
  ```
* **Reserved CAN Frame ID Allocation (`Standard ID 11-bit`):**
  * **Control Commands (`PC -> STM32`):**
    * `0x300` — General & safety commands (`ESTOP`, `STOP`, `PING`, `HOME`, `AUTO_CYCLE`)
    * `0x301` — BTS7960 spindle drive control (`START`, `FORWARD`, `REVERSE`, `STOP`, target PWM duty)
    * `0x302` — Axis 1 & Axis 2 motion control (`UP`, `DOWN`, `STOP`, feed rate)
  * **Telemetry & Status (`STM32 -> PC`):**
    * `0x310` — Heartbeat / `PONG` response (periodic microcontroller health check)
    * `0x311` — Actuator states, operating mode, and fault / `ESTOP` flags
    * `0x312` — Limit switch states and estimated axis positions