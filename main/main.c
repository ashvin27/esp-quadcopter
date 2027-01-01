#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_config.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "flight_state.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "i2c_bus.h"
#include "motor_controller.h"
#include "wifi_link.h"

static const char *TAG = "flight";

static void read_snapshot(flight_snapshot_t *snapshot)
{
    flight_state_update(esp_timer_get_time(), snapshot);
}

static void print_help(void)
{
    printf("Commands: HELP, STATUS, ARM, DISARM, THROTTLE <0-%.0f>\n",
           BENCH_THROTTLE_LIMIT * 100.0f);
    printf("Throttle is percent and is capped for propeller-free bench tests.\n");
}

static void print_status(void)
{
    flight_snapshot_t snapshot;
    read_snapshot(&snapshot);
    printf("state=%s owner=%s failsafe=%s throttle=%.1f%% timeout=%dms%s%s\n",
           flight_state_name(snapshot.state),
           flight_state_source_name(snapshot.owner),
           flight_state_failsafe_name(snapshot.failsafe_reason),
           snapshot.command.throttle * 100.0f, COMMAND_TIMEOUT_MS,
           snapshot.esc_cal_phase != FLIGHT_ESC_CAL_NONE ? " esc_cal=" : "",
           flight_state_esc_cal_name(snapshot.esc_cal_phase));
}

static void handle_arm(void)
{
    if (flight_state_request_arm(FLIGHT_SOURCE_SERIAL) == ESP_OK) {
        printf("ARMED: send a command at least once every five seconds\n");
        return;
    }
    flight_snapshot_t snapshot;
    read_snapshot(&snapshot);
    if (snapshot.state == FLIGHT_STATE_ARMED) {
        printf("Already ARMED\n");
    } else if (snapshot.state == FLIGHT_STATE_ESC_CAL) {
        printf("Arm rejected: ESC calibration running (DISARM to abort)\n");
    } else {
        printf("Arm rejected: set THROTTLE 0 first\n");
    }
}

static void handle_throttle(const char *argument)
{
    char *parse_end = NULL;
    const float percent = strtof(argument, &parse_end);
    while (parse_end != NULL && isspace((unsigned char)*parse_end)) {
        ++parse_end;
    }
    const float requested = percent / 100.0f;
    if (parse_end == argument || (parse_end != NULL && *parse_end != '\0') ||
        !isfinite(requested) || requested < 0.0f ||
        requested > BENCH_THROTTLE_LIMIT) {
        printf("Rejected: enter 0-%.0f percent\n", BENCH_THROTTLE_LIMIT * 100.0f);
        return;
    }

    flight_command_t command = flight_state_idle_command();
    command.throttle = requested;
    const esp_err_t result =
        flight_state_submit_command(FLIGHT_SOURCE_SERIAL, &command);
    if (result == ESP_ERR_INVALID_STATE) {
        printf("Rejected: another link has control\n");
    } else if (result != ESP_OK) {
        printf("Rejected: enter 0-%.0f percent\n", BENCH_THROTTLE_LIMIT * 100.0f);
    } else {
        printf("throttle=%.1f%%\n", requested * 100.0f);
    }
}

static void handle_command(char *command)
{
    while (isspace((unsigned char)*command)) {
        ++command;
    }
    for (char *cursor = command; *cursor != '\0'; ++cursor) {
        *cursor = (char)toupper((unsigned char)*cursor);
    }
    char *end = command + strlen(command);
    while (end > command && isspace((unsigned char)end[-1])) {
        *--end = '\0';
    }

    if (*command == '\0') {
        return;
    }
    const bool recognised = strcmp(command, "HELP") == 0 ||
                            strcmp(command, "STATUS") == 0 ||
                            strcmp(command, "DISARM") == 0 ||
                            strcmp(command, "ARM") == 0 ||
                            strncmp(command, "THROTTLE ", 9) == 0;
    if (!recognised) {
        printf("Unknown command\n");
        print_help();
        return;
    }

    // Any recognised command keeps the serial link alive.
    flight_state_note_link(FLIGHT_SOURCE_SERIAL);

    if (strcmp(command, "HELP") == 0) {
        print_help();
    } else if (strcmp(command, "STATUS") == 0) {
        print_status();
    } else if (strcmp(command, "DISARM") == 0) {
        flight_state_request_disarm(FLIGHT_SOURCE_SERIAL);
        printf("DISARMED\n");
    } else if (strcmp(command, "ARM") == 0) {
        handle_arm();
    } else {
        handle_throttle(command + 9);
    }
}

