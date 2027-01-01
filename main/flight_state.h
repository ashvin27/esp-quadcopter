#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "motor_controller.h"

// Single owner of the pilot command and arming state shared between tasks.
// Every function is safe to call from any task; the control loop reads the
// state through flight_state_update() once per cycle.

typedef enum {
    FLIGHT_SOURCE_NONE = 0,
    FLIGHT_SOURCE_SERIAL,
    FLIGHT_SOURCE_PHONE,
    FLIGHT_SOURCE_COUNT,
} flight_source_t;

typedef enum {
    FLIGHT_STATE_DISARMED = 0,
    FLIGHT_STATE_ARMED,
    FLIGHT_STATE_FAILSAFE,
    FLIGHT_STATE_ESC_CAL,    // ESC throttle-range calibration (phone only, see below)
} flight_arming_state_t;

typedef enum {
    FLIGHT_ESC_CAL_NONE = 0,
    FLIGHT_ESC_CAL_HIGH,     // Outputs at maximum pulse, waiting for the ESCs to power up.
    FLIGHT_ESC_CAL_LOW,      // Outputs at minimum pulse, ESCs store the range.
} flight_esc_cal_phase_t;

typedef enum {
    FLIGHT_FAILSAFE_NONE = 0,
    FLIGHT_FAILSAFE_LINK_TIMEOUT,
    FLIGHT_FAILSAFE_LINK_CLOSED,
    FLIGHT_FAILSAFE_OUTPUT_ERROR,
    FLIGHT_FAILSAFE_ESC_CAL_TIMEOUT,
} flight_failsafe_reason_t;

#define FLIGHT_NO_TEST_MOTOR (-1)

typedef struct {
    float throttle;      // 0..BENCH_THROTTLE_LIMIT
    float roll;          // -1..1
    float pitch;         // -1..1
    float yaw;           // -1..1
    int8_t test_motor;   // FLIGHT_NO_TEST_MOTOR, or 0..MOTOR_COUNT-1 (needs throttle 0)
    float test_value;    // 0..MOTOR_TEST_LIMIT
} flight_command_t;

typedef struct {
    flight_arming_state_t state;
    flight_source_t owner;  // Source that armed; only it may send commands while armed.
    flight_command_t command;
    flight_failsafe_reason_t failsafe_reason;
    flight_esc_cal_phase_t esc_cal_phase;  // FLIGHT_ESC_CAL_NONE unless state is ESC_CAL.
} flight_snapshot_t;

typedef struct {
    flight_arming_state_t state;
    flight_source_t owner;
    flight_failsafe_reason_t failsafe_reason;
    float outputs[MOTOR_COUNT];
    uint32_t phone_link_age_ms;
    flight_esc_cal_phase_t esc_cal_phase;
    uint32_t esc_cal_remaining_ms;  // Time left in the HIGH phase, else 0.
    bool esc_cal_allowed;           // A calibration start would pass the state checks.
} flight_telemetry_t;

esp_err_t flight_state_init(void);

// A command with every axis at 0 and no motor test.
flight_command_t flight_state_idle_command(void);

// Refreshes the link timer of a source (any recognised message counts).
void flight_state_note_link(flight_source_t source);

// ESP_ERR_INVALID_ARG: value non-finite or out of range, or a motor test with
// throttle above ARM_THROTTLE_MAX.
// ESP_ERR_INVALID_STATE: armed (or in ESC_CAL) and the source is not the owner.
esp_err_t flight_state_submit_command(flight_source_t source,
                                      const flight_command_t *command);

// One call = one arm request edge. ESP_ERR_INVALID_STATE when throttle is
// above ARM_THROTTLE_MAX, the source link is stale, already armed, or an ESC
// calibration is running.
esp_err_t flight_state_request_arm(flight_source_t source);

// Any source may disarm (serial DISARM, phone KILL).
esp_err_t flight_state_request_disarm(flight_source_t source);

// Arm switch turned off: ARMED, ESC_CAL or FAILSAFE -> DISARMED, but only when `source`
// owns the arming. Never disarms another source.
void flight_state_release_arm(flight_source_t source);

// The source's connection closed: its link becomes stale at once and, if it
// owns an ARMED or ESC_CAL state, FAILSAFE is entered immediately.
void flight_state_link_closed(flight_source_t source);

// ESC calibration (Phase 2). Start: DISARMED/FAILSAFE -> ESC_CAL (HIGH, outputs
// at maximum pulse). Only the phone may start it, with throttle at 0 and a live
// link. ESP_ERR_NOT_ALLOWED: something armed since boot (reboot to calibrate,
// because the battery is probably connected). ESP_ERR_INVALID_STATE: any other
// check failed. The calling source owns the calibration.
// Link loss, WebSocket close or ESC_CAL_HIGH_TIMEOUT_MS in HIGH -> FAILSAFE.
// flight_state_request_disarm() ends it from any source.
esp_err_t flight_state_request_esc_cal(flight_source_t source);

// HIGH -> LOW (outputs at minimum pulse). ESP_ERR_INVALID_STATE unless the
// source owns a calibration in the HIGH phase.
esp_err_t flight_state_confirm_esc_cal(flight_source_t source);

// ARMED or ESC_CAL -> FAILSAFE with throttle forced to 0. No effect otherwise.
void flight_state_trigger_failsafe(flight_failsafe_reason_t reason);

// Runs the link-timeout check and copies the current state, atomically.
void flight_state_update(int64_t now_us, flight_snapshot_t *snapshot);

// control_task publishes what it wrote to the motors, for telemetry.
void flight_state_publish_outputs(const float outputs[MOTOR_COUNT]);
void flight_state_get_telemetry(int64_t now_us, flight_telemetry_t *telemetry);

const char *flight_state_name(flight_arming_state_t state);
const char *flight_state_failsafe_name(flight_failsafe_reason_t reason);
const char *flight_state_source_name(flight_source_t source);
const char *flight_state_esc_cal_name(flight_esc_cal_phase_t phase);  // "", "high", "low"
