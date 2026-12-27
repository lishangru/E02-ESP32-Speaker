#pragma once
#include <stddef.h>
#include <stdint.h>

/* Convert interleaved 32-bit I2S slots containing left-aligned PCM1808
 * samples to interleaved PCM16. A frame contains one left and one right slot. */
size_t pcm1808_slots_to_pcm16(const uint32_t *slots, size_t frames,
                              int16_t *pcm, size_t capacity_frames);
