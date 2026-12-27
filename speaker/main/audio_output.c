#include "audio_output.h"
#include <string.h>
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "driver/uart.h"
#include "esp_clock_output.h"
#include "soc/gpio_struct.h"
#include "soc/gpio_sig_map.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "audio_buffer.h"
#include "audio_dsp.h"
#include "speaker_config.h"
#include "amplifier_ctrl.h"

static const char *TAG = "audio";
_Static_assert(SPEAKER_PREFILL_BLOCKS > 0 && SPEAKER_PREFILL_BLOCKS < SPEAKER_PCM_BLOCK_COUNT,
               "Prefill must fit in the fixed PCM block pool");
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static speaker_status_t s_state = {.gpio_drive_cap = GPIO_DRIVE_CAP_2, .bt_warning_logs = true, .volume = SPEAKER_DEFAULT_VOLUME};
static i2s_chan_handle_t s_tx;

static TaskHandle_t s_task;
static StaticSemaphore_t s_init_sem_storage;
static SemaphoreHandle_t s_init_sem;
static esp_err_t s_init_result;
// The audio task consumes the 16-bit staging buffer before I2S writes.
static union {
    int16_t narrow[SPEAKER_PCM_BLOCK_BYTES];
    int32_t wide[SPEAKER_PCM_BLOCK_BYTES];
} stage;
#define s_mono_stereo stage.narrow
static const uint8_t s_silence[SPEAKER_I2S_DMA_COUNT * SPEAKER_I2S_DMA_FRAMES * 8] = {0};
#define s_fm_i2s stage.wide
static pcm_block_t s_clock_block;  /* Synthetic PCM, owned by the audio task. */
static esp_err_t init_i2s(void);
static bool s_bt_ready, s_ever_connected;
/* Cache the live phone stream while FM owns the physical output. */
static bool s_bt_playing, s_bt_format_valid;
static uint32_t s_bt_rate, s_bt_channels;
static uint8_t s_bt_volume = SPEAKER_DEFAULT_VOLUME, s_fm_volume = SPEAKER_FM_OUTPUT_VOLUME;

extern const uint8_t bt_mode_prompt_pcm_start[] asm("_binary_bt_mode_prompt_pcm_start");
extern const uint8_t bt_mode_prompt_pcm_end[] asm("_binary_bt_mode_prompt_pcm_end");
extern const uint8_t bt_connected_prompt_pcm_start[] asm("_binary_bt_connected_prompt_pcm_start");
extern const uint8_t bt_connected_prompt_pcm_end[] asm("_binary_bt_connected_prompt_pcm_end");
extern const uint8_t bt_disconnected_prompt_pcm_start[] asm("_binary_bt_disconnected_prompt_pcm_start");
extern const uint8_t bt_disconnected_prompt_pcm_end[] asm("_binary_bt_disconnected_prompt_pcm_end");
extern const uint8_t radio_mode_prompt_pcm_start[] asm("_binary_radio_mode_prompt_pcm_start");
extern const uint8_t radio_mode_prompt_pcm_end[] asm("_binary_radio_mode_prompt_pcm_end");

#define PROMPT_RATE_HZ 44100U
#define PROMPT_Q32_ONE (UINT64_C(1) << 32)
#define PROMPT_QUEUE_CAPACITY 3U
#define PROMPT_FADE_FRAMES (PROMPT_RATE_HZ / 5U) /* 200 ms prompt edge fade. */

static speaker_prompt_t s_prompt_queue[PROMPT_QUEUE_CAPACITY];
static uint8_t s_prompt_queue_head, s_prompt_queue_tail, s_prompt_queue_count;
static bool s_priority_prompt;
static const uint8_t *s_priority_pcm;
static size_t s_priority_pcm_bytes;
static int64_t s_priority_deadline_us;
static bool s_priority_cancel;

typedef struct {
    const uint8_t *pcm;
    size_t frames;
    uint32_t rate;
} prompt_asset_t;

static bool get_prompt_asset(speaker_prompt_t prompt, prompt_asset_t *asset)
{
    const uint8_t *start = NULL, *end = NULL;
    switch (prompt) {
    case SPEAKER_PROMPT_SCREEN_PCM:
        if (!s_priority_pcm || !s_priority_pcm_bytes) return false;
        asset->pcm = s_priority_pcm;
        asset->frames = s_priority_pcm_bytes / sizeof(int16_t);
        asset->rate = 16000U;
        return true;
    case SPEAKER_PROMPT_BT_MODE:
        start = bt_mode_prompt_pcm_start;
        end = bt_mode_prompt_pcm_end;
        break;
    case SPEAKER_PROMPT_BT_CONNECTED:
        start = bt_connected_prompt_pcm_start;
        end = bt_connected_prompt_pcm_end;
        break;
    case SPEAKER_PROMPT_BT_DISCONNECTED:
        start = bt_disconnected_prompt_pcm_start;
        end = bt_disconnected_prompt_pcm_end;
        break;
    case SPEAKER_PROMPT_RADIO_MODE:
        start = radio_mode_prompt_pcm_start;
        end = radio_mode_prompt_pcm_end;
        break;
    default:
        return false;
    }
    uintptr_t start_address = (uintptr_t)start;
    uintptr_t end_address = (uintptr_t)end;
    if (end_address <= start_address || ((size_t)(end_address - start_address) & 1U)) return false;
    asset->pcm = start;
    asset->frames = (size_t)(end_address - start_address) / sizeof(int16_t);
    asset->rate = PROMPT_RATE_HZ;
    return true;
}

static int16_t prompt_sample(const prompt_asset_t *asset, size_t frame)
{
    int16_t sample;
    if (frame >= asset->frames) return 0;
    memcpy(&sample, asset->pcm + frame * sizeof(sample), sizeof(sample));
    return sample;
}

static int32_t limit_sample(int32_t sample)
{
    if (sample > INT16_MAX) return INT16_MAX;
    if (sample < INT16_MIN) return INT16_MIN;
    return sample;
}

