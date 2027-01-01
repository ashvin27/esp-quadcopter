#pragma once

#include "driver/gpio.h"

// These are GPIO numbers, not physical module or carrier-board pin numbers.
#define MOTOR_FRONT_LEFT_GPIO  GPIO_NUM_18  // was 19 until 2027-01-01; either pin works
#define MOTOR_FRONT_RIGHT_GPIO GPIO_NUM_26
#define MOTOR_REAR_RIGHT_GPIO  GPIO_NUM_27
#define MOTOR_REAR_LEFT_GPIO   GPIO_NUM_14

#define IMU_I2C_SDA_GPIO GPIO_NUM_21
#define IMU_I2C_SCL_GPIO GPIO_NUM_22
#define STATUS_LED_GPIO  GPIO_NUM_2

#define IMU_I2C_FREQUENCY_HZ 400000
// ESC servo-PWM rate. 400 Hz passed on all four Readytosky ESC-30A on
// 2027-01-01 (TEST_CHECKLIST §2). If a replacement ESC won't arm, stutters or
// drops out, go back to 50 Hz, which every servo-PWM ESC accepts.
// motor_controller.c checks at build time that the pulse fits the period.
#define ESC_PWM_FREQUENCY_HZ  400
#define ESC_PWM_RESOLUTION     LEDC_TIMER_16_BIT
#define ESC_MINIMUM_PULSE_US   1000
#define ESC_MAXIMUM_PULSE_US   2000

#define CONTROL_LOOP_FREQUENCY_HZ 250
#define COMMAND_TIMEOUT_MS         5000

// Console control is only for a secured, propeller-free bench test.
#define BENCH_THROTTLE_LIMIT 0.80f

// Arming is refused unless the commanded throttle is at or below this.
#define ARM_THROTTLE_MAX 0.001f

// Phone link (Phase 1). The SoftAP serves the web app at 192.168.4.1.
// Change the password before using the quad anywhere other people can join.
#define WIFI_AP_SSID            "ESP-Quad"
#define WIFI_AP_PASSWORD        "quadcopter"
#define WIFI_AP_CHANNEL         6
#define WIFI_AP_MAX_CONNECTIONS 2

// Phone failsafe: no valid packet for this long while armed -> FAILSAFE.
#define LINK_TIMEOUT_MS 500

// Single-motor test from the phone, only while armed with throttle at 0.
#define MOTOR_TEST_LIMIT 0.15f

// ESC calibration (Phase 2): the longest the outputs may stay at the maximum
// pulse waiting for the user to plug in the battery and confirm. After this
// the firmware drops to the minimum pulse and enters FAILSAFE.
#define ESC_CAL_HIGH_TIMEOUT_MS 30000

#define TELEMETRY_PERIOD_MS 100
// Longest a single send may block the web server (default is 5 s), so a dead
// phone socket can't stall page loads.
#define WEB_SEND_TIMEOUT_S  1
#define WS_MAX_FRAME_BYTES  256
