#include "fm_audio.h"
#include "pcm1808_capture.h"
#include "audio_output.h"
#include "speaker_config.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "tef_i2s";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static fm_audio_status_t s_status = {.gain = 1};
static QueueHandle_t s_requests, s_replies;
static StaticSemaphore_t s_init_storage;
static SemaphoreHandle_t s_init_done;
static esp_err_t s_init_result;
static uint32_t s_next_request;
static int16_t s_pcm[SPEAKER_PCM_BLOCK_BYTES / sizeof(int16_t)];
typedef struct { uint32_t id; bool enabled; } request_t;
typedef struct { uint32_t id; esp_err_t result; } reply_t;

void fm_audio_get_status(fm_audio_status_t *status)
{
    taskENTER_CRITICAL(&s_lock);
    *status = s_status;
    taskEXIT_CRITICAL(&s_lock);
}

void fm_audio_change_gain(bool increase)
{
    taskENTER_CRITICAL(&s_lock);
    if (increase && s_status.gain < 8) s_status.gain *= 2;
    if (!increase && s_status.gain > 1) s_status.gain /= 2;
    unsigned gain = s_status.gain;
    taskEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "PCM gain=%u", gain);
}

static void capture_task(void *arg)
{
    s_init_result = pcm1808_capture_init();
    taskENTER_CRITICAL(&s_lock);
    s_status.ready = s_init_result == ESP_OK;
    taskEXIT_CRITICAL(&s_lock);
    xSemaphoreGive(s_init_done);
    if (s_init_result != ESP_OK) { vTaskDelete(NULL); return; }
    bool running = false;
    size_t count = 0;
    int64_t rate_start = esp_timer_get_time();
    uint32_t rate_frames = 0;
    uint32_t zero_run = 0;
    for (;;) {
        request_t req;
        if (xQueueReceive(s_requests, &req, running ? 0 : portMAX_DELAY) == pdTRUE) {
            esp_err_t err = ESP_OK;
            if (req.enabled && !running) {
                err = pcm1808_capture_start();
                if (err == ESP_OK) {
                    running = true;
                    count = rate_frames = 0;
                    zero_run = 0;
                    taskENTER_CRITICAL(&s_lock);
                    s_status.read_timeouts = 0;
                    s_status.longest_zero_run = 0;
                    s_status.near_zero_frames = 0;
                    taskEXIT_CRITICAL(&s_lock);
                    rate_start = esp_timer_get_time();
                }
            } else if (!req.enabled && running) {
                err = pcm1808_capture_stop();
                if (err == ESP_OK) { running = false; count = 0; }
            }
            taskENTER_CRITICAL(&s_lock);
            s_status.enabled = running;
            taskEXIT_CRITICAL(&s_lock);
            reply_t reply = {.id = req.id, .result = err};
            xQueueOverwrite(s_replies, &reply);
        }
        if (!running) continue;
        size_t frames = 0;
        esp_err_t err = pcm1808_capture_read(s_pcm + count, (sizeof(s_pcm) / sizeof(s_pcm[0]) - count) / 2, &frames, 25);
        if (err == ESP_ERR_TIMEOUT) {
            taskENTER_CRITICAL(&s_lock); ++s_status.read_timeouts; taskEXIT_CRITICAL(&s_lock);
        }
        if (err != ESP_OK && err != ESP_ERR_TIMEOUT) {
            taskENTER_CRITICAL(&s_lock); ++s_status.read_errors; taskEXIT_CRITICAL(&s_lock);
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        fm_audio_status_t status;
        fm_audio_get_status(&status);
        uint32_t peak = 0;
        uint32_t zero_frames = 0, longest = status.longest_zero_run;
        for (size_t frame = 0; frame < frames; ++frame) {
            int16_t left = s_pcm[count + frame * 2], right = s_pcm[count + frame * 2 + 1];
            s_pcm[count+frame*2]=s_pcm[count+frame*2+1]=((int)left+right)/2;
            if (left >= -1 && left <= 1 && right >= -1 && right <= 1) {
                ++zero_frames;
                if (++zero_run > longest) longest = zero_run;
            } else zero_run = 0;
        }
        for (size_t i = count; i < count + frames * 2; ++i) {
            int32_t sample = (int32_t)s_pcm[i] * status.gain;
            if (sample > INT16_MAX) sample = INT16_MAX;
            if (sample < INT16_MIN) sample = INT16_MIN;
            s_pcm[i] = (int16_t)sample;
            uint32_t magnitude = sample < 0 ? -sample : sample;
            if (magnitude > peak) peak = magnitude;
        }
        count += frames * 2;
        if (count == sizeof(s_pcm) / sizeof(s_pcm[0])) {
            audio_output_submit_pcm(AUDIO_SOURCE_EXTERNAL_PCM, (const uint8_t *)s_pcm, sizeof(s_pcm));
            count = 0;
        }
        rate_frames += frames;
        uint32_t first_word, changed_bits;
        pcm1808_capture_debug(&first_word, &changed_bits);
        uint32_t overruns = pcm1808_capture_overflows();
        int64_t now = esp_timer_get_time(), elapsed = now - rate_start;
        taskENTER_CRITICAL(&s_lock);
        s_status.samples += frames;
        s_status.pcm_frames += frames;
        if (frames) s_status.peak = peak;
        s_status.first_word = first_word;
        s_status.changed_bits = changed_bits;
        s_status.overruns = overruns;
        s_status.near_zero_frames += zero_frames;
        s_status.longest_zero_run = longest;
        if (elapsed >= 1000000) s_status.sample_rate = (uint64_t)rate_frames * 1000000 / elapsed;
        taskEXIT_CRITICAL(&s_lock);
        if (elapsed >= 1000000) { rate_start = now; rate_frames = 0; }
    }
}

esp_err_t fm_audio_init(void)
{
    s_requests = xQueueCreate(1, sizeof(request_t));
    s_replies = xQueueCreate(1, sizeof(reply_t));
    s_init_done = xSemaphoreCreateBinaryStatic(&s_init_storage);
    if (!s_requests || !s_replies) goto fail;
    if (xTaskCreatePinnedToCore(capture_task, "FMPCMTask", 4096, NULL, 4, NULL, 1) != pdPASS) goto fail;
    xSemaphoreTake(s_init_done, portMAX_DELAY);
    if (s_init_result == ESP_OK) return ESP_OK;
fail:
    if (s_requests) vQueueDelete(s_requests);
    if (s_replies) vQueueDelete(s_replies);
    s_requests = s_replies = NULL;
    return s_init_result == ESP_OK ? ESP_ERR_NO_MEM : s_init_result;
}

esp_err_t fm_audio_set_enabled(bool enabled)
{
    if (!s_requests) return ESP_ERR_INVALID_STATE;
    request_t request = {.id = ++s_next_request, .enabled = enabled};
    if (xQueueSend(s_requests, &request, pdMS_TO_TICKS(100)) != pdTRUE) return ESP_ERR_TIMEOUT;
    int64_t deadline = esp_timer_get_time() + 1000000;
    reply_t reply;
    while (esp_timer_get_time() < deadline) {
        if (xQueueReceive(s_replies, &reply, pdMS_TO_TICKS(25)) == pdTRUE && reply.id == request.id)
            return reply.result;
    }
    return ESP_ERR_TIMEOUT;
}
