#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
esp_err_t lamp_init(void);
esp_err_t lamp_set_level(uint8_t level);
bool lamp_get_level(uint8_t *level);
