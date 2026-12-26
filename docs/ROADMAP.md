# Roadmap

Goal: a stable, self-levelling F450 quadcopter flown from a phone web app over Wi-Fi.
Each phase is implemented and hardware-tested before the next one starts.

**Status key:** ✅ done · ⏳ next · ☐ not started

| Phase | Title | Props | Status |
| --- | --- | --- | --- |
| — | Bench scaffold + single-motor tests | off | ✅ |
| 0 | Groundwork: safe shared state & arming | off | ⏳ |
| 1 | Phone control on the bench ⭐ | off | ⏳ |
| 2 | ESC calibration, motor direction, faster PWM | off | ☐ |
| 3 | MPU6050 IMU + attitude estimate | off | ☐ |
| 4 | Stabilisation: PID + mixer | off | ☐ |
| 5 | Battery monitor & safety cutoffs | off | ☐ |
| 6 | Tethered tuning → first hover | **on** | ☐ |
| 7 | Extras (optional) | — | ☐ |

---

## ✅ Completed: bench scaffold

- [x] ESP-IDF project, LEDC 50 Hz PWM on GPIO 19/26/27/14, I²C bus on 21/22, status LED on 2.
- [x] Serial console (`ARM`, `DISARM`, `THROTTLE`, `STATUS`) with a 5 s command timeout.
- [x] Every motor tested one at a time, and each one spins.

---

## Phase 0 — Groundwork ⏳

**Goal:** make the firmware safe to extend before adding Wi-Fi.

- [x] `main/flight_state.{c,h}`: a single mutex-protected store for the pilot command (throttle, roll, pitch, yaw), the command source and timestamp, and the arming state.
- [x] Arming state machine `DISARMED → ARMED → FAILSAFE` (see ARCHITECTURE.md). Arming is refused unless throttle ≤ 0.001 and the link is alive.
- [x] The console task submits requests only. `control_task` is the only caller of `motor_controller_*`.
- [x] Replace `ESP_ERROR_CHECK` in `control_task` with "log and disarm".
- [x] `main/i2c_bus.{c,h}`: `i2c_bus_init()` stores the bus handle and `i2c_bus_get()` returns it for the IMU.

Code done. The disabled startup motor test was removed because it wrote motors outside `control_task`.

**Bench results (2026-12-18, no ESCs connected):** every console and arming check in TEST_CHECKLIST §0 passed over serial: arm rejected above 0 throttle, arm/throttle accepted, 5 s timeout → `FAILSAFE`, re-arm only at throttle 0, `DISARM`, 80% cap.

**⚠️ Still to test with the ESCs and motors connected (props off):** this is the only thing left before Phase 0 is complete.
- [ ] `THROTTLE 0` → `ARM` → `THROTTLE 10`: all four motors spin slowly, LED on.
- [ ] Stop typing for more than 5 s: motors stop, LED off.
- [ ] `ARM` → `THROTTLE 10` → `DISARM`: motors stop immediately.

**Done when:** `idf.py build` has no warnings, and the serial console behaves exactly as before (TEST_CHECKLIST §0).

## Phase 1 — Phone control on the bench ⭐ ⏳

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
**⚠️ Still to test on hardware (props off):** TEST_CHECKLIST §1.

**Done when:** TEST_CHECKLIST §1 passes. Every failsafe trigger disarms within 0.5 s.

## Phase 2 — ESC calibration, motor direction, faster PWM ☐

- [ ] ESC calibration mode from the phone (max → power the ESCs → min), with clear on-screen steps.
- [ ] Confirm spin directions with the motor test: M1 CW, M2 CCW, M3 CW, M4 CCW. Swap two motor wires to fix any that are wrong.
- [ ] Make `ESC_PWM_FREQUENCY_HZ` work at 400 Hz (check how `pulse_to_duty` scales). Test each ESC, and fall back to 50 Hz if one misbehaves.
- [ ] Record the ESC model and protocol in HARDWARE.md.

**Done when:** all ESCs map throttle the same way, directions are correct, and the final PWM rate is recorded.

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
