# ESP32-WROOM Quadcopter

Native ESP-IDF 5.2 firmware scaffold for the classic ESP32-WROOM-32 28-pin
module. It starts disarmed, configures four hardware-PWM ESC outputs, prepares
an I²C bus for an IMU, and runs a 250 Hz control task. A serial bench console
has a five-second command failsafe.

> **Safety:** Remove every propeller during development and testing. Power the
> motors through suitable ESCs and a flight battery, never from the ESP32.
> Connect ESP32 ground to every ESC signal ground. This scaffold is not ready to
> fly: it does not yet have an IMU driver, receiver, attitude estimator, PID
> controller, battery monitor, or production arming logic.

## Pin plan

“28-pin” describes the castellated WROOM module. Carrier-board headers vary, so
the values below are **GPIO numbers**, not physical pin positions.

| Function | GPIO | Purpose |
| --- | ---: | --- |
| ESC 1 / front-left | 18 | 400 Hz PWM (moved from 19 on 2027-01-01) |
| ESC 2 / front-right | 26 | PWM signal |
| ESC 3 / rear-right | 27 | PWM signal |
| ESC 4 / rear-left | 14 | PWM signal |
| IMU SDA | 21 | I²C data |
| IMU SCL | 22 | I²C clock |
| Status LED | 2 | Lit while armed; absent on some bare modules |

Change these in `main/board_config.h` for your board. Avoid GPIO 6–11 because
they connect to flash, GPIO 34–39 for ESC outputs because they are input-only,
and boot-strapping pins unless their reset levels are understood.

## Motor layout and rotation

Use this standard X-frame arrangement, viewed from above with the nose pointing
forward:

```text
                    FRONT

          M1 CW                M2 CCW
       Front-left            Front-right
              \                /
               \              /
                \    ESP32   /
                /            \
               /              \
          M4 CCW                M3 CW
        Rear-left             Rear-right
```

| Motor | Position | GPIO | Rotation viewed from above |
| --- | --- | ---: | --- |
| M1 | Front-left | 18 | Clockwise (CW) |
| M2 | Front-right | 26 | Counter-clockwise (CCW) |
| M3 | Rear-right | 27 | Clockwise (CW) |
| M4 | Rear-left | 14 | Counter-clockwise (CCW) |

Adjacent motors rotate in opposite directions and diagonal motors rotate in
the same direction. Fit a CW propeller to each CW motor and a CCW propeller to
each CCW motor. The propellers must push air downward. Verify every direction
with all propellers removed. To reverse a brushless motor, disconnect power and
swap any two of its three ESC-to-motor wires; never change wiring while powered.

## Build, flash, and monitor

From an ESP-IDF 5.2 terminal:

```sh
idf.py set-target esp32
idf.py build
idf.py -p /dev/tty.usbserial-0001 flash monitor
```

In VS Code, use **ESP-IDF: Set Espressif Device Target** (`esp32`), then the
Build, Flash, and Monitor commands. Change `idf.port` in `.vscode/settings.json`
if your serial device has another name.

A bare WROOM module additionally needs a stable regulated 3.3 V supply,
decoupling, EN/boot circuitry, and a 3.3 V USB-to-UART adapter. A development
board normally includes these components.

## Phone control (props off)

The ESP32 runs its own Wi-Fi network and serves the control page.

1. Remove all propellers. Flash the firmware and power the board.
2. On the phone, join the Wi-Fi network **`ESP-Quad`** (password `quadcopter`;
   change `WIFI_AP_PASSWORD` in `main/board_config.h`). The phone may warn
   that the network has no internet; stay connected.
3. Open **http://192.168.4.1** and turn the phone sideways.
4. Left stick: throttle (stays where you leave it) and yaw. Right stick: roll
   and pitch (spring back). Full throttle is capped at 80% for bench tests.
5. To arm, put the throttle at 0 and slide the ARM switch all the way. Slide it
   back to disarm. **KILL** disarms at once.
6. Motor test: arm with throttle at 0, pick M1–M4, set up to 15%, and hold the
   button.
7. ESC calibration (once, with a freshly booted board and the battery
   unplugged): tap **ESC CAL…** (top of the centre column, next to the state) and follow the steps on screen. See
   [docs/HARDWARE.md](docs/HARDWARE.md#esc-calibration-procedure-phase-2-props-off).

The motors stop within 0.5 s if the page stops sending (screen locked, tab
closed, Wi-Fi off, out of range). After a failsafe, set throttle to 0 and slide
the ARM switch off and on again. Only one phone can be the pilot at a time; the
serial console below keeps working as a backup.

## Propeller-free serial test

Remove all propellers first. The firmware boots disarmed. The single-motor test
is in the phone page's motor test panel.

The monitor uses 115200 baud. Send newline-terminated commands:

```text
STATUS
THROTTLE 0
ARM
THROTTLE 5
DISARM
```

Send `STATUS` or `THROTTLE` at least once every five seconds while armed or the watchdog
will disarm. The temporary console throttle cap is 80 percent in
`board_config.h`; use it only with the propeller removed and the motor secured.

## Roadmap and docs

The project is built phase by phase, with phone (Wi-Fi web app) control as the
first milestone:

- [docs/ROADMAP.md](docs/ROADMAP.md): phases, tasks, and status
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): modules, tasks, arming, WebSocket protocol
- [docs/HARDWARE.md](docs/HARDWARE.md): parts, pin map, wiring, ESC calibration
- [docs/TEST_CHECKLIST.md](docs/TEST_CHECKLIST.md): safety and verification for each phase
