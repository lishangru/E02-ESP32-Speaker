#include "fm_adc_dsp.h"
#include <limits.h>

void fm_adc_dsp_reset(fm_adc_dsp_t *state, uint32_t settle_samples)
{
    *state = (fm_adc_dsp_t){.settle_left = settle_samples};
}

bool fm_adc_dsp_sample(fm_adc_dsp_t *state, uint16_t raw, unsigned gain, int16_t *pcm)
{
    int32_t input = (int32_t)(raw & 4095U) * 65536;
    if (!state->initialized) {
        state->dc_q16 = input;
        state->initialized = true;
    }
    state->dc_q16 += (input - state->dc_q16) / 1024;
    /* FM voice path only: attenuate wideband ADC hiss before applying gain.
     * 2nd-order Butterworth, Fs=48000Hz, Fc=4000Hz, transposed direct form II.
     * Bluetooth PCM does not pass through this filter. */
    float ac = (float)(input - state->dc_q16) / 65536.0f;
    float filtered = 0.0494899563f * ac + state->lowpass_z1;
    state->lowpass_z1 = 0.0989799127f * ac + 1.2796324250f * filtered + state->lowpass_z2;
    state->lowpass_z2 = 0.0494899563f * ac - 0.4775922501f * filtered;
    int64_t value = (int64_t)(filtered * gain);
    if (value > INT16_MAX) value = INT16_MAX;
    if (value < INT16_MIN) value = INT16_MIN;
    *pcm = (int16_t)value;
    if (state->settle_left) { --state->settle_left; return false; }
    return true;
}
