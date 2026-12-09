# CAN-test-host

Linux C++17 application for the Ambition CAN communication proof of concept. It communicates with the STM32 [CAN-test-node](../../Firmware/CAN-test-node/README.md) using the native Linux SocketCAN API, sends PING requests, validates PONG responses and measures round-trip time (RTT).

## Architecture

```text
CAN-test-host (C++17)
        |
    SocketCAN class
        |
Linux kernel / SocketCAN (can0)
        |
 SLCAN / USB CDC ACM
        |
 Makerbase CANable V2.0
        |
 CAN bus (500 kbit/s)
        |
 SN65HVD230 + NUCLEO-L432KC
```

The `SocketCAN` class encapsulates socket creation, binding, transmission, reception and resource cleanup. The application uses `poll()` for receive timeouts and `std::chrono::steady_clock` for RTT measurements. No third-party CAN library is required.

## Requirements

- Linux with SocketCAN support (tested on Debian).
- C++17-compatible compiler, CMake 3.16 or newer, and standard build tools.
- Makerbase CANable V2.0 with SLCAN firmware (tested configuration).
- NUCLEO-L432KC running CAN-test-node firmware, with SN65HVD230 transceiver and properly terminated CAN wiring.

Install build and diagnostic tools on Debian:

```bash
sudo apt update
sudo apt install build-essential cmake can-utils
```

See the [firmware README](../../Firmware/CAN-test-node/README.md#wiring) for the wiring diagram and pin assignments.

## Configure the CAN interface

Connect CANable to the Linux host. Identify its serial device:

```bash
lsusb
ls -l /dev/serial/by-id/
```

The CANable may appear as `/dev/ttyACM0` or `/dev/ttyACM1`. Do not select the ST-LINK virtual serial port. A stable `/dev/serial/by-id/` symlink can be used instead of the changing `ttyACM` number.

For SLCAN firmware (replace `/dev/ttyACM0` with the actual CANable device):

```bash
sudo modprobe slcan
sudo slcand -o -c -s6 /dev/ttyACM0 can0
sudo ip link set can0 up
```

`-s6` sets the adapter to 500 kbit/s. These commands create and activate the SocketCAN interface. Check its state:

```bash
ip -br link show can0
```

If an adapter already exposes a native SocketCAN interface (e.g. candleLight firmware), skip `slcand`. With the interface down, set its bitrate and bring it up using `ip link` instead:

```bash
sudo ip link set can0 down
sudo ip link set can0 type can bitrate 500000
sudo ip link set can0 up
```

This alternative was not required for the tested SLCAN setup. With SLCAN, `ip -details link show can0` may report `bitrate 0` even though the bitrate was configured in the adapter via `slcand`.

The manual SLCAN setup is temporary: after unplugging the adapter or rebooting Linux, identify the device again and repeat the setup if `can0` is absent.

## Build

From the Ambition repository root:

```bash
cd Software/CAN-test-host
cmake -S . -B build
cmake --build build
```

The executable is `build/CAN-test-host`. The host is built with the native Linux C++ compiler, not the STM32 Arm cross-compiler.

## Run

With `can0` active and the STM32 firmware running:

```bash
./build/CAN-test-host
```

Example output (RTT values are illustrative):

```text
CAN-test-host started
TX PING | Seq: 0
RX PONG | Seq: 0 | RTT: 0.608 ms
TX PING | Seq: 1
RX PONG | Seq: 1 | RTT: 0.818 ms
```

Press `Ctrl+C` to stop the application. Normal operation does not require `candump` or `cansend`, and the application can run alongside them.

## CAN test protocol

| ID | Name | Direction | DLC | Payload |
| --- | --- | --- | --- | --- |
| `0x100` | PING | Host → node | 1 | Sequence number (0–255) |
| `0x101` | PONG | Node → host | 1 | Echo of PING sequence number |
| `0x123` | Heartbeat | Node → host | 4 | `DE AD BE EF` every 1000 ms |

The host sends one PING at a time, waits up to approximately 1000 ms for a matching PONG, reports RTT or a timeout, increments the sequence number (wrapping at 255), and waits one second before sending the next request. Other frames, including heartbeats, are ignored while waiting for PONG.

RTT includes Linux scheduling, socket processing, USB transport, CANable processing, CAN bus transmission and STM32 response processing. It is not a measurement of CAN bus latency alone.

## Initial test results

On the Debian / Makerbase CANable V2.0 / NUCLEO-L432KC bench setup at 500 kbit/s, nine consecutive visible PING/PONG exchanges (sequence 47–55) were successful:

| Metric | Observed value |
| --- | --- |
| Successful responses | 9/9 |
| Minimum RTT | 0.382 ms |
| Mean RTT | 0.528 ms |
| Maximum RTT | 0.818 ms |

These are observations from a short development test, not a real-time guarantee or a long-duration reliability benchmark.

## Diagnostics

Monitor traffic in a separate terminal:

```bash
candump can0
```

Send a manual PING (preferably with the host application stopped to avoid interfering with its sequence matching):

```bash
cansend can0 100#01
```

Expected PONG: `can0  101  [1]  01`.

| Symptom | Check |
| --- | --- |
| `can0` is missing | USB connection, serial device and `slcand` setup |
| `can0` is down | Bring the interface up with `sudo ip link set can0 up` |
| PONG timeout | Node firmware, CAN bitrate, wiring, termination and RX filter |
| Socket/write/poll error | Adapter presence and interface state; reconfigure and restart the application if needed |

## Project layout

```text
CAN-test-host/
├── include/
│   └── SocketCAN.hpp
├── src/
│   ├── SocketCAN.cpp
│   └── main.cpp
├── CMakeLists.txt
└── .gitignore
```

`SocketCAN` provides `open()`, `close()`, `send()`, `receive()` and `receiveFor()`. Its destructor closes the socket, and copying is disabled to prevent duplicate ownership of the file descriptor. Do not commit the generated `build/` directory.

## Scope and limitations

This is a single-threaded test application with a hard-coded `can0` interface and one outstanding request at a time. The sequence number is only one byte. Automatic reconnection, background service integration and long-duration statistics are not implemented. Socket errors may terminate the process; a disconnected CAN node may cause timeouts or transmission errors. The test uses classical CAN, not CAN FD.

## References

- [Linux kernel SocketCAN documentation](https://docs.kernel.org/networking/can.html)
- [CANable getting started guide](https://www.canable.io/getting-started.html)
- [CANable 2.0 SLCAN firmware](https://github.com/normaldotcom/canable2-fw)