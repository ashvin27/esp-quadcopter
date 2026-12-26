# CLAUDE.md

Guidance for Claude Code when working in this repository.

## Project

ESP-IDF 5.2 firmware for an F450 quadcopter: ESP32-WROOM-32, 3S LiPo, MPU6050 IMU,
four ESCs (type not confirmed; treat them as generic servo-PWM ESCs). It will be
controlled from a phone through a Wi-Fi web app: the ESP32 runs a SoftAP and serves
the page, and control goes over a WebSocket.

The project is built **one phase at a time**. Read [docs/ROADMAP.md](docs/ROADMAP.md)
before starting any work, and only implement the phase the user asks for.

- [docs/ROADMAP.md](docs/ROADMAP.md): phases, tasks, done criteria, status
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): modules, tasks and cores, shared state, arming, message format
- [docs/HARDWARE.md](docs/HARDWARE.md): parts, pin map, wiring, ESC calibration
- [docs/TEST_CHECKLIST.md](docs/TEST_CHECKLIST.md): safety and verification steps for each phase

## Build, flash, monitor

ESP-IDF lives at `~/esp/v5.2.2/esp-idf`. Run `. $IDF_PATH/export.sh` (or use the VS Code
ESP-IDF extension) before running these:

```sh
idf.py set-target esp32          # once
idf.py build
idf.py -p /dev/tty.usbserial-0001 flash monitor   # 115200 baud, Ctrl-] to exit
```

There are no unit tests yet. A change is verified when `idf.py build` passes with no
warnings and the user runs the relevant section of `docs/TEST_CHECKLIST.md` on hardware.
Claude cannot run hardware tests. Give the user the exact steps and ask them for the
serial log.

## Layout

| Path | Purpose |
| --- | --- |
| `main/board_config.h` | **Every** pin, rate, limit and timeout. Add new tunables here, never as magic numbers. |
| `main/motor_controller.{c,h}` | LEDC PWM → ESC driver (0.0–1.0 → 1000–2000 µs, clamped). |
| `main/flight_state.{c,h}` | Shared pilot command + DISARMED/ARMED/FAILSAFE state machine (spinlock). The only shared state between tasks. |
| `main/i2c_bus.{c,h}` | IMU I²C master bus; `i2c_bus_get()` for the IMU driver. |
| `main/main.c` | Startup, serial bench console, 250 Hz `control_task`. |
| `main/wifi_link.{c,h}` | SoftAP, HTTP server (`GET /`), pilot WebSocket `/ws`, 10 Hz telemetry. |
| `main/web/index.html` | Phone web app (plain JS), embedded with `EMBED_TXTFILES`. |
| `docs/` | Roadmap and design docs (keep them up to date). |

Planned modules (see ARCHITECTURE.md): `imu_mpu6050`, `attitude`, `pid`, `mixer`, `battery`.

## Coding conventions

- C (ESP-IDF defaults), 4-space indent, `snake_case`, functions prefixed with their module name (`motor_controller_*`).
- Use the new ESP-IDF 5.x drivers (`driver/i2c_master.h`, `esp_adc/adc_oneshot.h`), not the legacy ones.
- Return `esp_err_t` and propagate errors with `ESP_RETURN_ON_ERROR`. Check each float for `isfinite` before it reaches the motors.
- Keep modules small with a clear `.h` API. Register new sources in `main/CMakeLists.txt`.
- Add new sdkconfig options to `sdkconfig.defaults`, not just `sdkconfig`.

## Safety rules (must follow)

1. **Only `control_task` writes to the motors.** Other tasks (console, Wi-Fi) submit requests through `flight_state`.
2. **No `ESP_ERROR_CHECK` inside the control loop or any code that runs while armed.** On error, log it and disarm.
3. **Never remove or weaken a failsafe, arming check, or throttle cap** (`BENCH_THROTTLE_LIMIT`, link timeout, tilt cutoff, low-battery cutoff) unless the user explicitly asks.
4. The firmware must boot **disarmed** with minimum-pulse outputs. Arming always requires throttle at 0.
5. Any new shared state between tasks must be protected (mutex, critical section or atomics).
6. Every hardware test instruction given to the user must say **propellers removed** unless it's an explicit Phase 6 flight test.
7. Battery ADC must use an **ADC1** pin (GPIO32–39). ADC2 doesn't work while Wi-Fi is on.

## Workflow

- Implement one roadmap phase (or the sub-task the user names) per session. Don't build ahead.
- When a phase's code is done, tick its tasks in `docs/ROADMAP.md`. Mark it complete only after the user confirms the hardware checks passed.
- Keep `README.md`, `docs/HARDWARE.md` and `board_config.h` in agreement when pins or settings change.