static size_t render_prompt(speaker_prompt_t prompt, uint64_t position_q32,
                            uint32_t output_rate, int16_t *stereo, size_t max_frames,
                            bool mix_music, uint64_t *next_position_q32)
{
    prompt_asset_t asset;
    if (!output_rate || !get_prompt_asset(prompt, &asset)) return 0;
    uint64_t end_q32 = (uint64_t)asset.frames << 32;
    if (position_q32 >= end_q32) return 0;

    uint64_t step_q32 = ((uint64_t)asset.rate << 32) / output_rate;
    uint32_t fade_frames = asset.rate / (prompt == SPEAKER_PROMPT_SCREEN_PCM ? 100U : 5U);
    uint64_t remaining_q32 = end_q32 - position_q32;
    size_t frames = (size_t)((remaining_q32 + step_q32 - 1) / step_q32);
    if (frames > max_frames) frames = max_frames;

    for (size_t i = 0; i < frames; ++i) {
        uint64_t sample_pos_q32 = position_q32 + (uint64_t)i * step_q32;
        size_t source_frame = (size_t)(sample_pos_q32 >> 32);
        uint32_t fraction = (uint32_t)sample_pos_q32;
        int32_t sample0 = prompt_sample(&asset, source_frame);
        int32_t sample1 = prompt_sample(&asset, source_frame + 1);
        int32_t voice = sample0 + (int32_t)(((int64_t)(sample1 - sample0) * fraction) >> 32);
        int32_t left = voice;
        int32_t right = voice;

        if (mix_music) {
            uint32_t fade_in_q15 = source_frame >= fade_frames ? 32768U :
                (uint32_t)((uint64_t)source_frame * 32768U / fade_frames);
            uint64_t left_q32 = end_q32 - sample_pos_q32;
            uint32_t fade_out_q15 = left_q32 >= ((uint64_t)fade_frames << 32) ? 32768U :
                (uint32_t)(left_q32 * 32768U / ((uint64_t)fade_frames << 32));
            uint32_t voice_gain_q15 = fade_in_q15 < fade_out_q15 ? fade_in_q15 : fade_out_q15;
            /* Prompts take exclusive output; Bluetooth PCM is resumed separately
             * with a controlled fade after the prompt queue is empty. */
            left = right = voice * (int32_t)voice_gain_q15 / 32768;
        }

        stereo[i * 2] = (int16_t)limit_sample(left);
        stereo[i * 2 + 1] = (int16_t)limit_sample(right);
    }

    uint64_t next = position_q32 + (uint64_t)frames * step_q32;
    *next_position_q32 = next < end_q32 ? next : end_q32;
    return frames;
}

static void consume_prompt(speaker_prompt_t prompt, uint64_t old_position_q32,
                           uint64_t next_position_q32)
{
    prompt_asset_t asset;
    if (!get_prompt_asset(prompt, &asset)) return;
    uint64_t end_q32 = (uint64_t)asset.frames << 32;
    taskENTER_CRITICAL(&s_lock);
    if (s_state.prompt_active && s_state.prompt == prompt &&
        s_state.prompt_position_q32 == old_position_q32) {
        if (next_position_q32 >= end_q32 && s_priority_prompt && s_priority_deadline_us &&
            !s_priority_cancel && esp_timer_get_time() < s_priority_deadline_us) {
            s_state.prompt_position_q32 = 0;
        } else if (next_position_q32 >= end_q32 && s_prompt_queue_count) {
            s_state.prompt = s_prompt_queue[s_prompt_queue_head];
            s_prompt_queue_head = (s_prompt_queue_head + 1U) % PROMPT_QUEUE_CAPACITY;
            --s_prompt_queue_count;
            s_state.prompt_position_q32 = 0;
        } else if (next_position_q32 >= end_q32) {
            s_state.prompt = SPEAKER_PROMPT_NONE;
            s_state.prompt_position_q32 = 0;
            s_state.prompt_active = false;
            s_priority_prompt = false;
            s_priority_deadline_us = 0;
            s_priority_cancel = false;
        } else {
            s_state.prompt_position_q32 = next_position_q32;
        }
    }
    taskEXIT_CRITICAL(&s_lock);
}

static void release_block(pcm_block_t *block)
{
    if (block != &s_clock_block) audio_buffer_release(block);
}

static bool IRAM_ATTR dma_sent(i2s_chan_handle_t handle, i2s_event_data_t *event, void *ctx)
{
    /* Actual DMA completions, independent of bytes accepted by i2s_channel_write. */
    portENTER_CRITICAL_ISR(&s_lock);
    s_state.dma_bytes += event->size;
    portEXIT_CRITICAL_ISR(&s_lock);
    return false;
}

static bool IRAM_ATTR dma_tx_queue_overflow(i2s_chan_handle_t handle, i2s_event_data_t *event, void *ctx)
{
    portENTER_CRITICAL_ISR(&s_lock);
    ++s_state.i2s_tx_queue_overflows;
    portEXIT_CRITICAL_ISR(&s_lock);
    return false;
}

static void get_state(speaker_status_t *status)
{
    taskENTER_CRITICAL(&s_lock);
    *status = s_state;
    status->system_state = s_state.i2s_errors ? SPEAKER_ERROR :
        !s_bt_ready ? SPEAKER_BOOT :
        s_state.playing && s_state.format_valid ? SPEAKER_AUDIO_PLAYING :
        s_state.a2dp_connected && s_state.format_valid ? SPEAKER_AUDIO_PAUSED :
        s_state.a2dp_connected ? SPEAKER_BT_CONNECTED :
        s_ever_connected ? SPEAKER_BT_DISCONNECTED : SPEAKER_BT_READY;
    taskEXIT_CRITICAL(&s_lock);
}

void audio_output_get_status(speaker_status_t *status)
{
    get_state(status);
    if (s_task) status->audio_stack_free = uxTaskGetStackHighWaterMark(s_task);
}

void audio_output_set_acl(bool connected)
{
    taskENTER_CRITICAL(&s_lock);
    s_state.acl_connected = connected;
    taskEXIT_CRITICAL(&s_lock);
    if (!connected) audio_output_set_connection(false);
}

