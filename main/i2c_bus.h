#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"

// Creates the IMU I2C master bus (pins and speed from board_config.h).
esp_err_t i2c_bus_init(void);

// Returns the bus created by i2c_bus_init(), or NULL before it succeeds.
i2c_master_bus_handle_t i2c_bus_get(void);
