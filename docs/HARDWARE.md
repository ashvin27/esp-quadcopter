# Hardware

## Parts list

| Item | Choice | Notes |
| --- | --- | --- |
| Flight controller | ESP32-WROOM-32 dev board | 3.3 V logic |
| Frame | F450 (450 mm, X) | PDB built into the bottom plate |
| Motors | 4× ~920–1000 kV brushless (2212 class) | 2 CW + 2 CCW props |
| Propellers | 10×4.5 (1045), 2 CW + 2 CCW | **Remove for all bench work** |
| ESCs | 4× Readytosky ESC-30A | DC 5.5–12.6 V (2–3S), BEC 5 V/2 A. Servo-PWM input; firmware unknown |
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

**Propellers removed.** Calibration outputs full throttle on all four ESCs until you
confirm. If the battery is connected when it starts, every motor runs at full power.

1. **Battery unplugged**, ESP32 powered from USB (red BEC wires disconnected). Reboot
   the board (EN button). Calibration is refused once anything has been armed since
   boot.
2. Connect the phone, set throttle to 0, tap **ESC CAL…** (top of the centre column, next to the state), tick both checkboxes
   and hold **START** for 2 s. The firmware outputs the maximum pulse (2000 µs) on all
   channels. The LED blinks fast, and the serial log shows `ESC CAL: outputs at MAX`.
3. Plug in the battery. The ESCs play their power-up tone, then beep twice to say
   they've seen maximum.
4. Within about 2 s of those beeps, tap **SET MIN**. The firmware drops to the
   minimum pulse (1000 µs).
5. The ESCs beep to confirm (usually one beep per cell, then a long beep), and the
   range is stored. Tap **Done**, unplug the battery and reboot normally.

If nobody taps SET MIN within `ESC_CAL_HIGH_TIMEOUT_MS` (30 s), the firmware drops
to minimum by itself and enters FAILSAFE. KILL, serial `DISARM`, closing the page or
losing Wi-Fi also drop to minimum at once. The beep sequence above is the usual
one for this ESC type. Follow the Readytosky manual if yours is different.

## Recorded hardware details

Fill these in as they're confirmed:

- ESC model / firmware: Readytosky ESC-30A, DC 5.5–12.6 V, BEC 5 V/2 A; firmware unknown
- Working PWM rate: **400 Hz** (passed on all four ESCs on 2027-01-01, props off: no "no signal" beeps, motors start at 6%, no cutouts). 50 Hz is the fallback.
- Motor model / kV: _
- Battery capacity: _
