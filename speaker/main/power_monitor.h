#pragma once
#include "device_protocol.h"
#include "esp_err.h"
esp_err_t power_monitor_init(void);
void power_monitor_sample(dc_state_t *state);

int64_t power_battery_timestamp(void);
