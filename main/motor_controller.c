#include "motor_controller.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "board_config.h"
#include "driver/ledc.h"
#include "esp_check.h"

static const gpio_num_t motor_pins[MOTOR_COUNT] = {
    MOTOR_FRONT_LEFT_GPIO,
    MOTOR_FRONT_RIGHT_GPIO,
    MOTOR_REAR_RIGHT_GPIO,
    MOTOR_REAR_LEFT_GPIO,
};

static const ledc_channel_t motor_channels[MOTOR_COUNT] = {
    LEDC_CHANNEL_0,
    LEDC_CHANNEL_1,
    LEDC_CHANNEL_2,
    LEDC_CHANNEL_3,
};

// The longest pulse must leave a gap before the next period starts
// (2000 us of a 2500 us period at 400 Hz).
#define ESC_MINIMUM_LOW_TIME_US 100
_Static_assert(ESC_MAXIMUM_PULSE_US + ESC_MINIMUM_LOW_TIME_US <=
                   1000000 / ESC_PWM_FREQUENCY_HZ,
               "ESC_MAXIMUM_PULSE_US does not fit in the PWM period");
// The LEDC timer runs from the 80 MHz APB clock; it needs frequency x 2^bits
// at or below that (400 Hz x 65536 = 26.2 MHz).
_Static_assert((1ULL << ESC_PWM_RESOLUTION) * ESC_PWM_FREQUENCY_HZ <= 80000000ULL,
               "PWM frequency too high for ESC_PWM_RESOLUTION");

// Pulse width -> LEDC duty count, rounded to the nearest count. One count is
// about 0.76 us at 50 Hz and 0.04 us at 400 Hz (16-bit).
static uint32_t pulse_to_duty(uint16_t pulse_us)
{
    const uint64_t period_counts = 1ULL << ESC_PWM_RESOLUTION;
    const uint64_t scaled =
        (uint64_t)pulse_us * period_counts * ESC_PWM_FREQUENCY_HZ;
    return (uint32_t)((scaled + 500000ULL) / 1000000ULL);
}

static float clamp_output(float value)
{
    if (!isfinite(value) || value < 0.0f) {
        return 0.0f;
    }
    return value > 1.0f ? 1.0f : value;
}

static esp_err_t write_channel(size_t index, float normalized)
{
    const float safe_value = clamp_output(normalized);
    const float pulse_range = ESC_MAXIMUM_PULSE_US - ESC_MINIMUM_PULSE_US;
    const uint16_t pulse_us =
        (uint16_t)(ESC_MINIMUM_PULSE_US + safe_value * pulse_range);

    esp_err_t result = ledc_set_duty(LEDC_LOW_SPEED_MODE, motor_channels[index],
                                     pulse_to_duty(pulse_us));
    if (result != ESP_OK) {
        return result;
    }
    return ledc_update_duty(LEDC_LOW_SPEED_MODE, motor_channels[index]);
}

esp_err_t motor_controller_init(motor_controller_t *controller)
{
    if (controller == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = ESC_PWM_RESOLUTION,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = ESC_PWM_FREQUENCY_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), "motors", "PWM timer");

    for (size_t index = 0; index < MOTOR_COUNT; ++index) {
        const ledc_channel_config_t channel = {
            .gpio_num = motor_pins[index],
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .channel = motor_channels[index],
            .intr_type = LEDC_INTR_DISABLE,
            .timer_sel = LEDC_TIMER_0,
            .duty = pulse_to_duty(ESC_MINIMUM_PULSE_US),
            .hpoint = 0,
        };
        ESP_RETURN_ON_ERROR(ledc_channel_config(&channel), "motors",
                            "PWM channel");
    }

    memset(controller, 0, sizeof(*controller));
    return motor_controller_disarm(controller);
}

bool motor_controller_arm(motor_controller_t *controller, float requested_throttle)
{
    if (controller == NULL || !isfinite(requested_throttle) ||
        requested_throttle > 0.001f) {
        return false;
    }
    controller->armed = true;
    return true;
}

esp_err_t motor_controller_disarm(motor_controller_t *controller)
{
    if (controller == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    controller->armed = false;
    memset(controller->outputs, 0, sizeof(controller->outputs));
    for (size_t index = 0; index < MOTOR_COUNT; ++index) {
        ESP_RETURN_ON_ERROR(write_channel(index, 0.0f), "motors", "disarm");
    }
    return ESP_OK;
}

esp_err_t motor_controller_write_calibration(motor_controller_t *controller,
                                             bool high)
{
    if (controller == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    controller->armed = false;
    const float level = high ? 1.0f : 0.0f;
    for (size_t index = 0; index < MOTOR_COUNT; ++index) {
        controller->outputs[index] = level;
        ESP_RETURN_ON_ERROR(write_channel(index, level), "motors",
                            "calibration output");
    }
    return ESP_OK;
}

esp_err_t motor_controller_write(motor_controller_t *controller,
                                 const float outputs[MOTOR_COUNT])
{
    if (controller == NULL || outputs == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!controller->armed) {
        return motor_controller_disarm(controller);
    }

    for (size_t index = 0; index < MOTOR_COUNT; ++index) {
        controller->outputs[index] = clamp_output(outputs[index]);
        ESP_RETURN_ON_ERROR(write_channel(index, controller->outputs[index]),
                            "motors", "motor output");
    }
    return ESP_OK;
}
