#include "flight_state.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

#include "board_config.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;

// All fields below are only accessed while holding `lock`.
static flight_arming_state_t state = FLIGHT_STATE_DISARMED;
static flight_source_t owner = FLIGHT_SOURCE_NONE;
static flight_command_t command;
static flight_failsafe_reason_t failsafe_reason = FLIGHT_FAILSAFE_NONE;
static int64_t last_seen_us[FLIGHT_SOURCE_COUNT];
static float published_outputs[MOTOR_COUNT];

static bool source_valid(flight_source_t source)
{
    return source > FLIGHT_SOURCE_NONE && source < FLIGHT_SOURCE_COUNT;
}

static int64_t source_timeout_us(flight_source_t source)
{
    switch (source) {
    case FLIGHT_SOURCE_SERIAL:
        return (int64_t)COMMAND_TIMEOUT_MS * 1000;
    case FLIGHT_SOURCE_PHONE:
        return (int64_t)LINK_TIMEOUT_MS * 1000;
    default:
        return 0;  // Unknown source: always treated as stale.
    }
}

// Caller holds `lock`.
static bool link_alive_locked(flight_source_t source, int64_t now_us)
{
    return source_valid(source) &&
           now_us - last_seen_us[source] <= source_timeout_us(source);
}

static bool axis_valid(float value)
{
    return isfinite(value) && value >= -1.0f && value <= 1.0f;
}

flight_command_t flight_state_idle_command(void)
{
    return (flight_command_t){.test_motor = FLIGHT_NO_TEST_MOTOR};
}

static bool motor_test_valid(const flight_command_t *requested)
{
    if (requested->test_motor == FLIGHT_NO_TEST_MOTOR) {
        return true;
    }
    return requested->test_motor >= 0 && requested->test_motor < MOTOR_COUNT &&
           requested->throttle <= ARM_THROTTLE_MAX &&
           isfinite(requested->test_value) && requested->test_value >= 0.0f &&
           requested->test_value <= MOTOR_TEST_LIMIT;
}

esp_err_t flight_state_init(void)
{
    const int64_t now_us = esp_timer_get_time();
    portENTER_CRITICAL(&lock);
    state = FLIGHT_STATE_DISARMED;
    owner = FLIGHT_SOURCE_NONE;
    command = flight_state_idle_command();
    failsafe_reason = FLIGHT_FAILSAFE_NONE;
    memset(published_outputs, 0, sizeof(published_outputs));
    for (int index = 0; index < FLIGHT_SOURCE_COUNT; ++index) {
        last_seen_us[index] = now_us;
    }
    portEXIT_CRITICAL(&lock);
    return ESP_OK;
}

void flight_state_note_link(flight_source_t source)
{
    if (!source_valid(source)) {
        return;
    }
    const int64_t now_us = esp_timer_get_time();
    portENTER_CRITICAL(&lock);
    last_seen_us[source] = now_us;
    portEXIT_CRITICAL(&lock);
}

esp_err_t flight_state_submit_command(flight_source_t source,
                                      const flight_command_t *requested)
{
    if (!source_valid(source) || requested == NULL ||
        !isfinite(requested->throttle) || requested->throttle < 0.0f ||
        requested->throttle > BENCH_THROTTLE_LIMIT ||
        !axis_valid(requested->roll) || !axis_valid(requested->pitch) ||
        !axis_valid(requested->yaw) || !motor_test_valid(requested)) {
        return ESP_ERR_INVALID_ARG;
    }

    const int64_t now_us = esp_timer_get_time();
    esp_err_t result = ESP_OK;
    portENTER_CRITICAL(&lock);
    if (state == FLIGHT_STATE_ARMED && source != owner) {
        result = ESP_ERR_INVALID_STATE;
    } else {
        command = *requested;
        last_seen_us[source] = now_us;
    }
    portEXIT_CRITICAL(&lock);
    return result;
}

esp_err_t flight_state_request_arm(flight_source_t source)
{
    if (!source_valid(source)) {
        return ESP_ERR_INVALID_ARG;
    }

    const int64_t now_us = esp_timer_get_time();
    esp_err_t result = ESP_OK;
    portENTER_CRITICAL(&lock);
    if (state == FLIGHT_STATE_ARMED || !(command.throttle <= ARM_THROTTLE_MAX) ||
        !link_alive_locked(source, now_us)) {
        result = ESP_ERR_INVALID_STATE;
    } else {
        state = FLIGHT_STATE_ARMED;
        owner = source;
        failsafe_reason = FLIGHT_FAILSAFE_NONE;
    }
    portEXIT_CRITICAL(&lock);
    return result;
}

