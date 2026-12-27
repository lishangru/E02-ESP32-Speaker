#include "pcm1808_capture.h"
#include "pcm1808_convert.h"
#include "speaker_config.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "pcm1808";
static i2s_chan_handle_t s_rx;
static bool s_running;
/* One owner task serializes reads and control; 128 stereo frames per read. */
static uint32_t s_slots[256];
static uint32_t s_first_word, s_changed_bits;
static bool s_have_word;
static portMUX_TYPE s_overflow_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_overflows;

static bool IRAM_ATTR rx_queue_overflow(i2s_chan_handle_t handle, i2s_event_data_t *event, void *context)
{
    portENTER_CRITICAL_ISR(&s_overflow_lock);
    ++s_overflows;
    portEXIT_CRITICAL_ISR(&s_overflow_lock);
    return false;
}

esp_err_t pcm1808_capture_init(void)
{
    if (s_rx) return ESP_ERR_INVALID_STATE;
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_SLAVE);
    channel.dma_desc_num = 4;
    channel.dma_frame_num = 128;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&channel, NULL, &s_rx), TAG, "allocate RX");
    i2s_std_config_t cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SPEAKER_FM_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED, .bclk = SPEAKER_I2S_BCLK,
            .ws = SPEAKER_I2S_WS, .dout = I2S_GPIO_UNUSED, .din = 16,
        },
    };
    esp_err_t err = i2s_channel_init_std_mode(s_rx, &cfg);
    if (err == ESP_OK) {
        const i2s_event_callbacks_t callbacks = {.on_recv_q_ovf = rx_queue_overflow};
        err = i2s_channel_register_event_callback(s_rx, &callbacks, NULL);
    }
    if (err != ESP_OK) { i2s_del_channel(s_rx); s_rx = NULL; }
    return err;
}

esp_err_t pcm1808_capture_start(void)
{
    if (!s_rx || s_running) return ESP_ERR_INVALID_STATE;
    esp_err_t err = i2s_channel_enable(s_rx);
    if (err == ESP_OK) { s_running = true; s_have_word = false; s_first_word = s_changed_bits = 0; }
    return err;
}

esp_err_t pcm1808_capture_read(int16_t *pcm, size_t capacity_frames,
                                size_t *frames_read, uint32_t timeout_ms)
{
    if (!s_rx || !s_running) return ESP_ERR_INVALID_STATE;
    if (!pcm || !frames_read || !capacity_frames) return ESP_ERR_INVALID_ARG;
    *frames_read = 0;
    size_t frames = capacity_frames < 128 ? capacity_frames : 128;
    size_t bytes = 0;
    esp_err_t err = i2s_channel_read(s_rx, s_slots, frames * 8, &bytes, timeout_ms);
    if (bytes % 8) return ESP_ERR_INVALID_SIZE;
    for (size_t i = 0; i < bytes / sizeof(s_slots[0]); ++i) {
        if (!s_have_word) { s_first_word = s_slots[i]; s_have_word = true; }
        s_changed_bits |= s_slots[i] ^ s_first_word;
    }
    *frames_read = pcm1808_slots_to_pcm16(s_slots, bytes / 8, pcm, capacity_frames);
    return err;
}

void pcm1808_capture_debug(uint32_t *first_word, uint32_t *changed_bits)
{
    *first_word = s_first_word;
    *changed_bits = s_changed_bits;
}

uint32_t pcm1808_capture_overflows(void)
{
    taskENTER_CRITICAL(&s_overflow_lock);
    uint32_t value = s_overflows;
    taskEXIT_CRITICAL(&s_overflow_lock);
    return value;
}

esp_err_t pcm1808_capture_stop(void)
{
    if (!s_rx || !s_running) return ESP_ERR_INVALID_STATE;
    esp_err_t err = i2s_channel_disable(s_rx);
    if (err == ESP_OK) s_running = false;
    return err;
}

esp_err_t pcm1808_capture_deinit(void)
{
    if (!s_rx || s_running) return ESP_ERR_INVALID_STATE;
    esp_err_t err = i2s_del_channel(s_rx);
    if (err == ESP_OK) s_rx = NULL;
    return err;
}