static void console_task(void *context)
{
    (void)context;
    char command[64] = {0};
    size_t length = 0;

    while (true) {
        uint8_t character;
        const int received = uart_read_bytes(UART_NUM_0, &character, 1,
                                             pdMS_TO_TICKS(20));
        if (received == 1 && (character == '\n' || character == '\r')) {
            if (length > 0) {
                command[length] = '\0';
                handle_command(command);
                length = 0;
            }
        } else if (received == 1 && length < sizeof(command) - 1) {
            command[length++] = (char)character;
        }
    }
}

// Forces the outputs to minimum pulse. Never aborts: logs on failure.
static void disarm_outputs(motor_controller_t *motors)
{
    const esp_err_t result = motor_controller_disarm(motors);
    if (result != ESP_OK) {
        ESP_LOGE(TAG, "Disarm write failed: %s", esp_err_to_name(result));
    }
}

static void enter_output_failsafe(motor_controller_t *motors, const char *what,
                                  esp_err_t result)
{
    ESP_LOGE(TAG, "Failsafe: %s (%s), motors disarmed", what,
             esp_err_to_name(result));
    flight_state_trigger_failsafe(FLIGHT_FAILSAFE_OUTPUT_ERROR);
    disarm_outputs(motors);
}

// Logs every ESC calibration step so the serial log records the procedure.
static void log_esc_cal_change(flight_arming_state_t previous_state,
                               flight_esc_cal_phase_t previous_phase,
                               const flight_snapshot_t *snapshot)
{
    if (snapshot->esc_cal_phase == previous_phase) {
        return;
    }
    if (snapshot->esc_cal_phase == FLIGHT_ESC_CAL_HIGH) {
        ESP_LOGW(TAG, "ESC CAL: outputs at MAX (%d us). Plug in the battery, "
                      "wait for the beeps, then confirm on the phone (%d s limit)",
                 ESC_MAXIMUM_PULSE_US, ESC_CAL_HIGH_TIMEOUT_MS / 1000);
    } else if (snapshot->esc_cal_phase == FLIGHT_ESC_CAL_LOW) {
        ESP_LOGW(TAG, "ESC CAL: outputs at MIN (%d us). Wait for the "
                      "confirmation beeps", ESC_MINIMUM_PULSE_US);
    } else if (previous_state == FLIGHT_STATE_ESC_CAL &&
               snapshot->state == FLIGHT_STATE_FAILSAFE) {
        ESP_LOGW(TAG, "ESC CAL aborted (%s): outputs at MIN",
                 flight_state_failsafe_name(snapshot->failsafe_reason));
    } else if (previous_phase == FLIGHT_ESC_CAL_LOW) {
        ESP_LOGW(TAG, "ESC CAL: done, outputs at MIN. Unplug the battery and reboot");
    } else {
        ESP_LOGW(TAG, "ESC CAL: stopped before the MIN step, outputs at MIN");
    }
}

