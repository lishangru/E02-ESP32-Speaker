#pragma once
#include "esp_err.h"
#include "device_protocol.h"
esp_err_t screen_link_init(void);
void screen_link_pause_for_touch_test(void);
/* Shared controller operations for the screen-less emergency transport. */
uint8_t screen_link_execute(const dc_message_t *message);
void screen_link_collect_state(dc_state_t *state);
