#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "audio_output.h"
#include "bluetooth_audio.h"
#include "system_monitor.h"
#include "amplifier_ctrl.h"
#include "rtc_clock.h"
#include "fm_radio.h"
#include "speaker_config.h"
#include "screen_link.h"
#include "lamp_control.h"
#include "emergency_remote.h"

#include "sw1.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static void sw1_task(void *arg)
{
    sw1_state_t key = {.edge_ms = esp_timer_get_time()/1000};
    for (;;) {
        if (sw1_sample(&key, gpio_get_level(GPIO_NUM_0)==0, esp_timer_get_time()/1000)) {
            ESP_LOGI("SW1", "Long press released; restarting");
            amplifier_ctrl_set_enabled(false);
            esp_restart();
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void app_main(void)
{
    ESP_ERROR_CHECK(amplifier_ctrl_init());
    const gpio_config_t sw1 = {
        .pin_bit_mask = 1ULL << GPIO_NUM_0, .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE, .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    if (gpio_config(&sw1)==ESP_OK &&
        xTaskCreate(sw1_task, "sw1", 3072, NULL, 5, NULL)==pdPASS) {
        ESP_LOGI("SW1", "GPIO0 ready: hold 3 s then release");
    } else {
        ESP_LOGE("SW1", "Restart button unavailable");
    }
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    ESP_LOGI("speaker", "NUAA E speaker firmware=%s ESP-IDF=%s chip=ESP32 rev=%u cores=%u reset=%d",
             esp_app_get_description()->version, esp_get_idf_version(), chip.revision,
             chip.cores, esp_reset_reason());
    ESP_LOGI("speaker", "CPU=%d MHz, Bluetooth controller core=%d, Bluedroid core=%d",
             CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ, CONFIG_BTDM_CTRL_PINNED_TO_CORE,
             CONFIG_BT_BLUEDROID_PINNED_TO_CORE);
    esp_err_t err = nvs_flash_init();
    /* Preserve existing pairing and other NVS data; do not erase automatically. */
    if (err != ESP_OK) {
        ESP_LOGE("speaker", "NVS init: %s (0x%x). Back up/review NVS before erasing.", esp_err_to_name(err), err);
        return;
    }
    err = rtc_clock_init();
    if (err != ESP_OK) ESP_LOGW("speaker", "RTC unavailable; audio continues without clock: %s", esp_err_to_name(err));
    ESP_ERROR_CHECK(audio_output_init());
    err=fm_radio_init(); if(err!=ESP_OK) ESP_LOGW("speaker","FM unavailable: %s",esp_err_to_name(err));
    err = lamp_init();
    if (err != ESP_OK) ESP_LOGW("speaker", "WS2812 unavailable: %s", esp_err_to_name(err));

    ESP_ERROR_CHECK(system_monitor_start());
    err = emergency_remote_init();
    if (err != ESP_OK) ESP_LOGW("speaker", "Emergency phone control unavailable: %s", esp_err_to_name(err));
    ESP_LOGI("speaker", "Board1 ready; boot=standby, WiFi for screen and phone");
}
