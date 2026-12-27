#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

typedef enum {
    AUDIO_SOURCE_BLUETOOTH = 0,
    AUDIO_SOURCE_EXTERNAL_PCM,
} audio_source_t;

typedef enum {
    SPEAKER_BOOT, SPEAKER_BT_READY, SPEAKER_BT_CONNECTED, SPEAKER_AUDIO_PLAYING,
    SPEAKER_AUDIO_PAUSED, SPEAKER_BT_DISCONNECTED, SPEAKER_ERROR,
} speaker_system_state_t;

typedef enum {
    AUDIO_DIAG_NORMAL = 0,
    AUDIO_DIAG_RECEIVE_ONLY,
    AUDIO_DIAG_BUFFER_ONLY,
    AUDIO_DIAG_CLOCK_ONLY,
    AUDIO_DIAG_BUFFERED_ZERO,
    AUDIO_DIAG_DATA_PIN_OFF,
    AUDIO_DIAG_TEST_TONE,
    AUDIO_DIAG_AMP_OFF,
} audio_diagnostic_mode_t;

typedef enum {
    SPEAKER_PROMPT_NONE = 0,
    SPEAKER_PROMPT_BT_MODE,
    SPEAKER_PROMPT_BT_CONNECTED,
    SPEAKER_PROMPT_BT_DISCONNECTED,
    SPEAKER_PROMPT_RADIO_MODE,
    SPEAKER_PROMPT_SCREEN_PCM,
} speaker_prompt_t;

typedef struct {
    audio_source_t source;
    speaker_system_state_t system_state;
    bool acl_connected, a2dp_connected, playing, format_valid, i2s_running, receive_only;
    audio_diagnostic_mode_t diagnostic_mode;
    uint32_t gpio_drive_cap;
    uint8_t volume;
    uint32_t input_peak, output_peak;
    int64_t tone_deadline_us;
    uint64_t tone_bytes, prompt_bytes;
    bool prompt_active;
    speaker_prompt_t prompt;
    uint64_t prompt_position_q32;
    bool bt_warning_logs;
    uint32_t generation, sample_rate, channels;
    uint64_t pcm_callbacks, pcm_frames, pcm_bytes, queued_bytes, dropped_bytes;
    uint64_t i2s_bytes, dma_bytes, stale_bytes, gap_silence_bytes, diagnostic_bytes;
    uint64_t buffer_test_bytes, clock_test_bytes;
    uint64_t zero_test_bytes;
    uint64_t amp_off_test_bytes;
    uint32_t pcm_callback_max_us;
    uint32_t overflow, underflow, i2s_errors, invalid_pcm;
    uint32_t i2s_tx_queue_overflows;
    uint32_t fm_clock_reconfigs, fm_mclk_starts, fm_mclk_stops;
    uint32_t audio_stack_free;
} speaker_status_t;

esp_err_t audio_output_init(void);
void audio_output_set_bt_ready(void);
/* FM integration: select -> set format -> set playing -> submit.
 * Control calls are serialized by the FM control task. Only the
 * selected source may submit; callbacks never wait for I2S or free buffers. */
void audio_output_select_source(audio_source_t source);
void audio_output_set_external_format(uint32_t rate, unsigned channels);
void audio_output_set_external_playing(bool playing);
void audio_output_submit_pcm(audio_source_t source, const uint8_t *data, uint32_t len);
void audio_output_set_acl(bool connected);
void audio_output_set_connection(bool connected);
void audio_output_set_playing(bool playing);
void audio_output_set_format(uint32_t rate, unsigned channels);
void audio_output_set_receive_only(bool enabled);
void audio_output_set_diagnostic(audio_diagnostic_mode_t mode);
void audio_output_set_drive(bool reduced);
void audio_output_set_bt_warning_logs(bool enabled);
void audio_output_set_volume(uint8_t volume);
uint8_t audio_output_get_volume(void);
/* AVRCP updates the cached Bluetooth volume even while FM is selected. */
void audio_output_set_bt_volume(uint8_t volume);
uint8_t audio_output_get_bt_volume(void);
void audio_output_start_test_tone(void);
void audio_output_play_prompt(speaker_prompt_t prompt);
/* Interrupts normal prompts and suppresses the selected audio source until done. */
esp_err_t audio_output_play_priority_prompt(speaker_prompt_t prompt);
/* 16 kHz mono signed 16-bit little-endian PCM; caller owns immutable buffer
 * until prompt_active becomes false. Max one second; busy requests rejected. */
esp_err_t audio_output_play_priority_pcm(const uint8_t *pcm, size_t bytes);
/* Repeat immutable PCM for up to duration_ms; explicit stop is asynchronous. */
esp_err_t audio_output_play_priority_pcm_loop(const uint8_t *pcm, size_t bytes, uint32_t duration_ms);
void audio_output_stop_priority_pcm(void);
void audio_output_pcm_callback(const uint8_t *data, uint32_t len);
void audio_output_get_status(speaker_status_t *status);
