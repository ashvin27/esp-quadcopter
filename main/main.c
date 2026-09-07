#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_config.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/uart.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "motor_controller.h"

static const char *TAG = "flight";
static motor_controller_t motors;
static float bench_throttle;
static int64_t last_command_ms;

static void print_help(void)
{
    printf("Commands: HELP, STATUS, ARM, DISARM, THROTTLE <0-%.0f>\n",
           BENCH_THROTTLE_LIMIT * 100.0f);
    printf("Throttle is percent and is capped for propeller-free bench tests.\n");
}

static void print_status(void)
{
    printf("state=%s throttle=%.1f%% timeout=%dms\n",
           motors.armed ? "ARMED" : "DISARMED", bench_throttle * 100.0f,
           COMMAND_TIMEOUT_MS);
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

    if (strcmp(command, "HELP") == 0) {
        print_help();
    } else if (strcmp(command, "STATUS") == 0) {
        print_status();
    } else if (strcmp(command, "DISARM") == 0) {
        bench_throttle = 0.0f;
        ESP_ERROR_CHECK(motor_controller_disarm(&motors));
        printf("DISARMED\n");
    } else if (strcmp(command, "ARM") == 0) {
        if (!motor_controller_arm(&motors, bench_throttle)) {
            printf("Arm rejected: set THROTTLE 0 first\n");
            return;
        }
        printf("ARMED: send a command at least once every five seconds\n");
    } else if (strncmp(command, "THROTTLE ", 9) == 0) {
        char *parse_end = NULL;
        const float percent = strtof(command + 9, &parse_end);
        while (parse_end != NULL && isspace((unsigned char)*parse_end)) {
            ++parse_end;
        }
        const float requested = percent / 100.0f;
        if (parse_end == command + 9 || (parse_end != NULL && *parse_end != '\0') ||
            !isfinite(requested) || requested < 0.0f ||
            requested > BENCH_THROTTLE_LIMIT) {
            printf("Rejected: enter 0-%.0f percent\n",
                   BENCH_THROTTLE_LIMIT * 100.0f);
            return;
        }
        bench_throttle = requested;
        printf("throttle=%.1f%%\n", bench_throttle * 100.0f);
    } else if (*command != '\0') {
        printf("Unknown command\n");
        print_help();
        return;
    } else {
        return;
    }

    last_command_ms = esp_timer_get_time() / 1000;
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

static void control_task(void *context)
{
    (void)context;
    TickType_t next_wake = xTaskGetTickCount();
    const TickType_t period = pdMS_TO_TICKS(1000 / CONTROL_LOOP_FREQUENCY_HZ);

    while (true) {
        const int64_t now_ms = esp_timer_get_time() / 1000;
        if (motors.armed && now_ms - last_command_ms > COMMAND_TIMEOUT_MS) {
            bench_throttle = 0.0f;
            ESP_ERROR_CHECK(motor_controller_disarm(&motors));
            ESP_LOGW(TAG, "Failsafe: command timeout, motors disarmed");
        }

        // Placeholder until IMU sampling, receiver input, and PID control exist.
        const float outputs[MOTOR_COUNT] = {
            bench_throttle, bench_throttle, bench_throttle, bench_throttle};
        ESP_ERROR_CHECK(motor_controller_write(&motors, outputs));
        gpio_set_level(STATUS_LED_GPIO, motors.armed);
        xTaskDelayUntil(&next_wake, period);
    }
}

static void init_i2c(void)
{
    const i2c_master_bus_config_t config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = IMU_I2C_SDA_GPIO,
        .scl_io_num = IMU_I2C_SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus = NULL;
    ESP_ERROR_CHECK(i2c_new_master_bus(&config, &bus));
    (void)bus;  // Retained by the driver; an IMU module will own this later.
}

static void run_startup_motor_test(void)
{
#if ENABLE_STARTUP_MOTOR_TEST
    ESP_LOGW(TAG, "STARTUP TEST ENABLED: GPIO19 motor will run; propeller must be removed");
    ESP_LOGI(TAG, "Sending minimum throttle for %d ms so the ESC can arm",
             STARTUP_TEST_ARM_DELAY_MS);
    vTaskDelay(pdMS_TO_TICKS(STARTUP_TEST_ARM_DELAY_MS));

    ESP_ERROR_CHECK(motor_controller_arm(&motors, 0.0f) ? ESP_OK : ESP_FAIL);
    const float outputs[MOTOR_COUNT] = {
        STARTUP_TEST_THROTTLE, 0.0f, 0.0f, 0.0f};
    ESP_LOGW(TAG, "Testing GPIO19 motor at %.0f%% for %d ms",
             STARTUP_TEST_THROTTLE * 100.0f, STARTUP_TEST_RUN_MS);
    ESP_ERROR_CHECK(motor_controller_write(&motors, outputs));
    gpio_set_level(STATUS_LED_GPIO, 1);
    vTaskDelay(pdMS_TO_TICKS(STARTUP_TEST_RUN_MS));

    ESP_ERROR_CHECK(motor_controller_disarm(&motors));
    gpio_set_level(STATUS_LED_GPIO, 0);
    ESP_LOGW(TAG, "Startup motor test complete; outputs disarmed");
#endif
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
    init_i2c();
    ESP_ERROR_CHECK(motor_controller_init(&motors));
    last_command_ms = esp_timer_get_time() / 1000;

    ESP_LOGW(TAG, "SAFE START: outputs disarmed; remove all propellers");
    run_startup_motor_test();
    last_command_ms = esp_timer_get_time() / 1000;
    print_help();

    xTaskCreate(console_task, "console", 3072, NULL, 5, NULL);
    xTaskCreatePinnedToCore(control_task, "control", 3072, NULL, 10, NULL, 1);
}
