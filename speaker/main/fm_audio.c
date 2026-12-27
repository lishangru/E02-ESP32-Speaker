#include "fm_audio.h"
#include <string.h>
#include "audio_output.h"
#include "fm_adc_dsp.h"
#include "speaker_config.h"
#include "esp_adc/adc_continuous.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "soc/soc_caps.h"

static const char *TAG = "fm_adc";
_Static_assert(SPEAKER_FM_SAMPLE_RATE == 48000U, "FM low-pass coefficients require 48kHz capture");
static adc_continuous_handle_t s_adc;
static TaskHandle_t s_task;
static QueueHandle_t s_requests, s_replies;
static StaticSemaphore_t s_init_storage;
static SemaphoreHandle_t s_init_done;
static esp_err_t s_init_result;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static fm_audio_status_t s_status = {.gain = SPEAKER_FM_ADC_GAIN};
static uint8_t s_raw[512] __attribute__((aligned(4)));
static int16_t s_pcm[SPEAKER_PCM_BLOCK_BYTES / sizeof(int16_t)];
static uint32_t s_next_request;

typedef struct { uint32_t id; bool enabled; } adc_request_t;
typedef struct { uint32_t id; esp_err_t result; } adc_reply_t;

static bool IRAM_ATTR pool_overflow(adc_continuous_handle_t adc,
                                  const adc_continuous_evt_data_t *event, void *context)
{
    portENTER_CRITICAL_ISR(&s_lock);
    ++s_status.overruns;
    portEXIT_CRITICAL_ISR(&s_lock);
    return false;
}

void fm_audio_get_status(fm_audio_status_t *status)
{
    taskENTER_CRITICAL(&s_lock);
    *status = s_status;
    taskEXIT_CRITICAL(&s_lock);
}

void fm_audio_change_gain(bool increase)
{
    taskENTER_CRITICAL(&s_lock);
    unsigned gain = s_status.gain;
    if (increase && gain < 64) gain *= 2;
    if (!increase && gain > 1) gain /= 2;
    s_status.gain = gain;
    taskEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "ADC-to-PCM gain=%u; watch raw rail_samples and output peak", gain);
}

static esp_err_t init_adc(adc_channel_t *channel)
{
    adc_unit_t unit;
    ESP_RETURN_ON_ERROR(adc_continuous_io_to_channel(SPEAKER_FM_ADC_GPIO, &unit, channel), TAG, "ADC GPIO");
    ESP_RETURN_ON_FALSE(unit == ADC_UNIT_1, ESP_ERR_NOT_SUPPORTED, TAG, "ADC1 required");
    const adc_continuous_handle_cfg_t allocation = {
        .max_store_buf_size = 4096,
        .conv_frame_size = sizeof(s_raw),
        .flags.flush_pool = true,
    };
    ESP_RETURN_ON_ERROR(adc_continuous_new_handle(&allocation, &s_adc), TAG, "ADC DMA / I2S0 allocation");
    adc_digi_pattern_config_t pattern = {
        .atten = ADC_ATTEN_DB_6, .channel = *channel, .unit = unit,
        .bit_width = SOC_ADC_DIGI_MAX_BITWIDTH,
    };
    const adc_continuous_config_t config = {
        .sample_freq_hz = SPEAKER_FM_SAMPLE_RATE,
        .conv_mode = ADC_CONV_SINGLE_UNIT_1,
        .format = ADC_DIGI_OUTPUT_FORMAT_TYPE1,
        .pattern_num = 1, .adc_pattern = &pattern,
    };
    esp_err_t err = adc_continuous_config(s_adc, &config);
    if (err == ESP_OK) {
        const adc_continuous_evt_cbs_t callbacks = {.on_pool_ovf = pool_overflow};
        err = adc_continuous_register_event_callbacks(s_adc, &callbacks, NULL);
    }
    if (err != ESP_OK) { adc_continuous_deinit(s_adc); s_adc = NULL; }
    return err;
}

