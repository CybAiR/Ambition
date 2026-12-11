# ICD_DRILL v1.0 — ASCII UART over USB Interface Control Document

## 1. Warstwa fizyczna i ramkowanie
- **Interfejs:** UART over USB (ST-Link VCP na płytce Nucleo-L432KC / `STM32L432KCUx`)
- **Urządzenie w Linux:** `/dev/ttyACM0`
- **Parametry transmisji:** `115200 bps`, `8N1` (8 bitów danych, brak parzystości, 1 bit stopu), brak kontroli przepływu
- **Kodowanie i znak końca linii:** ASCII, każda komenda i odpowiedź zakończona pojedynczym znakiem `\n` (`0x0A`)

## 2. Pełna tabela 20 komend (PC -> STM32)

| # | Komenda | Opis po stronie STM32 | Przykładowa odpowiedź STM32 |
|---|---|---|---|
| 1 | `BTS START` | Włączenie mostka BTS7960 i odblokowanie napędu wiertła | `OK BTS START` |
| 2 | `BTS FORWARD` | Obroty wiertła w kierunku wiercenia | `OK BTS FORWARD` |
| 3 | `BTS REVERSE` | Obroty wiertła w kierunku wycofywania | `OK BTS REVERSE` |
| 4 | `BTS STOP` | Zatrzymanie silnika wiertła | `OK BTS STOP` |
| 5 | `AXIS1 UP` | Ruch osi 1 (posuw główny) w górę | `OK AXIS1 UP` |
| 6 | `AXIS1 DOWN` | Ruch osi 1 (posuw główny) w dół | `OK AXIS1 DOWN` |
| 7 | `AXIS1 STOP` | Zatrzymanie osi 1 | `OK AXIS1 STOP` |
| 8 | `AXIS2 UP` | Ruch osi 2 w górę | `OK AXIS2 UP` |
| 9 | `AXIS2 DOWN` | Ruch osi 2 w dół | `OK AXIS2 DOWN` |
| 10 | `AXIS2 STOP` | Zatrzymanie osi 2 | `OK AXIS2 STOP` |
| 11 | `STOP` | Normalne zatrzymanie wszystkich napędów | `OK STOP` |
| 12 | `ESTOP` | Awaryjne zatrzymanie i zatrzaśnięcie stanu bezpieczeństwa | `OK ESTOP` |
| 13 | `RESET` | Odblokowanie stanu `ERR LOCKED` / `ESTOP` | `OK RESET` |
| 14 | `PING` | Heartbeat / podtrzymanie watchdoga | `PONG` |
| 15 | `STATUS` | Odczyt stanu napędów, ESTOP i watchdoga | `STATUS DRILL=... AXIS1=... AXIS2=... ESTOP=0 WATCH=1` |
| 16 | `LIMITS` | Odczyt stanu wyłączników krańcowych | `LIMITS A1_TOP=0 A1_BOT=0 A2_TOP=0 A2_BOT=0` |
| 17 | `WATCH ON` | Aktywacja sprzętowego watchdoga komunikacyjnego | `OK WATCH ON` |
| 18 | `WATCH OFF` | Dezaktywacja watchdoga komunikacyjnego | `OK WATCH OFF` |
| 19 | `TEST` | Diagnostyka toru wykonawczego po stronie MCU | `OK TEST MCU=STM32L432KCUx BTS7960=READY UART=115200_8N1` |
| 20 | `HELP` | Lista wspieranych komend firmware | `OK HELP BTS START,...` |
