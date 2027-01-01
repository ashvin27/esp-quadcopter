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
static flight_esc_cal_phase_t esc_cal_phase = FLIGHT_ESC_CAL_NONE;
static int64_t esc_cal_high_since_us;
// Set on the first successful arm. ESC calibration is refused afterwards: once
// motors have run this boot, the battery is probably connected, and a maximum
// pulse would then spin every motor at full power.
static bool armed_since_boot;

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

// A source that owns the outputs: ARMED, or running an ESC calibration.
// Caller holds `lock`.
static bool outputs_owned_locked(void)
{
    return state == FLIGHT_STATE_ARMED || state == FLIGHT_STATE_ESC_CAL;
}

// Caller holds `lock`.
static void set_disarmed_locked(void)
{
    state = FLIGHT_STATE_DISARMED;
    owner = FLIGHT_SOURCE_NONE;
    command = flight_state_idle_command();
    failsafe_reason = FLIGHT_FAILSAFE_NONE;
    esc_cal_phase = FLIGHT_ESC_CAL_NONE;
}

// Caller holds `lock`.
static bool esc_cal_allowed_locked(void)
{
    return !armed_since_boot &&
           (state == FLIGHT_STATE_DISARMED || state == FLIGHT_STATE_FAILSAFE);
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
    set_disarmed_locked();
    armed_since_boot = false;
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
    if (outputs_owned_locked() && source != owner) {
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
    if (outputs_owned_locked() || !(command.throttle <= ARM_THROTTLE_MAX) ||
        !link_alive_locked(source, now_us)) {
        result = ESP_ERR_INVALID_STATE;
    } else {
        state = FLIGHT_STATE_ARMED;
        owner = source;
        failsafe_reason = FLIGHT_FAILSAFE_NONE;
        esc_cal_phase = FLIGHT_ESC_CAL_NONE;
        armed_since_boot = true;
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
    set_disarmed_locked();
    portEXIT_CRITICAL(&lock);
    return ESP_OK;
}

esp_err_t flight_state_request_esc_cal(flight_source_t source)
{
    if (source != FLIGHT_SOURCE_PHONE) {
        return ESP_ERR_INVALID_ARG;
    }

    const int64_t now_us = esp_timer_get_time();
    esp_err_t result = ESP_OK;
    portENTER_CRITICAL(&lock);
    if (armed_since_boot) {
        result = ESP_ERR_NOT_ALLOWED;
    } else if (!esc_cal_allowed_locked() ||
               !(command.throttle <= ARM_THROTTLE_MAX) ||
               !link_alive_locked(source, now_us)) {
        result = ESP_ERR_INVALID_STATE;
    } else {
        state = FLIGHT_STATE_ESC_CAL;
        owner = source;
        failsafe_reason = FLIGHT_FAILSAFE_NONE;
        command = flight_state_idle_command();
        esc_cal_phase = FLIGHT_ESC_CAL_HIGH;
        esc_cal_high_since_us = now_us;
    }
    portEXIT_CRITICAL(&lock);
    return result;
}

esp_err_t flight_state_confirm_esc_cal(flight_source_t source)
{
    esp_err_t result = ESP_OK;
    portENTER_CRITICAL(&lock);
    if (state != FLIGHT_STATE_ESC_CAL || owner != source ||
        esc_cal_phase != FLIGHT_ESC_CAL_HIGH) {
        result = ESP_ERR_INVALID_STATE;
    } else {
        esc_cal_phase = FLIGHT_ESC_CAL_LOW;
    }
    portEXIT_CRITICAL(&lock);
    return result;
}

void flight_state_release_arm(flight_source_t source)
{
    if (!source_valid(source)) {
        return;
    }
    portENTER_CRITICAL(&lock);
    if (state != FLIGHT_STATE_DISARMED && owner == source) {
        set_disarmed_locked();
    }
    portEXIT_CRITICAL(&lock);
}

// Caller holds `lock`.
static void trigger_failsafe_locked(flight_failsafe_reason_t reason)
{
    if (!outputs_owned_locked()) {
        return;
    }
    state = FLIGHT_STATE_FAILSAFE;
    failsafe_reason = reason;
    command = flight_state_idle_command();
    esc_cal_phase = FLIGHT_ESC_CAL_NONE;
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
    if (outputs_owned_locked() && owner == source) {
        trigger_failsafe_locked(FLIGHT_FAILSAFE_LINK_CLOSED);
    }
    portEXIT_CRITICAL(&lock);
}

void flight_state_update(int64_t now_us, flight_snapshot_t *snapshot)
{
    portENTER_CRITICAL(&lock);
    if (outputs_owned_locked() && !link_alive_locked(owner, now_us)) {
        trigger_failsafe_locked(FLIGHT_FAILSAFE_LINK_TIMEOUT);
    }
    if (state == FLIGHT_STATE_ESC_CAL && esc_cal_phase == FLIGHT_ESC_CAL_HIGH &&
        now_us - esc_cal_high_since_us > (int64_t)ESC_CAL_HIGH_TIMEOUT_MS * 1000) {
        trigger_failsafe_locked(FLIGHT_FAILSAFE_ESC_CAL_TIMEOUT);
    }
    if (snapshot != NULL) {
        snapshot->state = state;
        snapshot->owner = owner;
        snapshot->command = command;
        snapshot->failsafe_reason = failsafe_reason;
        snapshot->esc_cal_phase = esc_cal_phase;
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
    telemetry->esc_cal_phase = esc_cal_phase;
    telemetry->esc_cal_allowed = esc_cal_allowed_locked();
    int64_t cal_left_us = 0;
    if (esc_cal_phase == FLIGHT_ESC_CAL_HIGH) {
        cal_left_us = (int64_t)ESC_CAL_HIGH_TIMEOUT_MS * 1000 -
                      (now_us - esc_cal_high_since_us);
    }
    portEXIT_CRITICAL(&lock);

    telemetry->esc_cal_remaining_ms =
        cal_left_us > 0 ? (uint32_t)(cal_left_us / 1000) : 0;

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
    case FLIGHT_STATE_ESC_CAL:
        return "ESC_CAL";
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
    case FLIGHT_FAILSAFE_ESC_CAL_TIMEOUT:
        return "ESC calibration timeout";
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

const char *flight_state_esc_cal_name(flight_esc_cal_phase_t phase)
{
    switch (phase) {
    case FLIGHT_ESC_CAL_HIGH:
        return "high";
    case FLIGHT_ESC_CAL_LOW:
        return "low";
    default:
        return "";
    }
}