// The only task that calls motor_controller_*.
static void control_task(void *context)
{
    (void)context;
    static motor_controller_t motors;
    const esp_err_t init_result = motor_controller_init(&motors);
    if (init_result != ESP_OK) {
        // Boot-time failure while disarmed: reboot rather than run blind.
        ESP_LOGE(TAG, "Motor init failed: %s", esp_err_to_name(init_result));
        abort();
    }

    TickType_t next_wake = xTaskGetTickCount();
    const TickType_t period = pdMS_TO_TICKS(1000 / CONTROL_LOOP_FREQUENCY_HZ);
    flight_arming_state_t previous_state = FLIGHT_STATE_DISARMED;
    flight_esc_cal_phase_t previous_cal_phase = FLIGHT_ESC_CAL_NONE;

    while (true) {
        flight_snapshot_t snapshot;
        flight_state_update(esp_timer_get_time(), &snapshot);

        // Output errors are logged where they happen (enter_output_failsafe).
        if (previous_state == FLIGHT_STATE_ARMED &&
            snapshot.state == FLIGHT_STATE_FAILSAFE &&
            snapshot.failsafe_reason != FLIGHT_FAILSAFE_OUTPUT_ERROR) {
            ESP_LOGW(TAG, "Failsafe: %s, motors disarmed",
                     flight_state_failsafe_name(snapshot.failsafe_reason));
        }
        log_esc_cal_change(previous_state, previous_cal_phase, &snapshot);
        previous_state = snapshot.state;
        previous_cal_phase = snapshot.esc_cal_phase;

        if (snapshot.state == FLIGHT_STATE_ESC_CAL) {
            // Calibration: all channels at max (HIGH) or min (LOW). Pilot
            // throttle and motor tests are ignored. Leaving ESC_CAL in any way
            // lands in the normal path below, which writes minimum pulses.
            const esp_err_t result = motor_controller_write_calibration(
                &motors, snapshot.esc_cal_phase == FLIGHT_ESC_CAL_HIGH);
            if (result != ESP_OK) {
                enter_output_failsafe(&motors, "calibration write error", result);
                previous_state = FLIGHT_STATE_FAILSAFE;
                previous_cal_phase = FLIGHT_ESC_CAL_NONE;
            }
            flight_state_publish_outputs(motors.outputs);
            // Fast blink (4 Hz) so calibration never looks like armed.
            const TickType_t blink = pdMS_TO_TICKS(125);
            gpio_set_level(STATUS_LED_GPIO, (xTaskGetTickCount() / blink) & 1U);
            xTaskDelayUntil(&next_wake, period);
            continue;
        }

        if (snapshot.state == FLIGHT_STATE_ARMED) {
            if (!motors.armed &&
                !motor_controller_arm(&motors, snapshot.command.throttle)) {
                enter_output_failsafe(&motors, "arm rejected by motor controller",
                                      ESP_ERR_INVALID_STATE);
                previous_state = FLIGHT_STATE_FAILSAFE;
            }
        } else if (motors.armed) {
            disarm_outputs(&motors);
        }

        // Placeholder until IMU sampling and PID control exist: the throttle
        // goes to all four motors, or a single-motor test at throttle 0.
        float outputs[MOTOR_COUNT] = {0};
        if (motors.armed) {
            const flight_command_t *command = &snapshot.command;
            if (command->test_motor >= 0 && command->test_motor < MOTOR_COUNT) {
                const float value = command->test_value;
                outputs[command->test_motor] =
                    (isfinite(value) && value > 0.0f)
                        ? fminf(value, MOTOR_TEST_LIMIT)
                        : 0.0f;
            } else {
                for (size_t index = 0; index < MOTOR_COUNT; ++index) {
                    outputs[index] = command->throttle;
                }
            }
        }
        const esp_err_t result = motor_controller_write(&motors, outputs);
        if (result != ESP_OK) {
            enter_output_failsafe(&motors, "motor write error", result);
            previous_state = FLIGHT_STATE_FAILSAFE;
        }
        flight_state_publish_outputs(motors.outputs);

        gpio_set_level(STATUS_LED_GPIO, motors.armed);
        xTaskDelayUntil(&next_wake, period);
    }
}

void app_main(void)
{
    const gpio_config_t led_config = {
        .pin_bit_mask = 1ULL << STATUS_LED_GPIO,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&led_config));
    gpio_set_level(STATUS_LED_GPIO, 0);

    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, 256, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(i2c_bus_init());
    ESP_ERROR_CHECK(flight_state_init());

    ESP_LOGW(TAG, "SAFE START: outputs disarmed; remove all propellers");
    print_help();

    xTaskCreatePinnedToCore(control_task, "control", 3072, NULL, 10, NULL, 1);
    xTaskCreate(console_task, "console", 3072, NULL, 5, NULL);

    // Started after control_task so the ESCs see minimum pulses first.
    // Without Wi-Fi the serial console still works as the backup link.
    const esp_err_t wifi_result = wifi_link_start();
    if (wifi_result != ESP_OK) {
        ESP_LOGE(TAG, "Phone link unavailable: %s", esp_err_to_name(wifi_result));
    }
}
