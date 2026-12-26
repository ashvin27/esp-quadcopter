#include "i2c_bus.h"

#include "board_config.h"
#include "esp_check.h"

static i2c_master_bus_handle_t bus;

esp_err_t i2c_bus_init(void)
{
    if (bus != NULL) {
        return ESP_OK;
    }
    const i2c_master_bus_config_t config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = IMU_I2C_SDA_GPIO,
        .scl_io_num = IMU_I2C_SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&config, &bus), "i2c_bus",
                        "create master bus");
    return ESP_OK;
}

i2c_master_bus_handle_t i2c_bus_get(void)
{
    return bus;
}