void audio_output_set_connection(bool connected)
{
    taskENTER_CRITICAL(&s_lock);
    if (connected) s_ever_connected = true;
    if (!connected) {
        s_bt_playing = s_bt_format_valid = false;
        s_bt_rate = s_bt_channels = 0;
    }
    if (s_state.source == AUDIO_SOURCE_BLUETOOTH &&
        (s_state.a2dp_connected != connected || !connected)) {
        ++s_state.generation;
        s_state.playing = false;
        if (!connected) s_state.format_valid = false;
    }
    s_state.a2dp_connected = connected;
    taskEXIT_CRITICAL(&s_lock);
}

void audio_output_set_playing(bool playing)
{
    taskENTER_CRITICAL(&s_lock);
    s_bt_playing = playing;
    if (s_state.source != AUDIO_SOURCE_BLUETOOTH) { taskEXIT_CRITICAL(&s_lock); return; }
    if (s_state.playing != playing) ++s_state.generation;
    s_state.playing = playing;
    taskEXIT_CRITICAL(&s_lock);
}

static void set_source_format(audio_source_t source, uint32_t rate, unsigned channels)
{
    bool valid = (rate == 16000 || rate == 32000 || rate == 44100 || rate == 48000)
                 && (channels == 1 || channels == 2);
    taskENTER_CRITICAL(&s_lock);
    if (source == AUDIO_SOURCE_BLUETOOTH) {
        s_bt_rate = rate;
        s_bt_channels = channels;
        s_bt_format_valid = valid;
    }
    if (s_state.source != source) { taskEXIT_CRITICAL(&s_lock); return; }
    ++s_state.generation;
    s_state.sample_rate = rate;
    s_state.channels = channels;
    s_state.format_valid = valid;
    taskEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "%s, rate=%lu Hz, channels=%u, valid=%d",
             source == AUDIO_SOURCE_BLUETOOTH ? "Negotiated SBC -> signed PCM16LE" : "External signed PCM16LE",
             (unsigned long)rate, channels, valid);
}

void audio_output_set_format(uint32_t rate, unsigned channels)
{
    set_source_format(AUDIO_SOURCE_BLUETOOTH, rate, channels);
}

void audio_output_set_external_format(uint32_t rate, unsigned channels)
{
    set_source_format(AUDIO_SOURCE_EXTERNAL_PCM, rate, channels);
}

void audio_output_set_external_playing(bool playing)
{
    taskENTER_CRITICAL(&s_lock);
    if (s_state.source == AUDIO_SOURCE_EXTERNAL_PCM) {
        if (s_state.playing != playing) ++s_state.generation;
        s_state.playing = playing;
    }
    taskEXIT_CRITICAL(&s_lock);
}

void audio_output_set_bt_ready(void)
{
    taskENTER_CRITICAL(&s_lock);
    s_bt_ready = true;
    taskEXIT_CRITICAL(&s_lock);
}

void audio_output_select_source(audio_source_t source)
{
    if (source != AUDIO_SOURCE_BLUETOOTH && source != AUDIO_SOURCE_EXTERNAL_PCM) return;
    taskENTER_CRITICAL(&s_lock);
    ++s_state.generation;
    s_state.source = source;
    s_state.playing = source == AUDIO_SOURCE_BLUETOOTH && s_bt_playing;
    s_state.format_valid = source == AUDIO_SOURCE_BLUETOOTH && s_bt_format_valid;
    s_state.sample_rate = source == AUDIO_SOURCE_BLUETOOTH ? s_bt_rate : 0;
    s_state.channels = source == AUDIO_SOURCE_BLUETOOTH ? s_bt_channels : 0;
    s_state.volume = source == AUDIO_SOURCE_BLUETOOTH ? s_bt_volume : s_fm_volume;
    if (!s_priority_prompt) {
        s_state.prompt_active = false;
        s_state.prompt = SPEAKER_PROMPT_NONE;
        s_state.prompt_position_q32 = 0;
        s_prompt_queue_head = s_prompt_queue_tail = s_prompt_queue_count = 0;
    }
    /* The requested FM rollback includes the amplifier-off headphone profile.
     * Apply on source selection so reconnects/recovery retain the baseline;
     * Bluetooth returns to normal speaker output. Console 'p' can override it. */
    bool headphone_baseline = source == AUDIO_SOURCE_EXTERNAL_PCM && SPEAKER_FM_HEADPHONE_BASELINE;
    s_state.diagnostic_mode = headphone_baseline ? AUDIO_DIAG_AMP_OFF : AUDIO_DIAG_NORMAL;
    s_state.gpio_drive_cap = headphone_baseline ? GPIO_DRIVE_CAP_0 : GPIO_DRIVE_CAP_2;
    s_state.receive_only = false;
    taskEXIT_CRITICAL(&s_lock);
}

void audio_output_set_receive_only(bool enabled)
{
    audio_output_set_diagnostic(enabled ? AUDIO_DIAG_RECEIVE_ONLY : AUDIO_DIAG_NORMAL);
}

void audio_output_set_diagnostic(audio_diagnostic_mode_t mode)
{
    if (mode < AUDIO_DIAG_NORMAL || mode > AUDIO_DIAG_AMP_OFF) return;
    taskENTER_CRITICAL(&s_lock);
    if (s_state.diagnostic_mode != mode) ++s_state.generation;
    s_state.diagnostic_mode = mode;
    s_state.receive_only = mode == AUDIO_DIAG_RECEIVE_ONLY;
    taskEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "Diagnostic mode=%d (0=normal 1=receive 2=buffer 3=clock 4=buffered zero 5=data pin off 6=tone 7=amp off)", mode);
}

void audio_output_set_drive(bool reduced)
{
    uint32_t drive = reduced ? GPIO_DRIVE_CAP_0 : GPIO_DRIVE_CAP_2;
    taskENTER_CRITICAL(&s_lock);
    if (s_state.gpio_drive_cap != drive) ++s_state.generation;
    s_state.gpio_drive_cap = drive;
    taskEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "Diagnostic I2S GPIO drive capability=%lu", (unsigned long)drive);
}

void audio_output_set_bt_warning_logs(bool enabled)
{
    esp_log_level_set("BT_APPL", enabled ? ESP_LOG_WARN : ESP_LOG_ERROR);
    taskENTER_CRITICAL(&s_lock);
    s_state.bt_warning_logs = enabled;
    taskEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "Diagnostic BT_APPL warning logs=%d; PCM counters remain enabled", enabled);
}

