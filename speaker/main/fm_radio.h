#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

/* Must run before the shared I2C driver owns SDA/SCL. SEN is wired to 3V3. */
esp_err_t fm_radio_prepare_reset(void);
esp_err_t fm_radio_init(void);
/* Nonblocking console requests, executed by a dedicated low-priority task.
 * F=FM speaker, G=FM mute, T=Bluetooth, >/< seek, A=scan/store, L=list,
 * U/V=tuner volume, {/}=ADC gain, H=toggle weak-signal softmute,
 * Z=diagnostic tuner powerdown/recovery test.
 * The control task also checks tuner health on its 1-second queue timeout. */
esp_err_t fm_radio_command(char command);
esp_err_t fm_radio_set_frequency(uint16_t frequency_100khz);
typedef struct {
    bool valid, busy; int level,noise;
    uint16_t frequency;
    uint8_t preset_count;
    bool scanning;
    uint32_t scan_id;
    uint8_t scan_bits[26];
    esp_err_t last_result;
} fm_radio_status_t;
/* 只取已读回的缓存，不在屏幕轮询任务里访问/改写FM寄存器。 */
void fm_radio_get_status(fm_radio_status_t *out);

