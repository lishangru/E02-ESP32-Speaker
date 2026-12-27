#include "audio_dsp.h"
#include "speaker_config.h"
#include <string.h>

static int32_t s_gain_q15;
static uint32_t s_phase;
static uint32_t s_tone_frame;
static const uint16_t s_tone_frequencies[] = {500, 1000, 2000, 4000, 8000};
static const int16_t s_sine[64] = {
    0, 50, 100, 149, 196, 241, 284, 325, 362, 396, 426, 452, 473, 490, 502, 510, 512, 510, 502, 490, 473, 452, 426, 396, 362, 325, 284, 241, 196, 149, 100, 50, 0, -50, -100, -149, -196, -241, -284, -325, -362, -396, -426, -452, -473, -490, -502, -510, -512, -510, -502, -490, -473, -452, -426, -396, -362, -325, -284, -241, -196, -149, -100, -50
};

static uint32_t magnitude(int32_t value)
{
    return value < 0 ? (uint32_t)-value : (uint32_t)value;
}

size_t audio_dsp_process(const uint8_t *input, size_t bytes, unsigned channels,
                         uint8_t volume, int16_t *output, uint32_t *input_peak,
                         uint32_t *output_peak)
{
    *input_peak = *output_peak = 0;
    if (channels != 1 && channels != 2) return 0;
    /* Linear remote volume, unity maximum and a short gain ramp. */
    if (volume > 127) volume = 127;
    int32_t target = (uint32_t)volume * SPEAKER_MAX_GAIN_Q15 / 127;
    size_t frames = bytes / (channels * sizeof(int16_t));
    for (size_t frame = 0; frame < frames; ++frame) {
        int32_t delta = target - s_gain_q15;
        if (delta > 8) delta = 8;
        if (delta < -8) delta = -8;
        s_gain_q15 += delta;
        int16_t left, right;
        memcpy(&left, input + frame * channels * 2, sizeof(left));
        right = left;
        if (channels == 2) memcpy(&right, input + (frame * channels + 1) * 2, sizeof(right));
        /* Widen before adding. Copy the mixed mono signal to BOTH I2S slots,
         * so SD_MODE left/right/average selections preserve the same content. */
        int32_t mono = ((int32_t)left + (int32_t)right) / 2;
        int32_t scaled = mono * s_gain_q15 / 32768;
        if (scaled > INT16_MAX) scaled = INT16_MAX;
        if (scaled < INT16_MIN) scaled = INT16_MIN;
        output[frame * 2] = output[frame * 2 + 1] = (int16_t)scaled;
        uint32_t in_l = magnitude(left), in_r = magnitude(right), out = magnitude(scaled);
        if (in_l > *input_peak) *input_peak = in_l;
        if (in_r > *input_peak) *input_peak = in_r;
        if (out > *output_peak) *output_peak = out;
    }
    return frames * 2 * sizeof(int16_t);
}

void audio_dsp_tone(int16_t *output, size_t frames)
{
    /* Five 400 ms steps to check speaker response, peak -36 dBFS. */
    const uint32_t step_frames = 44100 * 2 / 5;
    for (size_t i = 0; i < frames; ++i) {
        unsigned band = (s_tone_frame / step_frames) %
                        (sizeof(s_tone_frequencies) / sizeof(s_tone_frequencies[0]));
        uint32_t step = (uint64_t)s_tone_frequencies[band] * (UINT64_C(1) << 32) / 44100;
        int16_t sample = s_sine[s_phase >> 26];
        output[i * 2] = output[i * 2 + 1] = sample;
        s_phase += step;
        s_tone_frame = (s_tone_frame + 1) % (44100 * 2);
    }
}
