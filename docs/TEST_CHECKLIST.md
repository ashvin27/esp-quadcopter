# Test checklists

Run the section for a phase after its code is flashed. Before **every**
bench session:

- [ ] **All propellers removed** (Phases 0–5).
- [ ] Frame secured so it can't move or tip.
- [ ] Battery charged and its voltage checked. You can reach the battery plug to pull it.
- [ ] Serial monitor open (`idf.py -p /dev/tty.usbserial-0001 monitor`) to watch the logs.

## §0 Groundwork

- [x] `idf.py build`: no warnings.
- [x] Boot log shows `SAFE START`. Motors are silent, LED off.

Console logic passed on 2026-12-18 without ESCs. Run again on 2027-01-01 with all four ESCs connected. M2–M4 behaved correctly. M1's ESC is faulty: it loses its signal and stops mid-run on any pin, so it needs replacing. The uncalibrated ESCs need about 15% to start, so use `THROTTLE 15`, not 10.

- [x] `ARM` with throttle > 0 is rejected. `THROTTLE 0` → `ARM` → `THROTTLE 15`: all motors spin slowly. *(2027-01-01, all four confirmed by the user.)*
- [x] Stop sending commands for more than 5 s → failsafe log, motors stop, LED off. *(2027-01-01: failsafe 5.0 s after the last command)*
- [x] `DISARM` stops the motors immediately. *(2027-01-01)*

## §1 Phone control

Phone tests run on 2027-01-01.

- [x] Phone joins the `ESP-Quad` network and `http://192.168.4.1` loads. *(A page lockout of about 35 s after a Wi-Fi drop was fixed on 2027-01-01. After the fix, the page reconnects within 1 s of rejoining.)*
- [x] Telemetry updates about 10 times per second. Link age stays under 100 ms.
- [x] Arm with throttle above 0 → rejected *(the page disables the ARM slider)*. With throttle at 0 → armed, LED on.
- [x] Throttle stick ramps all 4 motors smoothly. Releasing it doesn't snap back to 0.
- [x] Failsafes, each one must stop the motors within **0.5 s**:
  - [x] KILL button
  - [x] Turn phone Wi-Fi off *(0.38 s)*
  - [x] Close the browser tab *(caught by the 500 ms timeout; the close notice arrived 10 s later)*
  - [x] Lock the phone screen / switch apps
  - [ ] Walk out of range *(skipped; Wi-Fi off covers the same timeout)*
- [x] After a failsafe, the motors don't restart until throttle is back at 0 and the arm switch has been turned off and on again.
- [ ] Motor test spins only the selected motor, at 15% or less. *(2027-01-01: no motor spun. The 15% cap is at the uncalibrated ESCs' start point. Retest after Phase 2 calibration.)*
- [x] A second phone or tab can't take control while the first is connected. *(Takeover only after the first page goes silent and the failsafe has disarmed.)*
- [x] Serial console still works as a backup.

## §2 ESCs and motors

- [ ] ESC calibration completed (beeps confirm).
- [ ] All 4 motors start spinning at about the same throttle.
- [ ] Directions: M1 CW, M2 CCW, M3 CW, M4 CCW (check with a strip of tape on the motor bell).
- [ ] 400 Hz PWM: each ESC arms and runs smoothly. If not, note it and revert to 50 Hz.

## §3 IMU

- [ ] WHO_AM_I OK in the log. Arming is refused with the IMU unplugged.
- [ ] Nose down → pitch angle changes in the sign the docs give. Right side down → roll angle changes in the documented sign.
- [ ] At rest for 60 s: drift < 1°.
- [ ] "Calibrate level" on a level surface → roll and pitch read about 0°.

## §4 Stabilisation (props OFF, hand-held)

- [ ] Armed at about 20% throttle. Tilt the right side down → the right motors (M2, M3) speed up.
- [ ] Tilt the nose down → the front motors (M1, M2) speed up.
- [ ] Twist the frame clockwise (seen from above) → the CCW motors (M2, M4) speed up to resist it.
- [ ] Moving the sticks shifts the motors in the expected direction.
- [ ] Holding full stick doesn't cause the integral term to run away.

## §5 Battery and safety

- [ ] Reported battery voltage is within 0.1 V of a multimeter.
- [ ] Low-voltage warning shows on the phone (test with a bench supply if you have one).
- [ ] Tilting past 60° disarms.

## §6 Flight (PROPS ON): go/no-go

- [ ] Every previous section passes on this exact firmware build.
- [ ] M1's ESC has been replaced, or has run a 5-minute props-off vibration soak with no dropouts. It cut out intermittently on 2027-01-01 (see ESC_WIRING.md).
- [ ] Props are on the right motors (CW/CCW) and tightened.
- [ ] Open outdoor area, no people within 10 m, low wind.
- [ ] Tether attached for the first tests.
- [ ] Battery fully charged. Phone charged, with its screen-off timeout disabled.
- [ ] Practised hitting KILL. A helper is ready to pull the battery.
