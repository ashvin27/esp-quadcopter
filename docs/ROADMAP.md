# Roadmap

Goal: a stable, self-levelling F450 quadcopter flown from a phone web app over Wi-Fi.
Each phase is implemented and hardware-tested before the next one starts.

**Status key:** ✅ done · ⏳ next · ☐ not started

| Phase | Title | Props | Status |
| --- | --- | --- | --- |
| — | Bench scaffold + single-motor tests | off | ✅ |
| 0 | Groundwork: safe shared state & arming | off | ✅ |
| 1 | Phone control on the bench ⭐ | off | ✅ |
| 2 | ESC calibration, motor direction, faster PWM | off | ✅ |
| 3 | MPU6050 IMU + attitude estimate | off | ⏳ |
| 4 | Stabilisation: PID + mixer | off | ☐ |
| 5 | Battery monitor & safety cutoffs | off | ☐ |
| 6 | Tethered tuning → first hover | **on** | ☐ |
| 7 | Extras (optional) | — | ☐ |

---

## ✅ Completed: bench scaffold

- [x] ESP-IDF project, LEDC 50 Hz PWM on GPIO 19/26/27/14 (M1 moved to GPIO 18 on 2027-01-01), I²C bus on 21/22, status LED on 2.
- [x] Serial console (`ARM`, `DISARM`, `THROTTLE`, `STATUS`) with a 5 s command timeout.
- [x] Every motor tested one at a time, and each one spins.

---

## Phase 0 — Groundwork ✅

**Goal:** make the firmware safe to extend before adding Wi-Fi.

- [x] `main/flight_state.{c,h}`: a single mutex-protected store for the pilot command (throttle, roll, pitch, yaw), the command source and timestamp, and the arming state.
- [x] Arming state machine `DISARMED → ARMED → FAILSAFE` (see ARCHITECTURE.md). Arming is refused unless throttle ≤ 0.001 and the link is alive.
- [x] The console task submits requests only. `control_task` is the only caller of `motor_controller_*`.
- [x] Replace `ESP_ERROR_CHECK` in `control_task` with "log and disarm".
- [x] `main/i2c_bus.{c,h}`: `i2c_bus_init()` stores the bus handle and `i2c_bus_get()` returns it for the IMU.

Code done. The disabled startup motor test was removed because it wrote motors outside `control_task`.

**Bench results (2026-12-18, no ESCs connected):** every console and arming check in TEST_CHECKLIST §0 passed over serial: arm rejected above 0 throttle, arm/throttle accepted, 5 s timeout → `FAILSAFE`, re-arm only at throttle 0, `DISARM`, 80% cap.

