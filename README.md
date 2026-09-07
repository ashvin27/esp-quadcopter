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
| ESC 1 / front-left | 19 | 50 Hz PWM; current one-motor test connection |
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
| M1 | Front-left | 19 | Clockwise (CW) |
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

## Propeller-free serial test

The temporary startup diagnostic waits five seconds for the ESC to arm, runs
only the GPIO19 motor at 15 percent for two seconds, and disarms. It is disabled
after the successful motor test. For another propeller-free test, temporarily
set `ENABLE_STARTUP_MOTOR_TEST` to `1` in `board_config.h`.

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

## Next milestones

1. Select an IMU (such as ICM-42688, BMI270, or MPU6050) and add calibrated sampling.
2. Add an attitude estimator and rate/attitude PID loops.
3. Add CRSF or SBUS receiver input with independent link-loss failsafes.
4. Add X-frame motor mixing, saturation handling, and motor direction setup.
5. Add battery monitoring, logging, and extensive propeller-free validation.
