#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct {
    bool ready, enabled;
    uint8_t gain;
    uint16_t raw_min, raw_max, dc_raw;
    uint32_t sample_rate, peak, rail_samples, invalid, overruns, read_errors;
    uint32_t first_word, changed_bits;
    uint32_t read_timeouts, longest_zero_run;
    uint64_t near_zero_frames;
    uint64_t samples, pcm_frames;
} fm_audio_status_t;

esp_err_t fm_audio_init(void);
/* Only the FM control task calls this synchronous control API. All ADC driver
 * start/read/stop calls run on the ADC task, with bounded command completion. */
esp_err_t fm_audio_set_enabled(bool enabled);
void fm_audio_get_status(fm_audio_status_t *status);
void fm_audio_change_gain(bool increase);