**Bench results (2027-01-01, ESCs and motors connected, props off):** confirmed by the user.
- [x] `THROTTLE 0` → `ARM` → `THROTTLE 15`: all four motors spin slowly, LED on. *(The uncalibrated ESCs don't start at 10%.)*
- [x] Stop typing for more than 5 s: motors stop, LED off.
- [x] `ARM` → `THROTTLE 15` → `DISARM`: motors stop immediately.

⚠️ M1's ESC dropped its signal repeatedly on 2027-01-01 (see ESC_WIRING.md) before it was reported working. Recheck M1 at the start of every bench session and before any props-on test.

**Done when:** `idf.py build` has no warnings, and the serial console behaves exactly as before (TEST_CHECKLIST §0).

## Phase 1 — Phone control on the bench ⭐ ✅

**Goal:** arm and drive all four motors from a phone browser, props off.

- [x] `main/wifi_link.{c,h}`:
  - SoftAP `ESP-Quad`, WPA2, fixed channel, IP `192.168.4.1`;
  - `esp_http_server` with `GET /` and WebSocket `/ws`;
  - one pilot client at a time.
- [x] `sdkconfig.defaults`: `CONFIG_HTTPD_WS_SUPPORT=y`.
- [x] `board_config.h`: `WIFI_AP_SSID`, `WIFI_AP_PASSWORD`, `WIFI_AP_CHANNEL`, `LINK_TIMEOUT_MS 500`.
- [x] `main/web/index.html`, built in with `EMBED_TXTFILES`: plain JavaScript, no build step.
  - [x] Left stick: throttle (does not spring back) and yaw. Right stick: roll and pitch (springs back to centre).
  - [x] ARM slider (only works with throttle at 0) and a big **KILL** button.
  - [x] Motor test panel: pick M1–M4, capped at 15%.
  - [x] Telemetry display: state, link age, packet rate, motor outputs.
  - [x] Sends at 25–50 Hz. Stops sending when the page is hidden (`visibilitychange`).
- [x] Link failsafe: no valid packet for 500 ms, or the WebSocket closes → disarm.
- [x] Motors get the throttle on all four outputs (no mixing yet).
- [x] README: how to connect the phone.

Code done (2026-12-18): `idf.py build` passes with no warnings in project code. Throttle `t` 0..1 is scaled by `BENCH_THROTTLE_LIMIT`, so full stick = 80%.
**Bench results (2027-01-01, props off):** the KILL button, Wi-Fi off (0.38 s), closing the tab and locking the screen all fail safe within 0.5 s. After a failsafe the quad stays disarmed until re-armed at throttle 0, a second tab can't take control, and the serial backup works.
- [x] Fixed: after the phone dropped off Wi-Fi, the web server blocked for about 35 s sending telemetry to the dead socket. Telemetry now skips a silent pilot, only one telemetry frame is queued at a time, sends time out after `WEB_SEND_TIMEOUT_S`, and a failed send closes the socket. After the fix, the page reconnects within 1 s.

The remaining checks were confirmed by the user on 2027-01-01: arm blocked with throttle > 0 (the page disables the ARM slider), LED on while armed, link age < 100 ms, smooth throttle ramp without snap-back.

**Carried into Phase 2:** the motor test panel didn't spin any motor, because its 15% cap is at the uncalibrated ESCs' start point. *(Fixed in Phase 2: at 400 Hz and after calibration, every motor starts well under the cap.)*

**Done when:** TEST_CHECKLIST §1 passes. Every failsafe trigger disarms within 0.5 s.

## Phase 2 — ESC calibration, motor direction, faster PWM ✅

- [x] ESC calibration mode from the phone (max → power the ESCs → min), with clear on-screen steps. *(`FLIGHT_STATE_ESC_CAL` with HIGH/LOW phases, phone only, refused once anything has armed since boot, 30 s HIGH timeout, link loss/KILL → min pulse. The ESC CAL button sits at the top of the page's centre column. The centre column now scrolls, because the old layout hid the button below the screen edge. Calibration run on 2027-01-01 at 400 Hz: MAX → SET MIN after 12.6 s → done, clean log.)*
- [x] Confirm spin directions with the motor test: M1 CW, M2 CCW, M3 CW, M4 CCW. Swap two motor wires to fix any that are wrong. *(Done early, 2026-12-30: each ESC tested alone over the serial console at 15%. All four are correct and no wires were swapped. See ESC_WIRING.md.)*
- [x] Make `ESC_PWM_FREQUENCY_HZ` work at 400 Hz (check how `pulse_to_duty` scales). Test each ESC, and fall back to 50 Hz if one misbehaves. *(`pulse_to_duty` scales with the frequency, rounds to the nearest count, and build-time asserts check the pulse fits the period. **400 Hz passed on all four ESCs on 2027-01-01**, props off: motors start at 6%, no cutouts, clean serial log.)*
- [x] Record the ESC model and protocol in HARDWARE.md. *(Readytosky ESC-30A, servo PWM at 400 Hz.)*

**Done when:** all ESCs map throttle the same way, directions are correct, and the final PWM rate is recorded.

**Bench results (2027-01-01, props off), confirmed by the user:** after calibration, all four motors start at the same percentage. Directions are M1 CW, M2 CCW, M3 CW, M4 CCW. The final rate is 400 Hz.
⚠️ Still open: the calibration guard checks in TEST_CHECKLIST §2 (throttle > 0, armed this boot, 30 s timeout, abort paths, serial `ARM` during calibration). They haven't been run. Run them before any props-on test (§6 requires every earlier section to pass).

## Phase 3 — MPU6050 IMU + attitude ☐

- [ ] `main/imu_mpu6050.{c,h}`:
  - check WHO_AM_I `0x68` and wake the chip;
  - gyro ±1000 °/s, accel ±8 g, DLPF about 42 Hz, sample rate 1 kHz;
  - 14-byte burst read every control loop cycle.
- [ ] Gyro bias calibration at startup (2 s, still). Accel level trim stored in NVS, set from a phone button.
- [ ] Axis mapping in `board_config.h` so the IMU can be mounted in any orientation.
- [ ] `main/attitude.{c,h}`: complementary filter, giving roll, pitch and rates.
- [ ] Phone shows live roll and pitch, plus an IMU health flag. Arming is refused if the IMU is missing.

**Done when:** the displayed angles follow hand tilting correctly in sign and size, and drift is under 1° per minute at rest.

## Phase 4 — Stabilisation ☐

- [ ] `main/pid.{c,h}`: P, I and D terms, a limit on the integral, a low-pass filter on the D term, and an integral reset at low throttle or when disarmed.
- [ ] Angle loop (outer) → rate loop (inner) for roll and pitch. Rate loop only for yaw.
- [ ] `main/mixer.{c,h}`: X mixing that keeps the balance between motors when outputs saturate (gives up throttle first). Minimum spin about 5% while armed.
- [ ] PID tuning panel on the phone, with gains saved to NVS.
- [ ] Bench direction check with props off (TEST_CHECKLIST §4).

## Phase 5 — Battery & safety ☐

- [ ] Voltage divider (33k/10k) → GPIO34 (ADC1). `main/battery.{c,h}` with `adc_oneshot` + calibration and filtering.
- [ ] Warn at 10.5 V (3.5 V per cell). Land or disarm at 9.9 V (3.3 V per cell), using averaged readings.
- [ ] Tilt cutoff: disarm above 60°.
- [ ] Battery voltage and warnings on the phone.

## Phase 6 — Tethered tuning → first hover ☐ (PROPS ON)

- [ ] Tethered or test-rig rate-loop tuning (P → D → I), then angle P.
- [ ] Short-tether outdoor hover.
- [ ] First free hover: low, open field, phone within about 20 m.

## Phase 7 — Extras (optional) ☐

- Altitude-hold assist, flight logging, over-the-air firmware updates from the page, and a dedicated RC receiver (CRSF/SBUS) as the main link with the phone kept for tuning and telemetry.
