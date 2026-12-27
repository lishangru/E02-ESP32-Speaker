#include "clock_probe.h"
#include <inttypes.h>
#include "driver/gpio.h"
#include "driver/pulse_cnt.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/gpio_struct.h"
#include "speaker_config.h"

typedef struct {
    pcnt_unit_handle_t unit;
    pcnt_channel_handle_t channel;
    bool enabled, running, watch;
    int count;
    int64_t start_us, elapsed_us;
} probe_t;

static const char *TAG = "clock_probe";

static esp_err_t prepare(probe_t *probe, int gpio)
{
    pcnt_unit_config_t unit = {
        .low_limit = -30000, .high_limit = 30000,
        .flags.accum_count = true,
    };
    ESP_RETURN_ON_ERROR(pcnt_new_unit(&unit, &probe->unit), TAG, "new unit");
    pcnt_chan_config_t channel = {.edge_gpio_num = gpio, .level_gpio_num = -1};
    /* IDF appends input routing without gpio_set_direction(OUTPUT), which
     * would disconnect the existing I2S output matrix. No glitch filter. */
    ESP_RETURN_ON_ERROR(pcnt_new_channel(probe->unit, &channel, &probe->channel), TAG, "new channel");
    ESP_RETURN_ON_ERROR(gpio_pullup_dis(gpio), TAG, "disable added pullup");
    ESP_RETURN_ON_ERROR(pcnt_channel_set_edge_action(probe->channel,
                        PCNT_CHANNEL_EDGE_ACTION_INCREASE, PCNT_CHANNEL_EDGE_ACTION_HOLD), TAG, "edge action");
    ESP_RETURN_ON_ERROR(pcnt_unit_add_watch_point(probe->unit, 30000), TAG, "overflow watch");
    probe->watch = true;
    ESP_RETURN_ON_ERROR(pcnt_unit_enable(probe->unit), TAG, "enable");
    probe->enabled = true;
    return pcnt_unit_clear_count(probe->unit);
}

static void cleanup(probe_t *probe)
{
    if (probe->running) pcnt_unit_stop(probe->unit);
    if (probe->enabled) pcnt_unit_disable(probe->unit);
    if (probe->watch) pcnt_unit_remove_watch_point(probe->unit, 30000);
    if (probe->channel) pcnt_del_channel(probe->channel);
    if (probe->unit) pcnt_del_unit(probe->unit);
}

void clock_probe_measure(void)
{
    probe_t probes[2] = {0};
    const int gpios[] = {SPEAKER_I2S_BCLK, SPEAKER_I2S_WS};
    unsigned routes[2] = {GPIO.func_out_sel_cfg[gpios[0]].func_sel,
                          GPIO.func_out_sel_cfg[gpios[1]].func_sel};
    esp_err_t err = ESP_OK;
    for (unsigned i = 0; i < 2 && err == ESP_OK; ++i) err = prepare(&probes[i], gpios[i]);
    for (unsigned i = 0; i < 2 && err == ESP_OK; ++i) {
        probes[i].start_us = esp_timer_get_time();
        err = pcnt_unit_start(probes[i].unit);
        probes[i].running = err == ESP_OK;
    }
    if (err == ESP_OK) vTaskDelay(pdMS_TO_TICKS(20));
    for (unsigned i = 0; i < 2 && err == ESP_OK; ++i) {
        err = pcnt_unit_stop(probes[i].unit);
        probes[i].elapsed_us = esp_timer_get_time() - probes[i].start_us;
        if (err == ESP_OK) {
            probes[i].running = false;
            err = pcnt_unit_get_count(probes[i].unit, &probes[i].count);
        }
    }
    if (err == ESP_OK) {
        for (unsigned i = 0; i < 2; ++i) {
            uint32_t hz = probes[i].elapsed_us > 0 ?
                (uint64_t)probes[i].count * 1000000 / probes[i].elapsed_us : 0;
            ESP_LOGI(TAG, "GPIO%d rising_edges=%d window_us=%" PRId64 " frequency_hz=%lu route=%u/%u",
                     gpios[i], probes[i].count, probes[i].elapsed_us, (unsigned long)hz,
                     routes[i], GPIO.func_out_sel_cfg[gpios[i]].func_sel);
        }
    } else {
        ESP_LOGE(TAG, "Measurement failed: %s", esp_err_to_name(err));
    }
    for (unsigned i = 0; i < 2; ++i) cleanup(&probes[i]);
}
