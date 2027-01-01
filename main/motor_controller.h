#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#define MOTOR_COUNT 4

typedef enum {
    MOTOR_FRONT_LEFT = 0,
    MOTOR_FRONT_RIGHT,
    MOTOR_REAR_RIGHT,
    MOTOR_REAR_LEFT,
} motor_index_t;

typedef struct {
    bool armed;
    float outputs[MOTOR_COUNT];
} motor_controller_t;

esp_err_t motor_controller_init(motor_controller_t *controller);
bool motor_controller_arm(motor_controller_t *controller, float requested_throttle);
esp_err_t motor_controller_disarm(motor_controller_t *controller);
esp_err_t motor_controller_write(motor_controller_t *controller,
                                 const float outputs[MOTOR_COUNT]);

// ESC calibration only: every channel at the maximum (high) or minimum pulse,
// bypassing the arming check and leaving the controller disarmed. The caller
// (control_task in the ESC_CAL state) is responsible for the safety checks.
esp_err_t motor_controller_write_calibration(motor_controller_t *controller,
                                             bool high);