esp_err_t flight_state_request_disarm(flight_source_t source)
{
    if (!source_valid(source)) {
        return ESP_ERR_INVALID_ARG;
    }
    portENTER_CRITICAL(&lock);
    state = FLIGHT_STATE_DISARMED;
    owner = FLIGHT_SOURCE_NONE;
    command = flight_state_idle_command();
    failsafe_reason = FLIGHT_FAILSAFE_NONE;
    portEXIT_CRITICAL(&lock);
    return ESP_OK;
}

void flight_state_release_arm(flight_source_t source)
{
    if (!source_valid(source)) {
        return;
    }
    portENTER_CRITICAL(&lock);
    if (state != FLIGHT_STATE_DISARMED && owner == source) {
        state = FLIGHT_STATE_DISARMED;
        owner = FLIGHT_SOURCE_NONE;
        command = flight_state_idle_command();
        failsafe_reason = FLIGHT_FAILSAFE_NONE;
    }
    portEXIT_CRITICAL(&lock);
}

// Caller holds `lock`.
static void trigger_failsafe_locked(flight_failsafe_reason_t reason)
{
    if (state != FLIGHT_STATE_ARMED) {
        return;
    }
    state = FLIGHT_STATE_FAILSAFE;
    failsafe_reason = reason;
    command = flight_state_idle_command();
}

void flight_state_trigger_failsafe(flight_failsafe_reason_t reason)
{
    portENTER_CRITICAL(&lock);
    trigger_failsafe_locked(reason);
    portEXIT_CRITICAL(&lock);
}

void flight_state_link_closed(flight_source_t source)
{
    if (!source_valid(source)) {
        return;
    }
    portENTER_CRITICAL(&lock);
    // Push the timestamp past the timeout so the link reads as stale.
    last_seen_us[source] = esp_timer_get_time() - source_timeout_us(source) - 1;
    if (state == FLIGHT_STATE_ARMED && owner == source) {
        trigger_failsafe_locked(FLIGHT_FAILSAFE_LINK_CLOSED);
    }
    portEXIT_CRITICAL(&lock);
}

void flight_state_update(int64_t now_us, flight_snapshot_t *snapshot)
{
    portENTER_CRITICAL(&lock);
    if (state == FLIGHT_STATE_ARMED && !link_alive_locked(owner, now_us)) {
        trigger_failsafe_locked(FLIGHT_FAILSAFE_LINK_TIMEOUT);
    }
    if (snapshot != NULL) {
        snapshot->state = state;
        snapshot->owner = owner;
        snapshot->command = command;
        snapshot->failsafe_reason = failsafe_reason;
    }
    portEXIT_CRITICAL(&lock);
}

void flight_state_publish_outputs(const float outputs[MOTOR_COUNT])
{
    if (outputs == NULL) {
        return;
    }
    portENTER_CRITICAL(&lock);
    memcpy(published_outputs, outputs, sizeof(published_outputs));
    portEXIT_CRITICAL(&lock);
}

void flight_state_get_telemetry(int64_t now_us, flight_telemetry_t *telemetry)
{
    if (telemetry == NULL) {
        return;
    }
    portENTER_CRITICAL(&lock);
    telemetry->state = state;
    telemetry->owner = owner;
    telemetry->failsafe_reason = failsafe_reason;
    memcpy(telemetry->outputs, published_outputs, sizeof(telemetry->outputs));
    const int64_t age_us = now_us - last_seen_us[FLIGHT_SOURCE_PHONE];
    portEXIT_CRITICAL(&lock);

    const int64_t age_ms = age_us < 0 ? 0 : age_us / 1000;
    telemetry->phone_link_age_ms = age_ms > UINT32_MAX ? UINT32_MAX : (uint32_t)age_ms;
}

const char *flight_state_name(flight_arming_state_t value)
{
    switch (value) {
    case FLIGHT_STATE_DISARMED:
        return "DISARMED";
    case FLIGHT_STATE_ARMED:
        return "ARMED";
    case FLIGHT_STATE_FAILSAFE:
        return "FAILSAFE";
    default:
        return "UNKNOWN";
    }
}

const char *flight_state_failsafe_name(flight_failsafe_reason_t reason)
{
    switch (reason) {
    case FLIGHT_FAILSAFE_NONE:
        return "none";
    case FLIGHT_FAILSAFE_LINK_TIMEOUT:
        return "link timeout";
    case FLIGHT_FAILSAFE_LINK_CLOSED:
        return "link closed";
    case FLIGHT_FAILSAFE_OUTPUT_ERROR:
        return "output error";
    default:
        return "unknown";
    }
}

const char *flight_state_source_name(flight_source_t source)
{
    switch (source) {
    case FLIGHT_SOURCE_NONE:
        return "none";
    case FLIGHT_SOURCE_SERIAL:
        return "serial";
    case FLIGHT_SOURCE_PHONE:
        return "phone";
    default:
        return "unknown";
    }
}
