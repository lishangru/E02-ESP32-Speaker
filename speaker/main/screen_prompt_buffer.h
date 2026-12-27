#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define SCREEN_PROMPT_MAX_BYTES 3200U
#define SCREEN_PROMPT_TIMEOUT_US 30000000LL
typedef struct {
    uint8_t *data;
    size_t expected, received;
    int64_t touched_us;
    bool receiving, ready;
} screen_prompt_buffer_t;
bool screen_prompt_begin(screen_prompt_buffer_t *p, size_t length, int64_t now);
bool screen_prompt_write(screen_prompt_buffer_t *p, size_t offset, const uint8_t *data, size_t length, int64_t now);
bool screen_prompt_commit(screen_prompt_buffer_t *p, uint32_t crc, int64_t now);
void screen_prompt_expire(screen_prompt_buffer_t *p, int64_t now);