static void adc_task(void *arg)
{
    adc_channel_t channel;
    s_init_result = init_adc(&channel);
    taskENTER_CRITICAL(&s_lock);
    s_status.ready = s_init_result == ESP_OK;
    taskEXIT_CRITICAL(&s_lock);
    xSemaphoreGive(s_init_done);
    if (s_init_result != ESP_OK) { vTaskDelete(NULL); return; }
    ESP_LOGI(TAG, "Ready: GPIO%d ADC1 CH%d, 12-bit/6dB/%u Hz, I2S0 DMA IRQ core=%d; amplifier=I2S1",
             SPEAKER_FM_ADC_GPIO, channel, SPEAKER_FM_SAMPLE_RATE, xPortGetCoreID());

    bool running = false;
    size_t pcm_count = 0;
    fm_adc_dsp_t dsp;
    fm_adc_dsp_reset(&dsp, SPEAKER_FM_SAMPLE_RATE / 10);
    int64_t rate_start = 0;
    uint32_t rate_samples = 0, consecutive_errors = 0;
    for (;;) {
        adc_request_t request;
        if (xQueueReceive(s_requests, &request, running ? 0 : portMAX_DELAY) == pdTRUE) {
            esp_err_t err = ESP_OK;
            if (request.enabled && !running) {
                err = adc_continuous_flush_pool(s_adc);
                if (err == ESP_OK) err = adc_continuous_start(s_adc);
                if (err == ESP_OK) {
                    running = true;
                    pcm_count = rate_samples = consecutive_errors = 0;
                    fm_adc_dsp_reset(&dsp, SPEAKER_FM_SAMPLE_RATE / 10);
                    rate_start = esp_timer_get_time();
                    taskENTER_CRITICAL(&s_lock);
                    uint8_t gain = s_status.gain;
                    s_status = (fm_audio_status_t){.ready = true, .enabled = true, .gain = gain};
                    taskEXIT_CRITICAL(&s_lock);
                    ESP_LOGI(TAG, "Capture started; 100ms DC settling, fixed PCM blocks=%u bytes", SPEAKER_PCM_BLOCK_BYTES);
                }
            } else if (!request.enabled && running) {
                err = adc_continuous_stop(s_adc);
                if (err == ESP_OK) {
                    running = false;
                    pcm_count = 0;
                    taskENTER_CRITICAL(&s_lock);
                    s_status.enabled = false;
                    taskEXIT_CRITICAL(&s_lock);
                    ESP_LOGI(TAG, "Capture stopped");
                }
            }
            adc_reply_t reply = {.id = request.id, .result = err};
            xQueueOverwrite(s_replies, &reply);
        }
        if (!running) continue;
        uint32_t bytes = 0;
        esp_err_t err = adc_continuous_read(s_adc, s_raw, sizeof(s_raw), &bytes, 25);
        if (err == ESP_ERR_TIMEOUT) continue;
        if (err != ESP_OK) {
            taskENTER_CRITICAL(&s_lock);
            ++s_status.read_errors;
            taskEXIT_CRITICAL(&s_lock);
            ESP_LOGW(TAG, "ADC read: %s", esp_err_to_name(err));
            if (++consecutive_errors >= 3) {
                adc_continuous_stop(s_adc);
                running = false;
                audio_output_set_external_playing(false);
                taskENTER_CRITICAL(&s_lock);
                s_status.enabled = false;
                taskEXIT_CRITICAL(&s_lock);
            }
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        consecutive_errors = 0;
        uint32_t valid = 0, invalid = 0, rail = 0, peak = 0, frames = 0;
        uint16_t lowest = 4095, highest = 0;
        fm_audio_status_t state;
        fm_audio_get_status(&state);
        for (uint32_t offset = 0; offset + SOC_ADC_DIGI_RESULT_BYTES <= bytes; offset += SOC_ADC_DIGI_RESULT_BYTES) {
            adc_digi_output_data_t result = {0};
            memcpy(&result, s_raw + offset, SOC_ADC_DIGI_RESULT_BYTES);
            if (result.type1.channel != channel) { ++invalid; continue; }
            uint16_t raw = result.type1.data;
            ++valid;
            if (raw < lowest) lowest = raw;
            if (raw > highest) highest = raw;
            if (raw <= 16 || raw >= 4079) ++rail;
            int16_t pcm;
            if (!fm_adc_dsp_sample(&dsp, raw, state.gain, &pcm)) continue;
            /* A near-rail DC bias indicates a broken frontend: do not amplify
             * its noise. Valid bias recovers automatically after settling. */
            int32_t bias = dsp.dc_q16 / 65536;
            if (bias < 100 || bias > 3990) pcm = 0;
            uint32_t magnitude = pcm < 0 ? -(int32_t)pcm : pcm;
            if (magnitude > peak) peak = magnitude;
            s_pcm[pcm_count++] = pcm;
            ++frames;
            if (pcm_count == sizeof(s_pcm) / sizeof(s_pcm[0])) {
                audio_output_submit_pcm(AUDIO_SOURCE_EXTERNAL_PCM, (const uint8_t *)s_pcm, sizeof(s_pcm));
                pcm_count = 0;
            }
        }
        rate_samples += valid;
        int64_t now = esp_timer_get_time(), elapsed = now - rate_start;
        taskENTER_CRITICAL(&s_lock);
        s_status.samples += valid;
        s_status.pcm_frames += frames;
        s_status.invalid += invalid;
        s_status.rail_samples += rail;
        if (valid) { s_status.raw_min = lowest; s_status.raw_max = highest; }
        s_status.dc_raw = dsp.dc_q16 / 65536;
        s_status.peak = peak;
        if (elapsed >= 1000000) s_status.sample_rate = (uint64_t)rate_samples * 1000000 / elapsed;
        taskEXIT_CRITICAL(&s_lock);
        if (elapsed >= 1000000) { rate_start = now; rate_samples = 0; }
    }
}

esp_err_t fm_audio_init(void)
{
    s_requests = xQueueCreate(1, sizeof(adc_request_t));
    s_replies = xQueueCreate(1, sizeof(adc_reply_t));
    s_init_done = xSemaphoreCreateBinaryStatic(&s_init_storage);
    if (!s_requests || !s_replies) goto no_memory;
    if (xTaskCreatePinnedToCore(adc_task, "FMAdcTask", 4096, NULL, 4, &s_task, 1) != pdPASS) goto no_memory;
    xSemaphoreTake(s_init_done, portMAX_DELAY);
    if (s_init_result == ESP_OK) return ESP_OK;
    s_task = NULL;
    vQueueDelete(s_requests); vQueueDelete(s_replies);
    s_requests = s_replies = NULL;
    return s_init_result;
no_memory:
    if (s_requests) vQueueDelete(s_requests);
    if (s_replies) vQueueDelete(s_replies);
    s_requests = s_replies = NULL;
    return ESP_ERR_NO_MEM;
}

esp_err_t fm_audio_set_enabled(bool enabled)
{
    fm_audio_status_t state;
    fm_audio_get_status(&state);
    if (!state.ready || !s_requests) return ESP_ERR_INVALID_STATE;
    adc_request_t request = {.id = ++s_next_request, .enabled = enabled};
    if (xQueueSend(s_requests, &request, pdMS_TO_TICKS(100)) != pdTRUE) return ESP_ERR_TIMEOUT;
    int64_t deadline = esp_timer_get_time() + 1000000;
    adc_reply_t reply;
    while (esp_timer_get_time() < deadline) {
        if (xQueueReceive(s_replies, &reply, pdMS_TO_TICKS(25)) == pdTRUE && reply.id == request.id)
            return reply.result;
    }
    return ESP_ERR_TIMEOUT;
}
