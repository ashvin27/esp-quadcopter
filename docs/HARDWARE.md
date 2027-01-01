# Hardware

## Parts list

| Item | Choice | Notes |
| --- | --- | --- |
| Flight controller | ESP32-WROOM-32 dev board | 3.3 V logic |
| Frame | F450 (450 mm, X) | PDB built into the bottom plate |
| Motors | 4× ~920–1000 kV brushless (2212 class) | 2 CW + 2 CCW props |
| Propellers | 10×4.5 (1045), 2 CW + 2 CCW | **Remove for all bench work** |
| ESCs | 4× 20–30 A | Type not confirmed; assume servo PWM. Record the model here in Phase 2 |
| Battery | 3S LiPo (11.1 V nominal, 12.6 V full), 2200–5000 mAh | XT60 |
| IMU | MPU6050 (GY-521) | I²C address 0x68 |
| 5 V supply | ESC BEC or a separate 5 V UBEC | Feeds the dev board's 5 V/VIN pin |
| Battery sense | 33 kΩ + 10 kΩ resistors (+ 100 nF) | Phase 5 |

## Pin map (GPIO numbers)

| Function | GPIO | Phase | Notes |
| --- | ---: | --- | --- |
| ESC M1 front-left (CW) | 18 | ✅ | LEDC ch0. Moved from GPIO 19 on 2027-01-01 while chasing dropouts (the fault turned out to be the ESC, not the pin) |
| ESC M2 front-right (CCW) | 26 | ✅ | LEDC ch1 |
| ESC M3 rear-right (CW) | 27 | ✅ | LEDC ch2 |
| ESC M4 rear-left (CCW) | 14 | ✅ | LEDC ch3. Strapping-adjacent; outputs briefly at boot, but ESCs ignore it |
| IMU SDA | 21 | 3 | I²C 400 kHz, internal pull-ups enabled (GY-521 also has its own) |
| IMU SCL | 22 | 3 | |
| Status LED | 2 | ✅ | On while armed |
| Battery sense | 34 | 5 | **ADC1** (input-only). ADC2 pins can't be read while Wi-Fi is on |
| UART0 TX/RX | 1 / 3 | ✅ | USB serial console |

Keep clear of: GPIO 6–11 (flash), 34–39 for outputs (input-only), and 0/2/5/12/15
(boot strapping pins) for anything that's pulled high or low at reset. GPIO12 in
particular must be low at boot.

## Wiring notes

ESC wiring and per-motor connection status: [ESC_WIRING.md](ESC_WIRING.md).

- **Common ground:** ESP32 GND must connect to every ESC signal ground.
- **Power the ESP32 from one 5 V source only** (BEC or USB). If you connect both, power one of them through a diode or cut the BEC's red wire, otherwise the two supplies fight each other.
- Twist each ESC signal wire with its ground wire. Keep the IMU wires short and away from the battery and motor wires.
- **IMU mounting:** near the centre of the frame, on soft foam or rubber to damp vibration, with the axes lined up with the frame (X arrow forward). If it's rotated, record the axis remap in `board_config.h` (Phase 3).
- **Battery divider:** 3S LiPo → 33 kΩ → GPIO34 → 10 kΩ → GND, with a 100 nF capacitor from GPIO34 to GND. 12.6 V × 10/43 = 2.93 V, which is inside the ESP32 ADC's range at 12 dB attenuation. Calibrate against a multimeter.

## Motor layout

```text
          FRONT
   M1 CW        M2 CCW
      \          /
       \  ESP32 /
       /        \
      /          \
   M4 CCW       M3 CW
```

To reverse a motor: **unplug the battery**, then swap any two of the three
ESC-to-motor wires.

## ESC calibration procedure (Phase 2, props OFF)

1. Battery unplugged. Flash the firmware, connect the phone, and choose **ESC calibrate**. The firmware outputs maximum pulse (2000 µs) on all channels.
2. Plug in the battery. The ESCs beep to say they've seen maximum.
3. Within about 2 s, confirm on the phone. The firmware drops to minimum pulse (1000 µs).
4. The ESCs beep to confirm, and the range is stored. Unplug the battery and reboot normally.

Follow your ESC's manual if its beep sequence is different.

## Recorded hardware details

Fill these in as they're confirmed:

- ESC model / firmware: _unknown_
- Working PWM rate: 50 Hz (400 Hz to be tested in Phase 2)
- Motor model / kV: _
- Battery capacity: _
