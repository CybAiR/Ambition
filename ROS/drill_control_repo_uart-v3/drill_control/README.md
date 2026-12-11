# `drill_control` (ROS 2 Humble — ASCII UART over USB / ICD_DRILL v1.0)

Paczka ROS 2 Humble do sterowania układem wiercącym na mikrokontrolerze **STM32L432KCUx (Nucleo-L432KC)** i sterowniku **BTS7960** za pomocą tekstowego protokołu **ASCII UART over USB** (`/dev/ttyACM0`, `115200 bps`, `8N1`, linie zakończone `\n`) oraz pada **8BitDo Ultimate 2.4G Wireless Controller**.

## Sterowanie padem 8BitDo Ultimate 2.4G (tryb X-Input: przełącznik z tyłu na `X`)

| Przycisk / Oś na padzie | Indeks ROS `joy` | Komenda UART | Wymaga `LB`? | Działanie |
|---|---|---|---|---|
| **Start (`+`)** | `buttons[7]` | `RESET` | Nie | Odblokowanie STM32 ze stanu `ERR LOCKED` / `ESTOP` |
| **B** (prawy) | `buttons[1]` | `ESTOP` | Nie | Awaryjne zatrzymanie z blokadą |
| **X** (lewy) | `buttons[2]` | `STOP` | Nie | Natychmiastowe zatrzymanie wszystkich napędów |
| **Back (`-`)** | `buttons[6]` | `BTS STOP` | Nie | Zatrzymanie samego silnika wiertła |
| **LB** (lewy bumper) | `buttons[4]` | `STOP` (po puszczeniu) | — | **Czuwak (Deadman switch)** — trzymaj wciśnięty podczas ruchu |
| **RB** (prawy bumper) | `buttons[5]` | `BTS START` | **Tak (LB)** | Uzbrojenie mostka silnika wiertła |
| **A** (dolny) | `buttons[0]` | `BTS START` + `BTS FORWARD` | **Tak (LB)** | Obroty wiertła w przód (wiercenie) |
| **Y** (górny) | `buttons[3]` | `BTS START` + `BTS REVERSE` | **Tak (LB)** | Obroty wiertła w tył (wycofanie) |
| **Lewy drążek Y / D-Pad Y** | `axes[1]` / `axes[7]` | `AXIS1 UP` / `DOWN` / `STOP` | **Tak (LB)** | Ruch osi 1 (posuw główny) góra / dół |
| **Prawy drążek Y** | `axes[4]` | `AXIS2 UP` / `DOWN` / `STOP` | **Tak (LB)** | Ruch osi 2 góra / dół |
| **R3** (wciśnięcie prawego drążka) | `buttons[10]` | Akcja `/drill/execute_cycle` | **Tak (LB)** | Automatyczny cykl posuw–powrót |
