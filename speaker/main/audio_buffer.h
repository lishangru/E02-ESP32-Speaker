#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "speaker_config.h"

typedef struct {
    uint32_t generation;
    size_t size;
    uint8_t data[SPEAKER_PCM_BLOCK_BYTES];
} pcm_block_t;

esp_err_t audio_buffer_init(void);
/* Copies PCM with one bounded wait budget per callback. Only the selected source submits; queue/pool
 * operations also tolerate an old-source callback racing a source change. */
size_t audio_buffer_submit(const uint8_t *data, size_t size, uint32_t generation, TickType_t budget);
pcm_block_t *audio_buffer_receive(TickType_t wait);
void audio_buffer_release(pcm_block_t *block);
size_t audio_buffer_ready_blocks(void);