void audio_output_pcm_callback(const uint8_t *data, uint32_t len)
{
    audio_output_submit_pcm(AUDIO_SOURCE_BLUETOOTH, data, len);
}

void audio_output_submit_pcm(audio_source_t source, const uint8_t *data, uint32_t len)
{
    int64_t callback_start = esp_timer_get_time();
    uint32_t generation, channels;
    bool accept, diagnostic;
    taskENTER_CRITICAL(&s_lock);
    if (s_state.source != source) { taskEXIT_CRITICAL(&s_lock); return; }
    ++s_state.pcm_callbacks;
    s_state.pcm_bytes += len;
    generation = s_state.generation;
    channels = s_state.channels;
    diagnostic = s_state.diagnostic_mode == AUDIO_DIAG_RECEIVE_ONLY ||
                 s_state.diagnostic_mode == AUDIO_DIAG_TEST_TONE ||
                 s_state.diagnostic_mode == AUDIO_DIAG_CLOCK_ONLY;
    accept = (source != AUDIO_SOURCE_BLUETOOTH || s_state.a2dp_connected) && s_state.playing && s_state.format_valid;
    taskEXIT_CRITICAL(&s_lock);
    size_t copied = 0;
    bool invalid = !data || !channels || len % (channels * sizeof(int16_t));
    if (accept && !invalid && !diagnostic) copied = audio_buffer_submit(data, len, generation, source == AUDIO_SOURCE_BLUETOOTH ? pdMS_TO_TICKS(8) : 0);
    taskENTER_CRITICAL(&s_lock);
    s_state.queued_bytes += copied;
    if (!invalid) s_state.pcm_frames += len / (channels * sizeof(int16_t));
    if (accept && !invalid && diagnostic) s_state.diagnostic_bytes += len;
    else s_state.dropped_bytes += len - copied;
    if (accept && !invalid && !diagnostic && copied != len) ++s_state.overflow;
    if (invalid) ++s_state.invalid_pcm;
    uint32_t elapsed = (uint32_t)(esp_timer_get_time() - callback_start);
    if (elapsed > s_state.pcm_callback_max_us) s_state.pcm_callback_max_us = elapsed;
    taskEXIT_CRITICAL(&s_lock);
}

static void amp_enable(bool enable)
{
    amplifier_ctrl_set_enabled(enable);
}

void audio_output_set_volume(uint8_t volume)
{
    if (volume > 127) volume = 127;
    taskENTER_CRITICAL(&s_lock);
    s_state.volume = volume;
    if (s_state.source == AUDIO_SOURCE_BLUETOOTH) s_bt_volume = volume;
    else s_fm_volume = volume;
    taskEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "Absolute volume=%u/127; linear gain, maximum=0 dB", volume);
}

uint8_t audio_output_get_volume(void)
{
    taskENTER_CRITICAL(&s_lock);
    uint8_t volume = s_state.volume;
    taskEXIT_CRITICAL(&s_lock);
    return volume;
}

void audio_output_set_bt_volume(uint8_t volume)
{
    if (volume > 127) volume = 127;
    taskENTER_CRITICAL(&s_lock);
    s_bt_volume = volume;
    if (s_state.source == AUDIO_SOURCE_BLUETOOTH) s_state.volume = volume;
    taskEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "Bluetooth volume=%u/127 (cached independently of FM)", volume);
}

uint8_t audio_output_get_bt_volume(void)
{
    taskENTER_CRITICAL(&s_lock);
    uint8_t volume = s_bt_volume;
    taskEXIT_CRITICAL(&s_lock);
    return volume;
}

void audio_output_start_test_tone(void)
{
    taskENTER_CRITICAL(&s_lock);
    ++s_state.generation;
    s_state.diagnostic_mode = AUDIO_DIAG_TEST_TONE;
    s_state.receive_only = false;
    s_state.tone_deadline_us = esp_timer_get_time() + 2000000;
    taskEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "Test tones: 500/1000/2000/4000/8000 Hz, peak=512, 2 seconds, automatic return to normal");
}

void audio_output_play_prompt(speaker_prompt_t prompt)
{
    prompt_asset_t asset;
    if (prompt == SPEAKER_PROMPT_SCREEN_PCM || !get_prompt_asset(prompt, &asset)) {
        ESP_LOGW(TAG, "Ignoring unknown prompt id=%d", prompt);
        return;
    }

    bool accepted = false;
    taskENTER_CRITICAL(&s_lock);
    if (s_priority_prompt) { taskEXIT_CRITICAL(&s_lock); return; }
    /* Background phone events must not interrupt the radio. */
    if (s_state.source == AUDIO_SOURCE_EXTERNAL_PCM && prompt != SPEAKER_PROMPT_RADIO_MODE) {
        taskEXIT_CRITICAL(&s_lock);
        return;
    }
    if (!s_state.prompt_active) {
        if (!s_state.playing) ++s_state.generation;
        s_state.prompt = prompt;
        s_state.prompt_position_q32 = 0;
        s_state.prompt_active = true;
        accepted = true;
    } else if (s_prompt_queue_count < PROMPT_QUEUE_CAPACITY) {
        s_prompt_queue[s_prompt_queue_tail] = prompt;
        s_prompt_queue_tail = (s_prompt_queue_tail + 1U) % PROMPT_QUEUE_CAPACITY;
        ++s_prompt_queue_count;
        accepted = true;
    }
    taskEXIT_CRITICAL(&s_lock);

    if (accepted) ESP_LOGI(TAG, "Queued prompt id=%d (%u frames)", prompt, (unsigned)asset.frames);
    else ESP_LOGW(TAG, "Prompt queue full; dropped id=%d", prompt);
}

