#pragma once

#include "driver/gpio.h"

// These are GPIO numbers, not physical module or carrier-board pin numbers.
#define MOTOR_FRONT_LEFT_GPIO  GPIO_NUM_19
#define MOTOR_FRONT_RIGHT_GPIO GPIO_NUM_26
#define MOTOR_REAR_RIGHT_GPIO  GPIO_NUM_27
#define MOTOR_REAR_LEFT_GPIO   GPIO_NUM_14

#define IMU_I2C_SDA_GPIO GPIO_NUM_21
#define IMU_I2C_SCL_GPIO GPIO_NUM_22
#define STATUS_LED_GPIO  GPIO_NUM_2

#define IMU_I2C_FREQUENCY_HZ 400000
#define ESC_PWM_FREQUENCY_HZ  50
#define ESC_PWM_RESOLUTION     LEDC_TIMER_16_BIT
#define ESC_MINIMUM_PULSE_US   1000
#define ESC_MAXIMUM_PULSE_US   2000

#define CONTROL_LOOP_FREQUENCY_HZ 250
#define COMMAND_TIMEOUT_MS         5000

// Console control is only for a secured, propeller-free bench test.
#define BENCH_THROTTLE_LIMIT 0.80f

// Temporary one-motor diagnostic. Set to 0 after the ESC/motor is verified.
#define ENABLE_STARTUP_MOTOR_TEST 0
#define STARTUP_TEST_ARM_DELAY_MS 5000
#define STARTUP_TEST_RUN_MS       2000
#define STARTUP_TEST_THROTTLE     0.15f
