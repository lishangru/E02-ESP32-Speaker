#pragma once

#include <stdbool.h>
#include <time.h>
#include "esp_err.h"

esp_err_t rtc_clock_init(void);
bool rtc_clock_is_present(void);
esp_err_t rtc_clock_get_time(struct tm *out, bool *valid);
esp_err_t rtc_clock_set_time(const struct tm *value);
void rtc_clock_log_time(void);