esp_err_t audio_output_play_priority_prompt(speaker_prompt_t prompt)
{
    prompt_asset_t asset;
    if (prompt == SPEAKER_PROMPT_SCREEN_PCM) return ESP_ERR_INVALID_ARG;
    if (!get_prompt_asset(prompt, &asset)) return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&s_lock);
    if (s_priority_prompt) { taskEXIT_CRITICAL(&s_lock); return ESP_ERR_INVALID_STATE; }
    if (s_state.diagnostic_mode != AUDIO_DIAG_NORMAL) { taskEXIT_CRITICAL(&s_lock); return ESP_ERR_NOT_SUPPORTED; }
    s_prompt_queue_head = s_prompt_queue_tail = s_prompt_queue_count = 0;
    s_priority_prompt = true;
    s_priority_deadline_us = 0;
    s_priority_cancel = false;
    s_state.prompt = prompt;
    s_state.prompt_position_q32 = 0;
    s_state.prompt_active = true;
    ++s_state.generation;
    taskEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "Priority prompt id=%d (%u frames)", prompt, (unsigned)asset.frames);
    return ESP_OK;
}

esp_err_t audio_output_play_priority_pcm(const uint8_t *pcm, size_t bytes)
{
    return audio_output_play_priority_pcm_loop(pcm, bytes, 0);
}

esp_err_t audio_output_play_priority_pcm_loop(const uint8_t *pcm, size_t bytes, uint32_t duration_ms)
{
    if (!pcm || !bytes || (bytes & 1U) || bytes > 32000U || duration_ms > 30000U) return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&s_lock);
    if (s_priority_prompt && s_state.prompt == SPEAKER_PROMPT_SCREEN_PCM) { taskEXIT_CRITICAL(&s_lock); return ESP_ERR_INVALID_STATE; }
    if (s_state.diagnostic_mode != AUDIO_DIAG_NORMAL) { taskEXIT_CRITICAL(&s_lock); return ESP_ERR_NOT_SUPPORTED; }
    s_priority_pcm = pcm;
    s_priority_pcm_bytes = bytes;
    s_prompt_queue_head = s_prompt_queue_tail = s_prompt_queue_count = 0;
    s_priority_prompt = true;
    s_priority_deadline_us = duration_ms ? esp_timer_get_time() + (int64_t)duration_ms * 1000 : 0;
    s_priority_cancel = false;
    s_state.prompt = SPEAKER_PROMPT_SCREEN_PCM;
    s_state.prompt_position_q32 = 0;
    s_state.prompt_active = true;
    ++s_state.generation;
    taskEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

void audio_output_stop_priority_pcm(void)
{
    taskENTER_CRITICAL(&s_lock);
    if (s_priority_prompt && s_state.prompt == SPEAKER_PROMPT_SCREEN_PCM)
        s_priority_cancel = true;
    taskEXIT_CRITICAL(&s_lock);
}

/* Only the output task ends a priority buffer, so status=false is a safe
 * ownership boundary for the producer. */
static void service_priority_stop(void)
{
    taskENTER_CRITICAL(&s_lock);
    if (s_priority_prompt && s_state.prompt == SPEAKER_PROMPT_SCREEN_PCM &&
        (s_priority_cancel || (s_priority_deadline_us && esp_timer_get_time() >= s_priority_deadline_us))) {
        s_state.prompt_active = false;
        s_state.prompt = SPEAKER_PROMPT_NONE;
        s_state.prompt_position_q32 = 0;
        s_priority_prompt = false;
        s_priority_deadline_us = 0;
        s_priority_cancel = false;
        ++s_state.generation;
    }
    taskEXIT_CRITICAL(&s_lock);
}

static esp_err_t stop_output(bool *enabled)
{
    amp_enable(false);
    if (!*enabled) return ESP_OK;
    esp_err_t err = i2s_channel_disable(s_tx);
    if (err == ESP_OK) *enabled = false;
    taskENTER_CRITICAL(&s_lock);
    s_state.i2s_running = *enabled;
    taskEXIT_CRITICAL(&s_lock);
    return err;
}

static void record_error(esp_err_t err)
{
    static int64_t last_log;
    taskENTER_CRITICAL(&s_lock);
    ++s_state.i2s_errors;
    taskEXIT_CRITICAL(&s_lock);
    int64_t now = esp_timer_get_time();
    if (now - last_log > 1000000) {
        ESP_LOGE(TAG, "I2S operation failed: %s (0x%x)", esp_err_to_name(err), err);
        last_log = now;
    }
}

