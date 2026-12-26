#pragma once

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
} flight_arming_state_t;

typedef enum {
    FLIGHT_FAILSAFE_NONE = 0,
    FLIGHT_FAILSAFE_LINK_TIMEOUT,
    FLIGHT_FAILSAFE_LINK_CLOSED,
    FLIGHT_FAILSAFE_OUTPUT_ERROR,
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
} flight_snapshot_t;

typedef struct {
    flight_arming_state_t state;
    flight_source_t owner;
    flight_failsafe_reason_t failsafe_reason;
    float outputs[MOTOR_COUNT];
    uint32_t phone_link_age_ms;
} flight_telemetry_t;

esp_err_t flight_state_init(void);

// A command with every axis at 0 and no motor test.
flight_command_t flight_state_idle_command(void);

// Refreshes the link timer of a source (any recognised message counts).
void flight_state_note_link(flight_source_t source);

// ESP_ERR_INVALID_ARG: value non-finite or out of range, or a motor test with
// throttle above ARM_THROTTLE_MAX.
// ESP_ERR_INVALID_STATE: armed and the source is not the owner.
esp_err_t flight_state_submit_command(flight_source_t source,
                                      const flight_command_t *command);

// One call = one arm request edge. ESP_ERR_INVALID_STATE when throttle is
// above ARM_THROTTLE_MAX, the source link is stale, or already armed.
esp_err_t flight_state_request_arm(flight_source_t source);

// Any source may disarm (serial DISARM, phone KILL).
esp_err_t flight_state_request_disarm(flight_source_t source);

// Arm switch turned off: ARMED or FAILSAFE -> DISARMED, but only when `source`
// owns the arming. Never disarms another source.
void flight_state_release_arm(flight_source_t source);

// The source's connection closed: its link becomes stale at once and, if it
// owns an ARMED state, FAILSAFE is entered immediately.
void flight_state_link_closed(flight_source_t source);

// ARMED -> FAILSAFE with throttle forced to 0. No effect when not armed.
void flight_state_trigger_failsafe(flight_failsafe_reason_t reason);

// Runs the link-timeout check and copies the current state, atomically.
void flight_state_update(int64_t now_us, flight_snapshot_t *snapshot);

// control_task publishes what it wrote to the motors, for telemetry.
void flight_state_publish_outputs(const float outputs[MOTOR_COUNT]);
void flight_state_get_telemetry(int64_t now_us, flight_telemetry_t *telemetry);

const char *flight_state_name(flight_arming_state_t state);
const char *flight_state_failsafe_name(flight_failsafe_reason_t reason);
const char *flight_state_source_name(flight_source_t source);
