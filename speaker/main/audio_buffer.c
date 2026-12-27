#include "audio_buffer.h"
#include <string.h>
#include <stdlib.h>
#include "freertos/queue.h"

static pcm_block_t *s_blocks;
static QueueHandle_t s_free, s_ready;

esp_err_t audio_buffer_init(void)
{
    s_blocks = calloc(SPEAKER_PCM_BLOCK_COUNT, sizeof(*s_blocks));
    if (!s_blocks) return ESP_ERR_NO_MEM;
    s_free = xQueueCreate(SPEAKER_PCM_BLOCK_COUNT, sizeof(pcm_block_t *));
    s_ready = xQueueCreate(SPEAKER_PCM_BLOCK_COUNT, sizeof(pcm_block_t *));
    if (!s_free || !s_ready) {
        if (s_free) vQueueDelete(s_free);
        if (s_ready) vQueueDelete(s_ready);
        s_free = s_ready = NULL;
        free(s_blocks);
        s_blocks = NULL;
        return ESP_ERR_NO_MEM;
    }
    for (unsigned i = 0; i < SPEAKER_PCM_BLOCK_COUNT; ++i) {
        pcm_block_t *b = &s_blocks[i];
        configASSERT(xQueueSend(s_free, &b, 0) == pdTRUE);
    }
    return ESP_OK;
}

size_t audio_buffer_submit(const uint8_t *data, size_t size, uint32_t generation, TickType_t budget)
{
    size_t copied = 0;
    const TickType_t start = xTaskGetTickCount();
    while (copied < size) {
        pcm_block_t *b;
        // Absorb short SBC bursts without multiplying the wait by block count.
        TickType_t elapsed = xTaskGetTickCount() - start;
        if (xQueueReceive(s_free, &b, elapsed < budget ? budget - elapsed : 0) != pdTRUE) break;
        b->size = size - copied;
        if (b->size > sizeof(b->data)) b->size = sizeof(b->data);
        b->generation = generation;
        memcpy(b->data, data + copied, b->size);
        if (xQueueSend(s_ready, &b, 0) != pdTRUE) {
            audio_buffer_release(b);
            break;
        }
        copied += b->size;
    }
    return copied;
}

pcm_block_t *audio_buffer_receive(TickType_t wait)
{
    pcm_block_t *b = NULL;
    xQueueReceive(s_ready, &b, wait);
    return b;
}

void audio_buffer_release(pcm_block_t *block)
{
    configASSERT(xQueueSend(s_free, &block, 0) == pdTRUE);
}

size_t audio_buffer_ready_blocks(void)
{
    return uxQueueMessagesWaiting(s_ready);
}