static void audio_task(void *arg)
{
    /* The allocating core owns the peripheral interrupt. Keep both the I2S
     * interrupt and its writer on core 1, away from the Bluetooth controller. */
    s_init_result = init_i2s();
    if (s_init_result != ESP_OK) s_task = NULL;
    xSemaphoreGive(s_init_sem);
    if (s_init_result != ESP_OK) {
        vTaskDelete(NULL);
        return;
    }
    bool enabled = false, primed = false, starved = false;
    uint32_t generation = UINT32_MAX;
    int64_t last_pcm = 0;
    bool was_music_active = false;
    bool was_prompt_active = false, prompt_resume_pending = false;
    uint32_t music_fade_remaining = 0, music_fade_total = 0;
    for (;;) {
        service_priority_stop();
        speaker_status_t st;
        get_state(&st);
        bool tone = st.diagnostic_mode == AUDIO_DIAG_TEST_TONE;
        bool prompt_active = st.prompt_active && st.diagnostic_mode == AUDIO_DIAG_NORMAL;
        bool music_active = (st.source != AUDIO_SOURCE_BLUETOOTH || st.a2dp_connected) &&
                            st.playing && st.format_valid && !st.receive_only;
        unsigned prefill_blocks = ((st.source == AUDIO_SOURCE_BLUETOOTH ? SPEAKER_PREFILL_BLOCKS : 7) * st.channels + 1) / 2;
        if (prompt_active) {
            was_prompt_active = true;
        } else if (was_prompt_active) {
            was_prompt_active = false;
            prompt_resume_pending = true;
        }
        if (music_active && !was_music_active) {
            music_fade_total = st.sample_rate / 5U; /* 200 ms fade-in after stream start/resume. */
            music_fade_remaining = music_fade_total;
        }
        if (prompt_resume_pending && music_active) {
            music_fade_total = st.sample_rate / 2U; /* 500 ms fade after a voice prompt. */
            music_fade_remaining = music_fade_total;
            prompt_resume_pending = false;
        }
        was_music_active = music_active;
        if (tone && esp_timer_get_time() >= st.tone_deadline_us) {
            audio_output_set_diagnostic(AUDIO_DIAG_NORMAL);
            continue;
        }
        if (generation != st.generation) {
            esp_err_t err = stop_output(&enabled);
            if (err != ESP_OK) { record_error(err); vTaskDelay(pdMS_TO_TICKS(10)); continue; }
            primed = false;
            starved = false;
            /* gpio_set_direction(..., OUTPUT) resets the GPIO matrix route to
             * SIG_GPIO_OUT_IDX on ESP32. Rebind through I2S after every stream
             * generation instead, including return from data-pin diagnostics. */
            i2s_std_gpio_config_t pins = {
                .mclk = I2S_GPIO_UNUSED, .bclk = SPEAKER_I2S_BCLK,
                .ws = SPEAKER_I2S_WS,
                .dout = st.diagnostic_mode == AUDIO_DIAG_DATA_PIN_OFF ? I2S_GPIO_UNUSED : SPEAKER_I2S_DOUT,
                .din = I2S_GPIO_UNUSED,
            };
            err = i2s_channel_reconfig_std_gpio(s_tx, &pins);
            if (err == ESP_OK && st.diagnostic_mode == AUDIO_DIAG_DATA_PIN_OFF)
                err = gpio_set_direction(SPEAKER_I2S_DOUT, GPIO_MODE_DISABLE);
            if (err == ESP_OK && st.diagnostic_mode != AUDIO_DIAG_DATA_PIN_OFF) {
                unsigned route = GPIO.func_out_sel_cfg[SPEAKER_I2S_DOUT].func_sel;
                ESP_LOGI(TAG, "DOUT GPIO%d matrix signal=%u (I2S1 TX expected=%u)",
                         SPEAKER_I2S_DOUT, route, I2S1O_DATA_OUT23_IDX);
                if (route != I2S1O_DATA_OUT23_IDX) err = ESP_ERR_INVALID_STATE;
            }
            if (err == ESP_OK) err = gpio_set_drive_capability(SPEAKER_I2S_DOUT, st.gpio_drive_cap);
            if (err == ESP_OK) err = gpio_set_drive_capability(SPEAKER_I2S_BCLK, st.gpio_drive_cap);
            if (err == ESP_OK) err = gpio_set_drive_capability(SPEAKER_I2S_WS, st.gpio_drive_cap);
            if (err != ESP_OK) { record_error(err); vTaskDelay(pdMS_TO_TICKS(10)); continue; }
            if (st.format_valid || tone || prompt_active) {
                uint32_t rate = tone || (prompt_active && !music_active) ? PROMPT_RATE_HZ : st.sample_rate;
                i2s_data_bit_width_t width = st.source == AUDIO_SOURCE_EXTERNAL_PCM ?
                    I2S_DATA_BIT_WIDTH_32BIT : I2S_DATA_BIT_WIDTH_16BIT;
                i2s_std_slot_config_t slot = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(width, I2S_SLOT_MODE_STEREO);
                err = i2s_channel_reconfig_std_slot(s_tx, &slot);
                if (err != ESP_OK) { record_error(err); vTaskDelay(pdMS_TO_TICKS(10)); continue; }
                i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG(rate);
                err = i2s_channel_reconfig_std_clock(s_tx, &clk);
                if (err != ESP_OK) { record_error(err); vTaskDelay(pdMS_TO_TICKS(10)); continue; }
            }
            if (err == ESP_OK) err = gpio_input_enable(SPEAKER_I2S_BCLK);
            if (err == ESP_OK) err = gpio_input_enable(SPEAKER_I2S_WS);
            if (err != ESP_OK) { record_error(err); vTaskDelay(pdMS_TO_TICKS(10)); continue; }
            if (st.source == AUDIO_SOURCE_EXTERNAL_PCM) {
                taskENTER_CRITICAL(&s_lock);
                ++s_state.fm_clock_reconfigs;
                taskEXIT_CRITICAL(&s_lock);
            }
            generation = st.generation;
        }
        bool active = tone || music_active || prompt_active;
        /* The PCM1808 needs BCK/LRC before it can produce samples. Start the
         * output clock with silence instead of waiting for the capture queue. */
        if (music_active && st.source == AUDIO_SOURCE_EXTERNAL_PCM && !enabled) {
            size_t loaded = 0;
            esp_err_t err = i2s_channel_preload_data(s_tx, s_silence, sizeof(s_silence), &loaded);
            if (err == ESP_OK && loaded != sizeof(s_silence)) err = ESP_ERR_INVALID_SIZE;
            if (err == ESP_OK) err = i2s_channel_enable(s_tx);
            if (err != ESP_OK) { record_error(err); vTaskDelay(pdMS_TO_TICKS(10)); continue; }
            enabled = true;
            taskENTER_CRITICAL(&s_lock);
            s_state.i2s_running = true;
            taskEXIT_CRITICAL(&s_lock);
        }
        bool clock_only = active && st.diagnostic_mode == AUDIO_DIAG_CLOCK_ONLY;
        bool synthetic = clock_only || tone;
        /* A temporarily empty software queue can still have a full DMA pipeline.
         * Wait for that pipeline's duration before adding zeros, so normal SBC
         * packet spacing does not insert silence and push real PCM into overflow. */
        uint32_t wait_ms = 5;
        if (enabled && music_active && st.sample_rate) {
            wait_ms = SPEAKER_I2S_DMA_COUNT * SPEAKER_I2S_DMA_FRAMES * 1000 / st.sample_rate;
            if (wait_ms > 2) wait_ms -= 2;
        }
        pcm_block_t *b = NULL;
        bool music_block = false, prompt_only = false;
        size_t prompt_frames_rendered = 0;
        uint64_t prompt_next_position_q32 = st.prompt_position_q32;
        if (synthetic) {
            s_clock_block.generation = generation;
            s_clock_block.size = SPEAKER_PCM_BLOCK_BYTES;
            if (tone) audio_dsp_tone((int16_t *)s_clock_block.data, SPEAKER_PCM_BLOCK_BYTES / 4);
            else memset(s_clock_block.data, 0, sizeof(s_clock_block.data));
            b = &s_clock_block;
        } else if (music_active) {
            /* Keep playing the prompt while PCM builds its own time margin.
             * A prompt-only DMA block must not mark the music queue primed. */
            if (!(prompt_active && !primed && audio_buffer_ready_blocks() < prefill_blocks))
                b = audio_buffer_receive(pdMS_TO_TICKS(wait_ms));
            music_block = b != NULL;
        } else if (!prompt_active) {
            /* Keep the task blocked while idle and drain stale PCM after a
             * source stop instead of spinning on an empty queue. */
            b = audio_buffer_receive(pdMS_TO_TICKS(wait_ms));
        }
        if (!b && prompt_active) {
            uint32_t output_rate = music_active && st.sample_rate ? st.sample_rate : PROMPT_RATE_HZ;
            size_t prompt_frames = render_prompt(st.prompt, st.prompt_position_q32, output_rate,
                (int16_t *)s_clock_block.data, SPEAKER_PCM_BLOCK_BYTES / 4, false,
                &prompt_next_position_q32);
            if (prompt_frames) {
                s_clock_block.generation = generation;
                s_clock_block.size = prompt_frames * 4;
                b = &s_clock_block;
                prompt_only = true;
                prompt_frames_rendered = prompt_frames;
            }
        }
        if (!b) {
            if (enabled && music_active && st.source == AUDIO_SOURCE_EXTERNAL_PCM) {
                size_t written = 0;
                esp_err_t err = i2s_channel_write(s_tx, s_silence, SPEAKER_PCM_BLOCK_BYTES * 2,
                                                  &written, SPEAKER_I2S_TIMEOUT_MS);
                if (primed) {
                    taskENTER_CRITICAL(&s_lock);
                    s_state.gap_silence_bytes += written;
                    if (!starved) ++s_state.underflow;
                    taskEXIT_CRITICAL(&s_lock);
                    starved = true;
                }
                if (err != ESP_OK || written != SPEAKER_PCM_BLOCK_BYTES * 2)
                    record_error(err == ESP_OK ? ESP_ERR_INVALID_SIZE : err);
                continue;
            }
            if (enabled && active && esp_timer_get_time() - last_pcm < 100000) {
                if (!starved) {
                    taskENTER_CRITICAL(&s_lock);
                    ++s_state.underflow;
                    taskEXIT_CRITICAL(&s_lock);
                    starved = true;
                }
                size_t written = 0;
                esp_err_t err = i2s_channel_write(s_tx, s_silence, SPEAKER_PCM_BLOCK_BYTES,
                                                 &written, SPEAKER_I2S_TIMEOUT_MS);
                taskENTER_CRITICAL(&s_lock);
                s_state.gap_silence_bytes += written;
                taskEXIT_CRITICAL(&s_lock);
                if (err != ESP_OK || written != SPEAKER_PCM_BLOCK_BYTES) {
                    record_error(err == ESP_OK ? ESP_ERR_INVALID_SIZE : err);
                }
                continue;
            }
            if (enabled) {
                esp_err_t err = stop_output(&enabled);
                if (err != ESP_OK) record_error(err);
                if (active && !starved) {
                    taskENTER_CRITICAL(&s_lock);
                    ++s_state.underflow;
                    taskEXIT_CRITICAL(&s_lock);
                    starved = true;
                }
            }
            primed = false;
            continue;
        }
        /* Recheck after queue wait: pause/disconnect/reconfigure can race with PCM. */
        speaker_status_t current;
        get_state(&current);
        if (!active || current.generation != generation || b->generation != generation) {
            taskENTER_CRITICAL(&s_lock);
            if (b != &s_clock_block) s_state.stale_bytes += b->size;
            taskEXIT_CRITICAL(&s_lock);
            release_block(b);
            continue;
        }
        if (st.diagnostic_mode == AUDIO_DIAG_BUFFER_ONLY) {
            taskENTER_CRITICAL(&s_lock);
            s_state.buffer_test_bytes += b->size;
            taskEXIT_CRITICAL(&s_lock);
            release_block(b);
            continue;
        }
        /* The configured block target refers to stereo PCM. Halve the byte
         * target for mono so both formats have the same time margin. */
        if (music_block && !primed && audio_buffer_ready_blocks() < prefill_blocks - 1) {
            /* Keep the first block while building the configured margin.
             * The old 80 ms bound could start a larger prefill prematurely.
             * Polling the generation keeps pause/disconnect responsive. */
            while (audio_buffer_ready_blocks() < prefill_blocks - 1) {
                vTaskDelay(pdMS_TO_TICKS(5));
                get_state(&current);
                if (current.generation != generation) break;
            }
            if (current.generation != generation) { release_block(b); continue; }
        }
        if (!enabled) {
            /* Disable resets the DMA cursor. Clear all descriptors on every resume. */
            size_t loaded = 0;
            size_t silence_bytes = st.source == AUDIO_SOURCE_EXTERNAL_PCM ? sizeof(s_silence) : sizeof(s_silence) / 2;
            esp_err_t err = i2s_channel_preload_data(s_tx, s_silence, silence_bytes, &loaded);
            if (err != ESP_OK || loaded != silence_bytes) {
                record_error(err == ESP_OK ? ESP_ERR_INVALID_SIZE : err);
                release_block(b);
                vTaskDelay(pdMS_TO_TICKS(10));
                continue;
            }
            err = i2s_channel_enable(s_tx);
            if (err != ESP_OK) { record_error(err); release_block(b); continue; }
            enabled = true;
            taskENTER_CRITICAL(&s_lock);
            s_state.i2s_running = true;
            taskEXIT_CRITICAL(&s_lock);
        }
        if (music_block) primed = true;
        starved = false;
        last_pcm = esp_timer_get_time();
        const void *pcm = b->data;
        size_t bytes = b->size;
        uint32_t input_peak = 0, output_peak = 0;
        if (music_block) {
            bytes = audio_dsp_process(b->data, b->size, st.channels, st.volume,
                                      s_mono_stereo, &input_peak, &output_peak);
            pcm = s_mono_stereo;
            if (!prompt_active && music_fade_remaining && music_fade_total && bytes >= 4) {
                size_t frames = bytes / 4;
                for (size_t frame = 0; frame < frames && music_fade_remaining; ++frame) {
                    uint32_t progressed = music_fade_total - music_fade_remaining;
                    uint32_t gain_q15 = (uint32_t)((uint64_t)progressed * 32768U / music_fade_total);
                    for (unsigned channel = 0; channel < 2; ++channel) {
                        size_t index = frame * 2 + channel;
                        s_mono_stereo[index] = (int16_t)((int32_t)s_mono_stereo[index] * gain_q15 / 32768);
                    }
                    if (music_fade_remaining) --music_fade_remaining;
                }
            }
            if (prompt_active && st.diagnostic_mode == AUDIO_DIAG_NORMAL && bytes >= 4) {
                size_t frames = bytes / 4;
                prompt_frames_rendered = render_prompt(st.prompt, st.prompt_position_q32,
                    st.sample_rate ? st.sample_rate : PROMPT_RATE_HZ, s_mono_stereo,
                    frames, true, &prompt_next_position_q32);
                if (prompt_frames_rendered < frames)
                    memset(s_mono_stereo + prompt_frames_rendered * 2, 0,
                           (frames - prompt_frames_rendered) * 2 * sizeof(int16_t));
                pcm = s_mono_stereo;
            }
        }
        size_t written = 0;
        if (st.diagnostic_mode == AUDIO_DIAG_BUFFERED_ZERO) pcm = s_silence;
        if (st.source == AUDIO_SOURCE_EXTERNAL_PCM) {
            const int16_t *input = pcm;
            size_t samples = bytes / sizeof(*input);
            if (samples > sizeof(s_fm_i2s) / sizeof(s_fm_i2s[0])) {
                record_error(ESP_ERR_INVALID_SIZE);
                release_block(b);
                continue;
            }
            // Expand backwards in case input is stage.narrow. memcpy avoids aliasing.
            for (size_t i=samples; i-- > 0;) {
                int16_t sample;
                memcpy(&sample,(const uint8_t*)pcm+i*sizeof(sample),sizeof(sample));
                s_fm_i2s[i]=(int32_t)sample*65536;
            }
            pcm = s_fm_i2s;
            bytes = samples * sizeof(s_fm_i2s[0]);
        }
        esp_err_t err = i2s_channel_write(s_tx, pcm, bytes, &written, SPEAKER_I2S_TIMEOUT_MS);
        /* Enable only after the driver accepts a full valid audio block.
         * Silence/clock/data-pin diagnostics must keep the amplifier off. */
        if (err == ESP_OK && written == bytes && bytes &&
            (st.diagnostic_mode == AUDIO_DIAG_NORMAL || tone)) {
            get_state(&current);
            if (current.generation == generation) amp_enable(true);
        }
        taskENTER_CRITICAL(&s_lock);
        if (clock_only) s_state.clock_test_bytes += written;
        else if (tone) s_state.tone_bytes += written;
        else if (prompt_only) s_state.prompt_bytes += written;
        else if (st.diagnostic_mode == AUDIO_DIAG_BUFFERED_ZERO) s_state.zero_test_bytes += written;
        else if (st.diagnostic_mode == AUDIO_DIAG_AMP_OFF) s_state.amp_off_test_bytes += written;
        else s_state.i2s_bytes += written;
        if (music_block) {
            s_state.input_peak = input_peak;
            s_state.output_peak = st.diagnostic_mode == AUDIO_DIAG_BUFFERED_ZERO ? 0 : output_peak;
        }
        if (music_block && prompt_frames_rendered && err == ESP_OK && written == bytes)
            s_state.prompt_bytes += prompt_frames_rendered * 4;
        taskEXIT_CRITICAL(&s_lock);
        if (err == ESP_OK && written == bytes && prompt_frames_rendered)
            consume_prompt(st.prompt, st.prompt_position_q32, prompt_next_position_q32);
        release_block(b);
        if (err != ESP_OK || written != bytes) {
            record_error(err == ESP_OK ? ESP_ERR_INVALID_SIZE : err);
            err = stop_output(&enabled);
            if (err != ESP_OK) record_error(err);
            primed = false;
        }
    }
}

