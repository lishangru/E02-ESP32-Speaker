#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int32_t dc_q16;
    uint32_t settle_left;
    bool initialized;
    float lowpass_z1, lowpass_z2;
} fm_adc_dsp_t;

void fm_adc_dsp_reset(fm_adc_dsp_t *state, uint32_t settle_samples);
/* DC removal (~7.5 Hz), 4kHz Butterworth low-pass at 48kHz, gain and saturation.
 * Returns false during startup settling; single-precision filter, no allocation. */
bool fm_adc_dsp_sample(fm_adc_dsp_t *state, uint16_t raw, unsigned gain, int16_t *pcm);
