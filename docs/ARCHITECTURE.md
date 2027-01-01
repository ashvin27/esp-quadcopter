# Architecture

This is the target design. Modules marked *(planned)* don't exist yet; see
[ROADMAP.md](ROADMAP.md) for when each one is built.

## Data flow

```text
 Phone browser (index.html)
      │  WebSocket /ws  — control 25–50 Hz ↑ , telemetry 10 Hz ↓
      ▼
 wifi_link (core 0)        console_task (UART0, backup link)
      │ submit command           │ submit command
      └──────────┬───────────────┘
                 ▼
          flight_state  (mutex)  ← pilot cmd, arm request, timestamps, arming state
                 │ snapshot
                 ▼
 control_task (core 1, 250 Hz, prio 10)
   imu_mpu6050 → attitude → pid (angle → rate) → mixer → motor_controller → 4× ESC
                 ▲
   battery (ADC1) / tilt / link-age checks → failsafe → disarm
```

## Modules

| Module | Status | Responsibility |
| --- | --- | --- |
| `board_config.h` | exists | All pins, rates, limits, timeouts |
| `motor_controller` | exists | LEDC PWM output, clamping, disarm = min pulse |
| `flight_state` | exists | Shared state + arming state machine, the only owner of the command and arm data (spinlock-protected) |
| `i2c_bus` | exists | Creates the IMU I²C master bus and hands out its handle |
| `wifi_link` | exists | SoftAP, HTTP server, WebSocket parse/validate, telemetry push |
| `web/index.html` | exists | Phone UI: sticks, arm, kill, motor test, telemetry, later tuning |
| `imu_mpu6050` | planned (P3) | Sensor setup, burst read, bias and trim calibration |
| `attitude` | planned (P3) | Complementary filter → roll/pitch angles, gyro rates |
| `pid` | planned (P4) | Generic PID controller |
| `mixer` | planned (P4) | X-frame mixing that keeps the balance between motors when outputs saturate |
| `battery` | planned (P5) | ADC1 voltage, filtering, warning levels |

## Tasks and cores

| Task | Core | Priority | Rate | Notes |
| --- | --- | --- | --- | --- |
| `control_task` | 1 | 10 | 250 Hz (`xTaskDelayUntil`) | **Only** task that writes motors |
| Wi-Fi / lwIP / httpd | 0 | IDF default | event-driven | WebSocket handler copies data into `flight_state` and returns |
| `console_task` | any | 5 | 20 ms poll | Backup serial link |
| telemetry | 0 | 4 | 10 Hz | `httpd_ws_send_frame_async` to the pilot client |

## Shared-state rules

- Every value shared between tasks goes through `flight_state` behind a mutex (or a spinlock for very short sections).
- `control_task` takes a **snapshot** of the command at the start of each cycle and never holds the lock while doing slow work.
- Timestamps come from `esp_timer_get_time()` (µs, `int64_t`) and are only read or written under the lock.

## Arming state machine

```text
            arm request && throttle==0 && link alive && sensors OK
 DISARMED ─────────────────────────────────────────────────────────▶ ARMED
    ▲                                                                  │
    │ disarm / KILL                                                    │ link lost (>500 ms) /
    │                                                                  │ WS closed / tilt > 60° /
    │                                                                  │ battery critical / output error
    │         throttle back to 0 && arm released                       ▼
    └──────────────────────────────────────────────────────────── FAILSAFE
```

- In `DISARMED` and `FAILSAFE`, every output is the minimum pulse.
- Leaving `FAILSAFE` needs throttle at 0 and the arm switch turned off and back on, so it can't spin up again by itself.
- Over serial, `ARM` is a one-shot request, so a fresh `ARM` at throttle 0 leaves `FAILSAFE`; `DISARM` returns to `DISARMED`. The failsafe forces throttle to 0.
- The source of the last arm request is recorded (phone or serial). Only that source can send throttle while armed.

### ESC calibration (`ESC_CAL`, Phase 2)

```text
 DISARMED / FAILSAFE ──esc_calib start──▶ ESC_CAL/HIGH ──confirm──▶ ESC_CAL/LOW ──done──▶ DISARMED
  (phone only, throttle 0, link alive,      2000 µs all          1000 µs all
   nothing armed since boot)                  │  link lost / WS closed / 30 s timeout → FAILSAFE
                                              │  KILL / serial DISARM → DISARMED
```