static esp_err_t init_i2s(void)
{
    /* ESP32 continuous ADC owns I2S0 DMA. External amplifier uses I2S1. */
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    chan.dma_desc_num = SPEAKER_I2S_DMA_COUNT;
    chan.dma_frame_num = SPEAKER_I2S_DMA_FRAMES;
    chan.auto_clear = true;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan, &s_tx, NULL), TAG, "I2S channel");
    i2s_std_config_t cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SPEAKER_DEFAULT_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED, .bclk = SPEAKER_I2S_BCLK,
            .ws = SPEAKER_I2S_WS, .dout = SPEAKER_I2S_DOUT, .din = I2S_GPIO_UNUSED,
        },
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &cfg), TAG, "I2S Philips init");
    i2s_event_callbacks_t cbs = {.on_sent = dma_sent, .on_send_q_ovf = dma_tx_queue_overflow};
    ESP_RETURN_ON_ERROR(i2s_channel_register_event_callback(s_tx, &cbs, NULL), TAG, "I2S DMA callback");
    ESP_LOGI(TAG, "I2S1 ready (disabled until PCM): BCLK=%d WS=%d DOUT=%d, Philips stereo16, IRQ core=%d",
             SPEAKER_I2S_BCLK, SPEAKER_I2S_WS, SPEAKER_I2S_DOUT, xPortGetCoreID());
    return ESP_OK;
}

esp_err_t audio_output_init(void)
{
    ESP_RETURN_ON_ERROR(audio_buffer_init(), TAG, "PCM pool allocation");
    s_init_sem = xSemaphoreCreateBinaryStatic(&s_init_sem_storage);
    if (xTaskCreatePinnedToCore(audio_task, "AudioOutputTask", SPEAKER_AUDIO_STACK, NULL,
                              SPEAKER_AUDIO_PRIORITY, &s_task, 1) != pdPASS) return ESP_ERR_NO_MEM;
    xSemaphoreTake(s_init_sem, portMAX_DELAY);
    return s_init_result;
}
