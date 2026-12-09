# CAN-test-node

STM32 firmware for the Ambition CAN communication proof of concept. The node periodically publishes a test heartbeat and responds to PING requests from the Linux [CAN-test-host](../../Software/CAN-test-host/README.md).

## Hardware

- ST NUCLEO-L432KC (STM32L432KCU6, Arm Cortex-M4).
- SN65HVD230 3.3 V CAN transceiver module.
- Makerbase CANable V2.0 USB-to-CAN adapter on the Linux host.
- USB data cables and CAN wiring; 120 Ω termination at each end of the bus.

## Wiring

Disconnect USB power before wiring. Connect the Nucleo to the transceiver as follows:

| Nucleo pin | MCU pin | SN65HVD230 | Signal |
| --- | --- | --- | --- |
| D2 (CN3-5) | PA12 | TXD / D / CTX | CAN1_TX |
| D10 (CN3-13) | PA11 | RXD / R / CRX | CAN1_RX |
| 3V3 (CN4-14) | — | VCC | 3.3 V supply |
| GND (CN3-4 or CN4-2) | — | GND | Ground |

If the transceiver exposes an RS pin and it is not already configured by the module, connect it to GND for high-speed mode. Do not power the SN65HVD230 from 5 V.

Connect CANH to CANH, CANL to CANL and GND to GND between the transceiver and CANable. Power the Nucleo and CANable through their respective USB connections; do not connect their supply rails together.

```text
Linux PC <-- USB --> CANable V2.0
                         |
                   CANH / CANL / GND
                         |
                    SN65HVD230
                         |
                    TXD / RXD
                         |
                    NUCLEO-L432KC
                         |
                    USB / ST-LINK --> Linux PC (programming)
```

Use one 120 Ω termination resistor at each physical end of the CAN bus. Check whether the transceiver module already includes a resistor and enable the CANable termination if needed. With power disconnected, approximately 60 Ω between CANH and CANL indicates two parallel 120 Ω terminators.

## Firmware configuration

| Parameter | Value |
| --- | --- |
| CAN peripheral | CAN1 (bxCAN) |
| Protocol | Classical CAN, standard 11-bit identifiers |
| Operating mode | Normal |
| SYSCLK / HCLK | 32 MHz |
| CAN clock (PCLK1) | 8 MHz |
| Prescaler | 1 |
| BS1 / BS2 | 13 TQ / 2 TQ |
| SJW | 1 TQ |
| Nominal bitrate | 500 kbit/s |
| Sample point | 87.5% |
| Automatic retransmission / bus-off management | Enabled |
| RX | Polling, FIFO0; standard data frames with ID `0x100` |
| User LED | LD3 (PB3), toggled every 1000 ms |

The main loop uses `HAL_GetTick()` for a non-blocking heartbeat and polls the RX FIFO for incoming PING requests.

## CAN test protocol

All identifiers and payload bytes in the following table are hexadecimal unless otherwise stated. The frames are classical CAN data frames.

| ID | Name | Direction | DLC | Payload |
| --- | --- | --- | --- | --- |
| `0x100` | PING | Host → node | 1 | Sequence number (0–255 decimal) |
| `0x101` | PONG | Node → host | 1 | Echo of PING sequence number |
| `0x123` | Heartbeat | Node → host | 4 | `DE AD BE EF` every 1000 ms |

Example: a PING with payload `01` produces a PONG with payload `01`.

## Development environment

- Visual Studio Code with the official STM32Cube extension and its build/debug tools.
- Arm GNU toolchain (`arm-none-eabi-gcc`), CMake and Ninja.
- ST-LINK GDB server and appropriate USB permissions (udev rules on Linux).
- STM32CubeMX 6.19.0 and STM32CubeL4 firmware package for hardware configuration and code regeneration.

The project was developed on Debian. CubeMX is not required for normal builds if all generated source files and dependencies are available in the checkout.

## Build and flash

1. Open `Firmware/CAN-test-node` in VS Code (from the Ambition repository root: `code Firmware/CAN-test-node`).
2. If prompted, configure the discovered CMake project as an STM32Cube project and install the required tools through the extension.
3. Select the `Debug` CMake configure preset, then click **Build** or run `CMake: Build` from the command palette.
4. Connect the Nucleo via its ST-LINK USB port. On Linux, install the ST-LINK udev rules through the STM32Cube extension if required, and reconnect the board.
5. Select the STM32Cube ST-LINK GDB Server launch configuration in **Run and Debug** and press `F5`. Create/select the configuration if it is missing. If execution stops at `main()`, press `F5` again to continue.

The Debug build produces `build/Debug/CAN-test-node.elf`. Do not use the generic CMake **Run** button to execute this ARM binary on the Linux PC.

## Verify communication

Bring up `can0` using the [host setup instructions](../../Software/CAN-test-host/README.md#configure-the-can-interface). On Linux, run:

```bash
candump can0
```

In another terminal:

```bash
cansend can0 100#01
```

Expected output (heartbeat timing may vary):

```text
can0  123  [4]  DE AD BE EF
can0  100  [1]  01
can0  101  [1]  01
can0  123  [4]  DE AD BE EF
```

The `0x101` response confirms application-level bidirectional communication. The local green LED should also toggle once per second.

## Project layout

```text
CAN-test-node/
├── Core/                 Application and peripheral initialization
├── Drivers/              HAL, CMSIS and board support package
├── cmake/                CMake toolchain and generated configuration
├── CAN-test-node.ioc     STM32CubeMX hardware configuration
├── CMakeLists.txt
├── CMakePresets.json
├── startup_stm32l432xx.s
└── STM32L432xx_FLASH.ld
```

Keep custom code inside the `USER CODE BEGIN` / `USER CODE END` sections of generated files so it survives CubeMX regeneration. Do not commit the generated `build/` directory.

## Scope and limitations

This is a proof of concept, not a production CAN protocol. The firmware uses polling and a single receive filter; responses and heartbeats may be skipped if all TX mailboxes are occupied. No application-level retry or recovery protocol has been implemented. CAN FD is not supported by this node.

## References

- [ST Nucleo-32 user manual (UM1956), pinout figure 8](https://www.st.com/resource/en/user_manual/um1956-stm32-nucleo32-boards-mb1180-stmicroelectronics.pdf)
- [SN65HVD230 product information](https://www.ti.com/product/SN65HVD230)
- [STM32CubeMX](https://www.st.com/en/development-tools/stm32cubemx.html)