#pragma once
#include <stddef.h>
#include <stdint.h>

/* Called only by AudioOutputTask. Mixes L/R and duplicates mono to both slots.
 * Output capacity must be >= bytes / (channels * 2) * 4. */
size_t audio_dsp_process(const uint8_t *input, size_t bytes, unsigned channels,
                         uint8_t volume, int16_t *output, uint32_t *input_peak,
                         uint32_t *output_peak);
void audio_dsp_tone(int16_t *output, size_t frames);
