# ESC Wiring

How each ESC connects to the ESP32, the battery, and its motor. Pins must match
`main/board_config.h` and [HARDWARE.md](HARDWARE.md).

> **Propellers removed** for all bench work.

## Status

| ESC | Position | Signal → GPIO | LEDC | Wired |
| --- | --- | ---: | --- | --- |
| M1 | Front-left, CW | 19 | ch0 | ✅ Signal + GND (2026-12-18); red BEC wire disconnected |
| M2 | Front-right, CCW | 26 | ch1 | ☐ |
| M3 | Rear-right, CW | 27 | ch2 | ☐ |
| M4 | Rear-left, CCW | 14 | ch3 | ☐ |

```text
          FRONT
   M1 CW        M2 CCW
       \  ESP32 /
   M4 CCW       M3 CW
```

## 1. Signal lead (thin 3-wire servo plug) → ESP32

- **Signal (white/yellow)** → the ESC's GPIO in the table above.
- **Ground (black/brown)** → ESP32 **GND**. Every ESC needs this common ground.
- **Red (BEC 5 V)** → ESP32 **5V/VIN** from **one ESC only**, or none if you use
  a separate UBEC. Insulate the other three red wires. Don't power the board from
  the BEC and USB together unless one goes through a diode or the BEC's red wire is cut.
- **Bench setup (USB-powered):** all red BEC wires stay disconnected. On
  2026-12-18, M1's BEC and USB both fed 5V/VIN, which put the ESP32 in a reset
  loop. Reconnect one red wire (or fit a UBEC) only for untethered flight.
- Twist each signal wire with its ground wire.

The firmware sends servo PWM at **50 Hz**, with pulses from **1000 µs (stop) to 2000 µs (full)**.

## 2. Power leads (thick red/black) → battery

Solder them to the F450's built-in power distribution board, which takes the
3S LiPo through the XT60.

## 3. Motor leads (3 wires) → motor

The order of the three wires doesn't matter. If a motor spins the wrong way,
**unplug the battery** and swap any two of them.
