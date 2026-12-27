#pragma once
#include "esp_err.h"
#include <stdint.h>
esp_err_t device_comm_init();
// 非阻塞，满队列返回false；UI不得自行改变真实状态。
bool device_comm_command(uint8_t operation, uint32_t argument = 0);
/* True only after this peer acknowledged the screen-supplied PCM. */
bool device_comm_alarm_ready();
