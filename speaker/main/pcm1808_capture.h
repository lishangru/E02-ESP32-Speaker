#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/* I2S0 slave receives externally supplied BCK/LRC from I2S1. The caller must
 * stop and release the continuous ADC before allocating this channel. */
esp_err_t pcm1808_capture_init(void);
esp_err_t pcm1808_capture_start(void);
esp_err_t pcm1808_capture_read(int16_t *pcm, size_t capacity_frames,
                                size_t *frames_read, uint32_t timeout_ms);
esp_err_t pcm1808_capture_stop(void);
esp_err_t pcm1808_capture_deinit(void);
void pcm1808_capture_debug(uint32_t *first_word, uint32_t *changed_bits);
uint32_t pcm1808_capture_overflows(void);
