#pragma once
#include <stdbool.h>
#include "driver/i2c_master.h"
#include "esp_err.h"

esp_err_t board_i2c_init(void);
i2c_master_bus_handle_t board_i2c_bus(void);
bool board_i2c_lock(unsigned timeout_ms);
void board_i2c_unlock(void);
/* 仅在FM一次调谐/搜台已完成后让出总线，保持晶振静默阶段不变。 */
void board_i2c_yield(unsigned milliseconds);