- The phone owns the calibration, like arming. Arm requests are refused while it runs.
- `control_task` calls `motor_controller_write_calibration()` in this state. The pilot throttle and motor tests are ignored. The LED blinks at 4 Hz.
- The "nothing armed since boot" rule exists because a maximum pulse with the battery connected spins every motor at full power. After motors have run, the battery is probably connected.

## WebSocket protocol (v1, JSON)

Phone → ESP32 (25–50 Hz):

```json
{"seq": 1234, "t": 0.00, "r": 0.00, "p": 0.00, "y": 0.00, "arm": 0}
```

- `t` 0..1, scaled by `BENCH_THROTTLE_LIMIT` on the ESP32 (full stick = 80% while that cap exists). `r`, `p`, `y` −1..1. `arm` 0/1. `seq` increments by 1 each packet; a packet whose `seq` is not above the last one is dropped.
- `arm` is the switch **level**. The ESP32 acts on edges: 0→1 = arm request (`flight_state_request_arm`), 1→0 = `flight_state_release_arm` (disarms, or clears `FAILSAFE`, only if the phone owns the arming). A new pilot connection starts as if `arm` were 1, so it must send 0 before it can arm.
- `"cmd":"kill"` is acted on immediately, before any other field is checked, and disarms whichever link is armed.
- `"cmd":"motor_test"` is only accepted with `t` = 0 and only drives a motor while ARMED. The test lasts as long as packets keep carrying it (the page sends it while the button is held).
- Only one WebSocket client is the pilot. Another client gets `{"busy":1}` and is closed, unless the current pilot has been silent for more than `LINK_TIMEOUT_MS`, in which case the new client takes over (and must still send arm 0→1 to arm).
- Optional `"cmd"` field for one-off actions: `"kill"`, `"motor_test"` (+ `"m":1-4`, `"v":0..0.15`), `"esc_calib"` (+ `"step":"start"|"confirm"|"done"`), `"calib_level"`, `"pid"` (+ gains).
- `"cmd":"esc_calib"` is sent once, in one otherwise normal and fully validated packet. `start` needs `t` = 0. `done` disarms.
- Invalid JSON, values out of range or non-finite numbers → the packet is ignored and does **not** refresh the link timer.

ESP32 → phone (10 Hz):

```json
{"state": "ARMED", "fs": "none", "owner": "phone", "link_ms": 12, "rate": 40,
 "m": [0.10,0.10,0.10,0.10], "cal": "", "cal_s": 0, "calok": 0,
 "roll": 0.0, "pitch": 0.0, "vbat": 11.8, "warn": ""}
```

- `fs` is the failsafe reason, `owner` the link that armed, `link_ms` the age of the last valid phone packet, `rate` valid packets per second.
- `cal` is the ESC calibration phase (`""`, `"high"`, `"low"`), `cal_s` the seconds left before the HIGH timeout, `calok` 1 when a calibration start would be accepted by state (DISARMED/FAILSAFE and nothing armed since boot).
- Telemetry is sent from the httpd task (`httpd_queue_work`), so it never overlaps with other sends.

Fields appear as their phase lands (`roll`/`pitch` P3, `vbat` P5).

## Failsafes summary

| Trigger | Threshold | Action | Phase |
| --- | --- | --- | --- |
| Serial command timeout | 5000 ms (`COMMAND_TIMEOUT_MS`) | Disarm | existing |
| Phone link loss | 500 ms | Disarm | 1 |
| WebSocket closed | immediate | Disarm | 1 |
| KILL button | immediate | Disarm | 1 |
| Motor write error | immediate | Log + disarm | 0 |
| ESC calibration left at max | 30 s (`ESC_CAL_HIGH_TIMEOUT_MS`) | Min pulse + FAILSAFE | 2 |
| IMU missing / bad data | at arm or runtime | Refuse arm / disarm | 3 |
| Tilt | > 60° | Disarm | 5 |
| Battery critical | 3.3 V per cell, averaged | Land / disarm | 5 |
